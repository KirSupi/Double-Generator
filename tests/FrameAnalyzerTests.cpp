#include <catch2/catch_test_macros.hpp>

#include "double/FrameAnalyzer.h"
#include "double/RingBuffer.h"
#include "double/dev/TestSignals.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using dbl::FrameAnalyzer;
using dbl::FrameFeatures;
using dbl::RingBuffer;

namespace
{
// Feeds x[startAbs...] into a ring positioned at startAbs, analyzing after every block.
std::vector<FrameFeatures> analyze(const std::vector<float>& x, double sr, int64_t startAbs, int blockSize)
{
    FrameAnalyzer fa;
    fa.prepare(sr);
    RingBuffer ring;
    ring.prepare(1, fa.fftSize() + blockSize + 1024);
    ring.reset(startAbs);
    fa.reset(startAbs);

    std::vector<FrameFeatures> out;
    out.reserve(x.size() / static_cast<size_t>(fa.hop()) + 4);
    for (int64_t pos = startAbs; pos < static_cast<int64_t>(x.size()); pos += blockSize)
    {
        const int n = static_cast<int>(std::min<int64_t>(blockSize, static_cast<int64_t>(x.size()) - pos));
        const float* chans[] = { x.data() + pos };
        ring.push(chans, n);
        fa.process(ring, out);
    }
    return out;
}

bool sameFeatures(const FrameFeatures& a, const FrameFeatures& b)
{
    return a.frameIndex == b.frameIndex && a.centerPos == b.centerPos && a.levelDb == b.levelDb && a.flux == b.flux;
}
} // namespace

TEST_CASE("FrameAnalyzer: sizes")
{
    FrameAnalyzer fa;
    fa.prepare(48000.0);
    CHECK(fa.fftSize() == 1024);
    CHECK(fa.hop() == 256);
    fa.prepare(44100.0);
    CHECK(fa.fftSize() == 1024);
    CHECK(fa.hop() == 256);
    fa.prepare(96000.0);
    CHECK(fa.fftSize() == 2048);
    CHECK(fa.hop() == 512);
}

TEST_CASE("FrameAnalyzer: frame grid and positions")
{
    const auto x = dbl::dev::silence(48000.0, 0.1); // 4800 samples
    const auto f = analyze(x, 48000.0, 0, 4800);
    // frames f with f*256 + 1024 <= 4800 -> f = 0..14
    REQUIRE(f.size() == 15);
    for (size_t i = 0; i < f.size(); ++i)
    {
        CHECK(f[i].frameIndex == static_cast<int64_t>(i));
        CHECK(f[i].centerPos == static_cast<int64_t>(i) * 256 + 512);
    }
    CHECK(f[0].flux == 0.0f);
}

TEST_CASE("FrameAnalyzer: low-rate input still advances the frame grid")
{
    const auto frames = analyze(std::vector<float>(8, 0.0f), 100.0, 0, 8);
    REQUIRE(frames.size() == 5);
    CHECK(frames.back().frameIndex == 4);
}

TEST_CASE("FrameAnalyzer: full-scale sine level is -3.01 dB")
{
    const auto x = dbl::dev::sine(48000.0, 0.5, 1000.0, 1.0f);
    const auto f = analyze(x, 48000.0, 0, 512);
    REQUIRE(f.size() > 10);
    for (const auto& fr : f)
        CHECK(std::abs(fr.levelDb - (-3.0103f)) <= 0.1f);
}

TEST_CASE("FrameAnalyzer: digital silence level")
{
    const auto x = dbl::dev::silence(48000.0, 0.5);
    const auto f = analyze(x, 48000.0, 0, 512);
    REQUIRE(f.size() > 10);
    for (const auto& fr : f)
    {
        CHECK(fr.levelDb <= -119.0f);
        CHECK(fr.flux == 0.0f);
    }
}

TEST_CASE("FrameAnalyzer: flux peaks at onset")
{
    constexpr double sr = 48000.0;
    const auto x = dbl::dev::concat({ dbl::dev::silence(sr, 0.5), dbl::dev::harmonic(sr, 0.5, 220.0, 0.5f) });
    const auto f = analyze(x, sr, 0, 512);
    REQUIRE(!f.empty());

    FrameAnalyzer fa;
    fa.prepare(sr);
    const int64_t fftSize = fa.fftSize();
    const int64_t hop = fa.hop();

    const auto maxIt = std::max_element(f.begin(), f.end(), [](const auto& a, const auto& b) { return a.flux < b.flux; });
    const float maxFlux = maxIt->flux;
    REQUIRE(maxFlux > 0.0f);
    CHECK(std::abs(maxIt->centerPos - 24000) <= fftSize / 2 + hop);

    int checked = 0;
    for (const auto& fr : f)
    {
        const int64_t start = fr.frameIndex * hop;
        if (start >= 24000 + 3 * hop)
        {
            CHECK(fr.flux < 0.05f * maxFlux);
            ++checked;
        }
    }
    CHECK(checked > 50);
}

TEST_CASE("FrameAnalyzer: start offset independence")
{
    constexpr double sr = 48000.0;
    const auto x = dbl::dev::concat({ dbl::dev::noise(sr, 1.0, 0.3f, 5),
                                      dbl::dev::harmonic(sr, 1.0, 180.0, 0.6f, 30.0, 5.0),
                                      dbl::dev::noise(sr, 1.0, 0.1f, 6) });
    const auto a = analyze(x, sr, 0, 512);
    const auto b = analyze(x, sr, 48000, 512);

    FrameAnalyzer fa;
    fa.prepare(sr);
    const int64_t hop = fa.hop();
    // First frame after reset(48000) is ceil(48000/hop) and has flux 0 by definition; compare from the next one.
    const int64_t firstB = (48000 + hop - 1) / hop;
    REQUIRE(!b.empty());
    CHECK(b.front().frameIndex == firstB);

    int compared = 0;
    for (const auto& fb : b)
    {
        if (fb.frameIndex < firstB + 1)
            continue;
        const auto it = std::find_if(a.begin(), a.end(), [&](const auto& fr) { return fr.frameIndex == fb.frameIndex; });
        if (it == a.end())
            continue;
        CHECK(sameFeatures(*it, fb));
        ++compared;
    }
    CHECK(compared > 300);
}

TEST_CASE("FrameAnalyzer: block-size independence")
{
    constexpr double sr = 48000.0;
    const auto x = dbl::dev::concat({ dbl::dev::silence(sr, 0.2),
                                      dbl::dev::harmonic(sr, 0.5, 300.0, 0.5f, 20.0, 6.0),
                                      dbl::dev::noise(sr, 0.3, 0.2f, 11) });
    const auto ref = analyze(x, sr, 0, 1);
    REQUIRE(ref.size() > 100);
    for (int bs : { 333, 4096 })
    {
        const auto other = analyze(x, sr, 0, bs);
        REQUIRE(other.size() == ref.size());
        bool same = true;
        for (size_t i = 0; i < ref.size(); ++i)
            same = same && sameFeatures(ref[i], other[i]);
        CHECK(same);
    }
}

TEST_CASE("FrameAnalyzer: negative start position")
{
    constexpr double sr = 48000.0;
    const auto x = dbl::dev::noise(sr, 0.2, 0.3f, 2);
    FrameAnalyzer fa;
    fa.prepare(sr);
    RingBuffer ring;
    ring.prepare(1, 16384);
    ring.reset(-1000);
    fa.reset(-1000);
    const float* chans[] = { x.data() };
    ring.push(chans, static_cast<int>(x.size()));
    std::vector<FrameFeatures> out;
    fa.process(ring, out);

    REQUIRE(!out.empty());
    // ceil(-1000 / 256) = -3
    CHECK(out.front().frameIndex == -3);
    CHECK(out.front().centerPos == -3 * 256 + 512);
    CHECK(out.back().frameIndex * 256 + 1024 <= ring.writePos());
    CHECK((out.back().frameIndex + 1) * 256 + 1024 > ring.writePos());
}
