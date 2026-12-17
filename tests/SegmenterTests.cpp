#include <catch2/catch_test_macros.hpp>

#include "double/FrameAnalyzer.h"
#include "double/RingBuffer.h"
#include "double/Segmenter.h"
#include "double/dev/TestSignals.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <vector>

using dbl::EventType;
using dbl::SegEvent;
using dbl::SegmenterParams;

namespace
{
constexpr double kSr = 48000.0;

std::vector<SegEvent> segment(const std::vector<float>& x, const SegmenterParams& params = {}, double sr = kSr, int blockSize = 512)
{
    dbl::FrameAnalyzer fa;
    fa.prepare(sr);
    dbl::RingBuffer ring;
    ring.prepare(1, fa.fftSize() + blockSize + 1024);
    ring.reset(0);
    fa.reset(0);

    dbl::Segmenter seg;
    seg.prepare(sr, fa.hop());
    seg.setParams(params);
    seg.reset();

    std::vector<dbl::FrameFeatures> frames;
    frames.reserve(64);
    std::vector<SegEvent> events;
    events.reserve(256);
    for (int64_t pos = 0; pos < static_cast<int64_t>(x.size()); pos += blockSize)
    {
        const int n = static_cast<int>(std::min<int64_t>(blockSize, static_cast<int64_t>(x.size()) - pos));
        const float* chans[] = { x.data() + pos };
        ring.push(chans, n);
        frames.clear();
        fa.process(ring, frames);
        for (const auto& f : frames)
            seg.push(f, events);
    }
    return events;
}

bool strictlyIncreasing(const std::vector<SegEvent>& ev)
{
    for (size_t i = 1; i < ev.size(); ++i)
        if (ev[i].pos <= ev[i - 1].pos)
            return false;
    return true;
}

int64_t samples(double sec)
{
    return static_cast<int64_t>(std::llround(sec * kSr));
}

std::vector<SegEvent> ofType(const std::vector<SegEvent>& ev, EventType t)
{
    std::vector<SegEvent> r;
    std::copy_if(ev.begin(), ev.end(), std::back_inserter(r), [t](const SegEvent& e) { return e.type == t; });
    return r;
}

int countOnsetLike(const std::vector<SegEvent>& ev)
{
    return static_cast<int>(std::count_if(ev.begin(), ev.end(), [](const SegEvent& e) { return e.type != EventType::SilenceStart; }));
}

std::vector<double> regularOnsets(double first, double spacing, double untilSec)
{
    std::vector<double> t;
    for (int i = 0; first + i * spacing < untilSec; ++i)
        t.push_back(first + i * spacing);
    return t;
}
} // namespace

TEST_CASE("Segmenter: silence gaps")
{
    using namespace dbl::dev;
    const auto x = concat({ silence(kSr, 0.2), harmonic(kSr, 0.6, 220.0, 0.5f), silence(kSr, 0.3), harmonic(kSr, 0.6, 220.0, 0.5f),
                            silence(kSr, 0.3), harmonic(kSr, 0.6, 220.0, 0.5f), silence(kSr, 0.3) });
    const auto ev = segment(x);
    CHECK(strictlyIncreasing(ev));

    const auto ends = ofType(ev, EventType::SilenceEnd);
    const auto starts = ofType(ev, EventType::SilenceStart);
    REQUIRE(ends.size() == 3);
    REQUIRE(starts.size() == 3);
    const double endSec[] = { 0.2, 1.1, 2.0 };
    const double startSec[] = { 0.8, 1.7, 2.6 };
    for (size_t i = 0; i < 3; ++i)
    {
        CHECK(std::abs(ends[i].pos - samples(endSec[i])) <= samples(0.020));
        CHECK(std::abs(starts[i].pos - samples(startSec[i])) <= samples(0.020));
    }
    CHECK(ofType(ev, EventType::Onset).empty());
}

TEST_CASE("Segmenter: syllables")
{
    using namespace dbl::dev;
    const auto x = concat({ syllables(kSr, { 0.5, 0.75, 1.0, 1.3, 1.55 }, 0.25, 200.0f, 0.5f, 3), silence(kSr, 0.5) });
    const auto ev = segment(x);
    CHECK(strictlyIncreasing(ev));

    REQUIRE(!ev.empty());
    CHECK(ev.front().type == EventType::SilenceEnd);
    CHECK(std::abs(ev.front().pos - samples(0.5)) <= samples(0.025));

    const auto onsets = ofType(ev, EventType::Onset);
    const double expected[] = { 0.75, 1.0, 1.3, 1.55 };
    for (double t : expected)
    {
        const auto n = std::count_if(onsets.begin(), onsets.end(),
                                     [t](const SegEvent& e) { return std::abs(e.pos - samples(t)) <= samples(0.025); });
        CHECK(n == 1);
    }
    CHECK(onsets.size() == 4);
}

TEST_CASE("Segmenter: steady vibrato tone has no onsets")
{
    using namespace dbl::dev;
    const auto x = concat({ silence(kSr, 0.2), harmonic(kSr, 2.0, 180.0, 0.5f, 30.0, 5.5) });
    const auto ev = segment(x);
    CHECK(strictlyIncreasing(ev));
    CHECK(ofType(ev, EventType::Onset).empty());
    CHECK(ofType(ev, EventType::SilenceEnd).size() == 1);
}

TEST_CASE("Segmenter: min segment respected")
{
    using namespace dbl::dev;
    const auto x = concat({ silence(kSr, 0.2), syllables(kSr, regularOnsets(0.0, 0.06, 1.0), 0.12, 200.0f, 0.5f, 4), silence(kSr, 0.3) });
    SegmenterParams p;
    p.minSegmentMs = 90.0f;
    const auto ev = segment(x, p);
    CHECK(strictlyIncreasing(ev));

    std::vector<int64_t> pos;
    for (const auto& e : ev)
        if (e.type != EventType::SilenceStart)
            pos.push_back(e.pos);
    REQUIRE(pos.size() >= 2);
    for (size_t i = 1; i < pos.size(); ++i)
        CHECK(pos[i] - pos[i - 1] >= samples(0.090));
}

TEST_CASE("Segmenter: sensitivity monotonic")
{
    using namespace dbl::dev;
    const auto x = concat({ silence(kSr, 0.2), syllables(kSr, regularOnsets(0.0, 0.12, 1.5), 0.2, 200.0f, 0.5f, 5), silence(kSr, 0.3) });
    int counts[3] = {};
    const float sens[3] = { 0.1f, 0.5f, 0.9f };
    for (int i = 0; i < 3; ++i)
    {
        SegmenterParams p;
        p.sensitivity = sens[i];
        const auto ev = segment(x, p);
        CHECK(strictlyIncreasing(ev));
        counts[i] = countOnsetLike(ev);
    }
    CHECK(counts[2] >= counts[1]);
    CHECK(counts[1] >= counts[0]);
    CHECK(counts[2] > 0);
}

TEST_CASE("Segmenter: sensitivity separates weak onsets")
{
    using namespace dbl::dev;
    // Continuous tone with +6 dB level steps every 0.5 s (5 ms ramps): no flux burst, only a moderate level rise.
    auto tone = harmonic(kSr, 2.5, 200.0, 0.5f);
    const auto segLen = samples(0.25);
    const auto ramp = samples(0.005);
    for (size_t i = 0; i < tone.size(); ++i)
    {
        const auto n = static_cast<int64_t>(i);
        const int64_t inSeg = n % segLen;
        const bool loud = (n / segLen) % 2 == 1;
        double g = loud ? 1.0 : 0.5;
        if (inSeg < ramp && n >= segLen)
            g = loud ? 0.5 + 0.5 * static_cast<double>(inSeg) / static_cast<double>(ramp)
                     : 1.0 - 0.5 * static_cast<double>(inSeg) / static_cast<double>(ramp);
        tone[i] = static_cast<float>(tone[i] * g);
    }
    const auto x = concat({ silence(kSr, 0.2), tone, silence(kSr, 0.3) });

    size_t counts[3] = {};
    const float sens[3] = { 0.1f, 0.5f, 0.9f };
    for (int i = 0; i < 3; ++i)
    {
        SegmenterParams p;
        p.sensitivity = sens[i];
        const auto ev = segment(x, p);
        CHECK(strictlyIncreasing(ev));
        counts[i] = ofType(ev, EventType::Onset).size();
    }
    CHECK(counts[0] < counts[2]);
    CHECK(counts[0] <= counts[1]);
    CHECK(counts[1] <= counts[2]);

    // At high sensitivity every up-step (0.45, 0.95, 1.45, 1.95, 2.45 s) is found, and nothing else.
    SegmenterParams p;
    p.sensitivity = 0.9f;
    const auto onsets = ofType(segment(x, p), EventType::Onset);
    CHECK(onsets.size() == 5);
    for (double t : { 0.45, 0.95, 1.45, 1.95, 2.45 })
        CHECK(std::count_if(onsets.begin(), onsets.end(),
                            [t](const SegEvent& e) { return std::abs(e.pos - samples(t)) <= samples(0.025); }) == 1);
}

TEST_CASE("Segmenter: steady vibrato tone has no onsets at high sensitivity")
{
    using namespace dbl::dev;
    const auto x = concat({ silence(kSr, 0.2), harmonic(kSr, 2.0, 180.0, 0.5f, 30.0, 5.5) });
    SegmenterParams p;
    p.sensitivity = 0.9f;
    const auto ev = segment(x, p);
    CHECK(strictlyIncreasing(ev));
    CHECK(ofType(ev, EventType::Onset).empty());
}

TEST_CASE("Segmenter: quiet signal below threshold yields no events")
{
    using namespace dbl::dev;
    const auto x = concat({ silence(kSr, 0.2), harmonic(kSr, 1.0, 220.0, 0.001f), silence(kSr, 0.2) });
    SegmenterParams p;
    p.silenceThresholdDb = -50.0f;
    CHECK(segment(x, p).empty());
}
