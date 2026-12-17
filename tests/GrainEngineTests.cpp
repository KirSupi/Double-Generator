#include <catch2/catch_test_macros.hpp>

#include "double/GrainEngine.h"
#include "double/RingBuffer.h"
#include "double/dev/TestSignals.h"
#include "support/Measure.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

using dbl::GrainEngine;
using dbl::GrainRequest;
using dbl::GrainSource;
using dbl::RingBuffer;

namespace
{
constexpr double kSr = 48000.0;

struct FixedDelaySource : GrainSource
{
    int hs = 0, n = 0;
    double delay = 0.0;
    float pitch = 1.0f;
    GrainRequest grainFor(int64_t k) override
    {
        return { static_cast<double>(k * hs + n / 2) - delay, pitch, 1.0f };
    }
};

// Triangle drift with slope +-10 % around a 3000-sample delay.
struct DriftSource : GrainSource
{
    int hs = 0, n = 0;
    GrainRequest grainFor(int64_t k) override
    {
        const double t = static_cast<double>(k * hs + n / 2);
        const double m = std::fmod(t, 24000.0);
        const double tri = m < 12000.0 ? m : 24000.0 - m;
        return { t - 3000.0 + 0.10 * tri, 1.0f, 1.0f };
    }
};

struct NonFiniteSource : GrainSource
{
    int hs = 0, n = 0;
    GrainRequest grainFor(int64_t k) override
    {
        const double c = static_cast<double>(k * hs + n / 2) - 2000.0;
        const float nan = std::numeric_limits<float>::quiet_NaN();
        const float inf = std::numeric_limits<float>::infinity();
        switch (static_cast<int>(((k % 5) + 5) % 5))
        {
            case 0: return { std::numeric_limits<double>::quiet_NaN(), 1.0f, 1.0f };
            case 1: return { c, nan, 1.0f };
            case 2: return { c, 1.0f, inf };
            case 3: return { 1e300, 1.0f, 1.0f };
            default: return { c, 1.0f, 1.0f };
        }
    }
};

struct RunResult
{
    std::vector<std::vector<float>> out;
    bool readsWithinInput = true;
    bool readsTracked = true;
};

// Renders `length` samples from abs 0 in blocks of `block`. Before each render the ring holds input up to
// pos + block + lookahead (clamped to the input length).
RunResult run(const std::vector<std::vector<float>>& in, GrainSource& src, GrainEngine& eng, size_t length, int block,
              int64_t lookahead)
{
    const int chans = static_cast<int>(in.size());
    const auto total = static_cast<int64_t>(in[0].size());
    RingBuffer ring;
    ring.prepare(chans, static_cast<int>(total) + 16);
    ring.reset(0);
    eng.reset(0);

    RunResult r;
    r.out.assign(in.size(), std::vector<float>(length, 0.0f));
    std::vector<const float*> inPtrs(in.size());
    std::vector<float*> outPtrs(in.size());

    for (int64_t pos = 0; pos < static_cast<int64_t>(length); pos += block)
    {
        const int n = static_cast<int>(std::min<int64_t>(block, static_cast<int64_t>(length) - pos));
        const int64_t want = std::min(total, pos + n + lookahead);
        if (want > ring.writePos())
        {
            for (size_t c = 0; c < in.size(); ++c)
                inPtrs[c] = in[c].data() + ring.writePos();
            ring.push(inPtrs.data(), static_cast<int>(want - ring.writePos()));
        }
        for (size_t c = 0; c < in.size(); ++c)
            outPtrs[c] = r.out[c].data() + pos;
        eng.render(ring, pos, n, outPtrs.data(), src);
        if (eng.maxInputPosRead() >= ring.writePos())
            r.readsWithinInput = false;
        if (eng.maxInputPosRead() < pos + n - 1000)
            r.readsTracked = false;
    }
    return r;
}

std::vector<std::vector<float>> stereoNoise(double sec)
{
    return { dbl::dev::noise(kSr, sec, 0.5f, 11), dbl::dev::noise(kSr, sec, 0.5f, 22) };
}
} // namespace

TEST_CASE("GrainEngine: sizes scale with sample rate")
{
    GrainEngine eng;
    eng.prepare(48000.0, 2);
    CHECK(eng.grainSize() == 1440);
    CHECK(eng.hopSize() == 720);
    CHECK(eng.searchRadius() == 384);
    eng.prepare(44100.0, 1);
    CHECK(eng.grainSize() == 2 * 662);
    CHECK(eng.hopSize() == 662);
    CHECK(eng.searchRadius() == 353);
}

TEST_CASE("GrainEngine: identity reproduces delayed input")
{
    const auto in = stereoNoise(1.0);
    GrainEngine eng;
    eng.prepare(kSr, 2);
    FixedDelaySource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();
    src.delay = 1000.0;

    const size_t length = in[0].size() - static_cast<size_t>(eng.grainSize());
    const auto r = run(in, src, eng, length, 512, eng.grainSize());
    float err = 0.0f;
    for (size_t c = 0; c < 2; ++c)
        for (size_t n = static_cast<size_t>(eng.grainSize()); n < length; ++n)
            err = std::max(err, std::abs(r.out[c][n] - in[c][n - 1000]));
    CHECK(err <= 1e-5f);
}

TEST_CASE("GrainEngine: maxInputPosRead never exceeds pushed input")
{
    const auto in = stereoNoise(1.0);
    GrainEngine eng;
    eng.prepare(kSr, 2);
    FixedDelaySource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();
    src.delay = 1000.0;

    const size_t length = in[0].size() - static_cast<size_t>(eng.grainSize());
    const auto r = run(in, src, eng, length, 512, eng.grainSize());
    CHECK(r.readsWithinInput);
    CHECK(r.readsTracked);
}

TEST_CASE("GrainEngine: block-size independence")
{
    const auto in = stereoNoise(1.5);
    const size_t length = in[0].size();
    std::vector<std::vector<std::vector<float>>> outs;
    for (int block : { 1, 7, 64, 1000 })
    {
        GrainEngine eng;
        eng.prepare(kSr, 2);
        DriftSource src;
        src.hs = eng.hopSize();
        src.n = eng.grainSize();
        outs.push_back(run(in, src, eng, length, block, static_cast<int64_t>(length)).out);
    }
    CHECK(dbl::test::rmsDb(outs[0][0]) > -20.0);
    for (size_t i = 1; i < outs.size(); ++i)
        for (size_t c = 0; c < 2; ++c)
            CHECK((outs[i][c] == outs[0][c]));
}

TEST_CASE("GrainEngine: pitch factor shifts pitch")
{
    const std::vector<std::vector<float>> in { dbl::dev::harmonic(kSr, 2.0, 220.0, 0.5f) };
    GrainEngine eng;
    eng.prepare(kSr, 1);
    FixedDelaySource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();
    src.delay = 2000.0;
    src.pitch = static_cast<float>(std::exp2(50.0 / 1200.0));

    const auto r = run(in, src, eng, in[0].size(), 512, static_cast<int64_t>(in[0].size()));
    const std::span<const float> win(r.out[0].data() + 24000, 48000);
    const double f0 = dbl::test::estimateF0(win, kSr);
    const double expected = 220.0 * std::exp2(50.0 / 1200.0);
    CHECK(std::abs(f0 - expected) <= 0.003 * expected);
}

TEST_CASE("GrainEngine: extreme pitch-up suppresses foldback and tracks its furthest tap")
{
    constexpr double duration = 1.5;
    GrainEngine eng;
    eng.prepare(kSr, 1);
    FixedDelaySource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();
    src.delay = kSr * 0.4;
    src.pitch = static_cast<float>(std::exp2(2550.0 / 1200.0));
    const auto length = dbl::dev::numSamples(kSr, duration);
    const auto measure = [&](double hz) {
        const std::vector<std::vector<float>> in { dbl::dev::harmonic(kSr, duration, hz, 0.5f) };
        const auto result = run(in, src, eng, length, 1, 0);
        CHECK(result.readsWithinInput);
        return dbl::test::rmsDb(std::span<const float>(result.out[0]).subspan(32000, 32000));
    };
    const double passDb = measure(220.0), stopDb = measure(11000.0);
    CAPTURE(passDb, stopDb);
    CHECK(passDb > -12.0);
    CHECK(stopDb < passDb - 50.0);

    RingBuffer ring;
    ring.prepare(1, 48000);
    const std::vector<float> input(48000, 0.0f);
    const float* read = input.data();
    ring.push(&read, static_cast<int>(input.size()));
    // Reset just past a hop so the newest grain's right edge determines the read limit.
    const int64_t pos = 50 * src.hs + 1;
    eng.reset(pos);
    float sample = 0.0f;
    float* out = &sample;
    eng.render(ring, pos, 1, &out, src);
    CHECK(eng.maxInputPosRead() >= 51 * src.hs - src.delay + (src.hs - 1) * src.pitch + 10);
    CHECK(eng.maxInputPosRead() < ring.writePos());
}

TEST_CASE("GrainEngine: drifting read keeps pitch")
{
    const std::vector<std::vector<float>> in { dbl::dev::harmonic(kSr, 3.0, 220.0, 0.5f) };
    GrainEngine eng;
    eng.prepare(kSr, 1);
    DriftSource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();

    const auto r = run(in, src, eng, in[0].size(), 512, static_cast<int64_t>(in[0].size()));
    int bad = 0;
    for (size_t start = 24000; start + 4800 <= 120000; start += 4800)
    {
        const double f0 = dbl::test::estimateF0(std::span<const float>(r.out[0].data() + start, 4800), kSr);
        if (std::abs(f0 - 220.0) > 0.005 * 220.0)
        {
            ++bad;
            UNSCOPED_INFO("window at " << start << ": f0 = " << f0);
        }
    }
    CHECK(bad == 0);
}

TEST_CASE("GrainEngine: no clicks under drift")
{
    const std::vector<std::vector<float>> in { dbl::dev::harmonic(kSr, 3.0, 220.0, 0.5f) };
    GrainEngine eng;
    eng.prepare(kSr, 1);
    DriftSource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();

    const auto r = run(in, src, eng, in[0].size(), 512, static_cast<int64_t>(in[0].size()));
    const float stepOut = dbl::test::maxStep(r.out[0]);
    const float stepIn = dbl::test::maxStep(in[0]);
    INFO("maxStep out " << stepOut << " in " << stepIn);
    CHECK(stepOut <= 1.5f * stepIn);
}

TEST_CASE("GrainEngine: non-finite requests are silent")
{
    const auto in = stereoNoise(0.5);
    GrainEngine eng;
    eng.prepare(kSr, 2);
    NonFiniteSource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();

    const auto r = run(in, src, eng, in[0].size(), 256, static_cast<int64_t>(in[0].size()));
    bool finite = true;
    for (const auto& ch : r.out)
        for (float v : ch)
            finite = finite && std::isfinite(v) && std::abs(v) <= 1.0f;
    CHECK(finite);
    CHECK(eng.maxInputPosRead() < static_cast<int64_t>(in[0].size()));
}

namespace
{
struct SequenceSource : GrainSource
{
    int hs = 0, n = 0;
    double delay = 0.0;
    std::function<float(int64_t)> pitchOf = [](int64_t) { return 1.0f; };
    GrainRequest grainFor(int64_t k) override
    {
        return { static_cast<double>(k * hs + n / 2) - delay, pitchOf(k), 1.0f };
    }
};

float centsToFactor(double cents)
{
    return static_cast<float>(std::exp2(cents / 1200.0));
}

// Short decaying noise burst of peak 1 at `start`, added onto `x`.
void addAttack(std::vector<float>& x, size_t start, uint64_t seed, double sr = kSr)
{
    const auto burst = dbl::dev::noise(sr, 0.002, 1.0f, seed);
    float peak = 0.0f;
    std::vector<float> shaped(burst.size());
    for (size_t i = 0; i < burst.size(); ++i)
    {
        shaped[i] = burst[i] * static_cast<float>(std::exp(-static_cast<double>(i) / 30.0));
        peak = std::max(peak, std::abs(shaped[i]));
    }
    for (size_t i = 0; i < shaped.size() && start + i < x.size(); ++i)
        x[start + i] += shaped[i] / peak;
}

struct AttackStats
{
    float peak = 0.0f;     // largest |x| around the attack
    float repeated = 0.0f; // largest |x| more than 10 ms away from that peak, within +-60 ms
};

AttackStats attackStats(const std::vector<float>& out, size_t around, double sr = kSr)
{
    const auto reach = static_cast<size_t>(std::lround(0.060 * sr));
    const auto farther = static_cast<size_t>(std::lround(0.010 * sr));
    const size_t lo = around > reach ? around - reach : 0;
    const size_t hi = std::min(out.size(), around + reach);
    size_t at = lo;
    AttackStats s;
    for (size_t i = lo; i < hi; ++i)
        if (std::abs(out[i]) > s.peak)
        {
            s.peak = std::abs(out[i]);
            at = i;
        }
    for (size_t i = lo; i < hi; ++i)
        if ((i > at ? i - at : at - i) > farther)
            s.repeated = std::max(s.repeated, std::abs(out[i]));
    return s;
}
} // namespace

TEST_CASE("GrainEngine: attack with steady vowel is not repeated while pitch changes")
{
    constexpr double kDelay = 2000.0;
    struct Case
    {
        double f0;
        std::vector<double> cents;
    };
    const std::vector<Case> cases {
        { 220.0, { 0.0, 40.0, -30.0, 70.0, -60.0, 10.0 } },
        { 100.0, { 0.0, 40.0, -30.0, 70.0, -60.0, 10.0 } },
        { 220.0, { 0.0, 300.0, -300.0, 150.0, -150.0, 0.0 } },
        { 130.0, { 50.0, -50.0, 120.0, 0.0, -90.0, 30.0 } },
    };

    int bad = 0;
    for (const Case& cs : cases)
    {
        auto in0 = dbl::dev::harmonic(kSr, 6.0, cs.f0, 0.1f);
        std::vector<size_t> attacks;
        for (int i = 0; i < 14; ++i)
        {
            const size_t s = 24000 + static_cast<size_t>(i) * 19313 + static_cast<size_t>(i * i) * 37;
            attacks.push_back(s);
            addAttack(in0, s, 100 + static_cast<uint64_t>(i));
        }
        const std::vector<std::vector<float>> in { in0 };

        std::vector<float> first;
        for (int block : { 512, 64 })
        {
            GrainEngine eng;
            eng.prepare(kSr, 1);
            SequenceSource src;
            src.hs = eng.hopSize();
            src.n = eng.grainSize();
            src.delay = kDelay;
            src.pitchOf = [&](int64_t k) { return centsToFactor(cs.cents[static_cast<size_t>(((k / 2) % 6 + 6) % 6)]); };
            const auto r = run(in, src, eng, in0.size(), block, static_cast<int64_t>(in0.size()));
            for (size_t s : attacks)
            {
                const auto st = attackStats(r.out[0], s + static_cast<size_t>(kDelay));
                if (st.repeated > 0.5f) // half the input attack peak (1.0)
                    ++bad;
            }
            if (first.empty())
                first = r.out[0];
            else
                CHECK((first == r.out[0]));
        }
    }
    CHECK(bad == 0);
}
namespace
{
// Same slow +-10 % drift as DriftSource, with a constant pitch factor.
struct DriftPitchSource : GrainSource
{
    int hs = 0, n = 0;
    float pitch = 1.0f;
    GrainRequest grainFor(int64_t k) override
    {
        const double t = static_cast<double>(k * hs + n / 2);
        const double m = std::fmod(t, 24000.0);
        const double tri = m < 12000.0 ? m : 24000.0 - m;
        return { t - 3000.0 + 0.10 * tri, pitch, 1.0f };
    }
};

double rmsOf(std::span<const float> x)
{
    return std::pow(10.0, dbl::test::rmsDb(x) / 20.0);
}
} // namespace

TEST_CASE("GrainEngine: changing pitch factors stay continuous and keep their level")
{
    const std::vector<std::vector<float>> in { dbl::dev::harmonic(kSr, 4.0, 220.0, 0.5f) };
    const std::vector<double> cents { 0.0, 60.0, -50.0, 100.0, -100.0, 25.0, 0.0, -75.0 };

    for (int mode = 0; mode < 2; ++mode) // 0: a new factor every grain, 1: every 5 grains
    {
        GrainEngine eng;
        eng.prepare(kSr, 1);
        SequenceSource src;
        src.hs = eng.hopSize();
        src.n = eng.grainSize();
        src.delay = 2500.0;
        src.pitchOf = [&](int64_t k) {
            const int64_t step = mode == 0 ? k : k / 5;
            return centsToFactor(cents[static_cast<size_t>((step % 8 + 8) % 8)]);
        };
        const auto r = run(in, src, eng, in[0].size(), 512, static_cast<int64_t>(in[0].size()));

        bool finite = true;
        for (float v : r.out[0])
            finite = finite && std::isfinite(v);
        CHECK(finite);

        const std::span<const float> body(r.out[0].data() + 24000, 144000);
        const float stepOut = dbl::test::maxStep(body);
        const float stepIn = dbl::test::maxStep(in[0]);
        CHECK(stepOut <= 1.3f * stepIn);

        // 5 ms windows: an overlap built on the wrong previous samples cancels and leaves a hole in the level.
        const double ref = rmsOf(body);
        double lowest = 1e9;
        for (size_t s = 0; s + 240 <= body.size(); s += 240)
            lowest = std::min(lowest, rmsOf(body.subspan(s, 240)));
        CHECK(lowest >= 0.8 * ref);
    }
}

TEST_CASE("GrainEngine: stable tones keep their pitch with timing drift")
{
    for (double f0 : { 100.0, 220.0, 440.0 })
        for (double cents : { 0.0, 37.0, -80.0 })
        {
            const std::vector<std::vector<float>> in { dbl::dev::harmonic(kSr, 3.0, f0, 0.5f) };
            GrainEngine eng;
            eng.prepare(kSr, 1);
            DriftPitchSource src;
            src.hs = eng.hopSize();
            src.n = eng.grainSize();
            src.pitch = centsToFactor(cents);
            const auto r = run(in, src, eng, in[0].size(), 512, static_cast<int64_t>(in[0].size()));

            const double expected = f0 * std::exp2(cents / 1200.0);
            int bad = 0;
            for (size_t start = 24000; start + 12000 <= 120000; start += 12000)
            {
                const double f = dbl::test::estimateF0(std::span<const float>(r.out[0].data() + start, 12000), kSr);
                if (std::abs(f - expected) > 0.01 * expected)
                    ++bad;
            }
            INFO("f0 " << f0 << " cents " << cents);
            CHECK(bad == 0);
        }
}

TEST_CASE("GrainEngine: silence stays silent while pitch changes")
{
    const std::vector<std::vector<float>> in { dbl::dev::silence(kSr, 1.0) };
    GrainEngine eng;
    eng.prepare(kSr, 1);
    SequenceSource src;
    src.hs = eng.hopSize();
    src.n = eng.grainSize();
    src.delay = 1500.0;
    src.pitchOf = [](int64_t k) { return centsToFactor(k % 2 == 0 ? 80.0 : -120.0); };
    const auto r = run(in, src, eng, in[0].size(), 333, static_cast<int64_t>(in[0].size()));
    bool silent = true;
    for (float v : r.out[0])
        silent = silent && v == 0.0f;
    CHECK(silent);
    CHECK(r.readsWithinInput);
}

TEST_CASE("GrainEngine: block-size independence with periodic input, attacks and pitch changes")
{
    auto in0 = dbl::dev::harmonic(kSr, 2.0, 150.0, 0.1f);
    addAttack(in0, 30000, 5);
    addAttack(in0, 61234, 6);
    const std::vector<std::vector<float>> in { in0 };

    std::vector<std::vector<float>> outs;
    for (int block : { 1, 333, 4096 })
    {
        GrainEngine eng;
        eng.prepare(kSr, 1);
        SequenceSource src;
        src.hs = eng.hopSize();
        src.n = eng.grainSize();
        src.delay = 2000.0;
        src.pitchOf = [](int64_t k) { return centsToFactor(static_cast<double>((k % 5) - 2) * 35.0); };
        outs.push_back(run(in, src, eng, in0.size(), block, static_cast<int64_t>(in0.size())).out[0]);
    }
    CHECK(dbl::test::rmsDb(outs[0]) > -30.0);
    CHECK((outs[1] == outs[0]));
    CHECK((outs[2] == outs[0]));
}

namespace
{
// Constant delay; the pitch factor changes to `pitchAfter` at grain `at`.
struct PitchStepSource : GrainSource
{
    int hs = 0, n = 0;
    double delay = 0.0;
    float pitchAfter = 1.0f;
    int64_t at = 0;
    GrainRequest grainFor(int64_t k) override
    {
        return { static_cast<double>(k * hs + n / 2) - delay, k >= at ? pitchAfter : 1.0f, 1.0f };
    }
};
} // namespace

// A single-sample attack lies only in the last third of the overlap the new grain has to continue. The pitch step
// from 1 to 1.5 puts the target half a hop behind the continuation (inside the search radius). With the attack
// recognized, the grain starts exactly where the previous one continues, so both grains play the attack at known
// places. A correlation search would instead line the two copies up on top of each other.
TEST_CASE("GrainEngine: attack in the last third of the overlap is continued")
{
    constexpr int64_t kStepGrain = 60;
    constexpr double kDelay = 3000.0;
    for (double sr : { 44100.0, 48000.0 })
        for (double where : { 0.05, 0.4, 0.9 }) // position inside the last third
        {
            GrainEngine eng;
            eng.prepare(sr, 1);
            const int hs = eng.hopSize(), n = eng.grainSize();
            const int third = 2 * hs / 3;
            const int j0 = 3 * static_cast<int>(std::lround((third + where * (hs - third)) / 3.0)); // attack offset in the overlap
            REQUIRE(j0 > third);
            REQUIRE(j0 < hs);
            REQUIRE(eng.searchRadius() >= hs / 2);

            std::vector<float> in0(static_cast<size_t>((kStepGrain + 10) * hs), 0.0f);
            const int64_t q = kStepGrain * hs - static_cast<int64_t>(kDelay); // where grain K-1 continues
            in0[static_cast<size_t>(q + j0)] = 1.0f;
            const std::vector<std::vector<float>> in { in0 };

            PitchStepSource src;
            src.hs = hs;
            src.n = n;
            src.delay = kDelay;
            src.pitchAfter = 1.5f;
            src.at = kStepGrain;
            const auto r = run(in, src, eng, in0.size(), 512, static_cast<int64_t>(in0.size()));

            auto hann = [&](int j) { return 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * j / n); };
            const size_t base = static_cast<size_t>(kStepGrain * hs);
            const size_t previousCopy = base + static_cast<size_t>(j0);          // grain K-1, window index hs + j0
            const size_t continuedCopy = base + static_cast<size_t>(2 * j0 / 3); // grain K reads q + 1.5 * (2 j0 / 3)
            INFO("sr " << sr << " j0 " << j0);
            CHECK(std::abs(r.out[0][previousCopy] - hann(hs + j0)) < 1e-4);
            // At 1.5x the anti-alias filter spreads the impulse but its peak stays at the continuation.
            const auto center = r.out[0].begin() + continuedCopy;
            CHECK(std::max_element(center - 8, center + 9) == center);
            CHECK(*center > 0.4 * hann(2 * j0 / 3));
        }
}
