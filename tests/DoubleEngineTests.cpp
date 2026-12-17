#include <catch2/catch_test_macros.hpp>

#include "double/DoubleEngine.h"
#include "double/Random.h"
#include "double/dev/TestSignals.h"
#include "support/Measure.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

using dbl::DoubleEngine;
using dbl::EngineParams;

namespace
{
using Channels = std::vector<std::vector<float>>;

constexpr double kSyllableSec = 0.17;
constexpr double kSyllableStep = 0.2;
constexpr double kGapSec = 0.5;
constexpr double kFirstOnsetSec = 0.1;
constexpr double kTotalSec = 6.0;

// Syllable onsets of three phrases (6, 8, 5 syllables) separated by 0.5 s of digital silence.
std::vector<double> onsets()
{
    std::vector<double> t;
    double start = kFirstOnsetSec;
    for (int count : { 6, 8, 5 })
    {
        for (int j = 0; j < count; ++j)
            t.push_back(start + kSyllableStep * j);
        start += kSyllableStep * (count - 1) + kSyllableSec + kGapSec;
    }
    return t;
}

double secondPhraseStartSec()
{
    return kFirstOnsetSec + kSyllableStep * 5 + kSyllableSec + kGapSec;
}

std::vector<float> phrases(double sr, uint64_t seed = 3)
{
    auto x = dbl::dev::syllables(sr, onsets(), kSyllableSec, 200.0f, 0.5f, seed);
    x.resize(dbl::dev::numSamples(sr, kTotalSec), 0.0f);
    return x;
}

Channels stereoPhrases(double sr)
{
    auto r = phrases(sr, 4);
    for (float& v : r)
        v *= 0.7f;
    return { phrases(sr, 3), r };
}

EngineParams identityParams()
{
    EngineParams p;
    p.plan.timingMs = 0.0f;
    p.plan.pitchVarCents = 0.0f;
    p.plan.volumeVarDb = 0.0f;
    return p;
}

void setup(DoubleEngine& e, double sr, int chans, const EngineParams& p, int64_t start = 0)
{
    e.prepare(sr, chans, 512);
    e.setParams(p);
    e.reset(start);
}

// Feeds in[from, to) through the engine in blocks of block(i) samples; returns the processed audio.
template <class BlockFn>
Channels feed(DoubleEngine& e, const Channels& in, size_t from, size_t to, BlockFn block)
{
    Channels buf(in.size());
    for (size_t c = 0; c < in.size(); ++c)
        buf[c].assign(in[c].begin() + static_cast<std::ptrdiff_t>(from), in[c].begin() + static_cast<std::ptrdiff_t>(to));
    std::vector<float*> ptrs(in.size());
    size_t pos = 0;
    for (int64_t i = 0; pos < buf[0].size(); ++i)
    {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(block(i)), buf[0].size() - pos));
        for (size_t c = 0; c < in.size(); ++c)
            ptrs[c] = buf[c].data() + pos;
        e.process(ptrs.data(), static_cast<int>(in.size()), n);
        pos += static_cast<size_t>(n);
    }
    return buf;
}

Channels feed(DoubleEngine& e, const Channels& in, size_t from, size_t to, int block = 512)
{
    return feed(e, in, from, to, [block](int64_t) { return block; });
}

Channels feed(DoubleEngine& e, const Channels& in, int block = 512)
{
    return feed(e, in, 0, in[0].size(), block);
}

bool allFinite(const Channels& x, float limit = 1e30f)
{
    for (const auto& ch : x)
        for (float v : ch)
            if (!std::isfinite(v) || std::abs(v) > limit)
                return false;
    return true;
}

float identityError(double sr)
{
    const Channels in { phrases(sr) };
    DoubleEngine e;
    setup(e, sr, 1, identityParams());
    const auto out = feed(e, in);
    const auto lat = static_cast<size_t>(e.latencySamples());
    dbl::GrainEngine g;
    g.prepare(sr, 1);
    const auto grain = static_cast<size_t>(g.grainSize());
    float err = 0.0f;
    for (size_t n = lat + grain; n < out[0].size(); ++n)
        err = std::max(err, std::abs(out[0][n] - in[0][n - lat]));
    return err;
}

// 20 ms RMS envelope at 1 ms hop.
std::vector<double> envelope(const std::vector<float>& x, double sr)
{
    const auto hop = static_cast<size_t>(std::lround(0.001 * sr));
    const auto win = static_cast<size_t>(std::lround(0.020 * sr));
    std::vector<double> env;
    for (size_t s = 0; s + win <= x.size(); s += hop)
        env.push_back(std::pow(10.0, dbl::test::rmsDb(std::span<const float>(x.data() + s, win)) / 20.0));
    return env;
}

EngineParams isolatedTrack(int source)
{
    auto p = identityParams();
    p.tracks = p.dual = true;
    p.muteDry = source != 0;
    p.mute1 = source != 1;
    p.mute2 = source != 2;
    p.pan1 = -100.0f;
    p.pan2 = 100.0f;
    p.gain1Db = p.gain2Db = 0.0f;
    return p;
}
} // namespace

TEST_CASE("DoubleEngine: latency")
{
    DoubleEngine e;
    e.prepare(48000.0, 2, 512);
    CHECK(e.latencySamples() == 19200);
    e.prepare(44100.0, 2, 512);
    CHECK(e.latencySamples() == 17640);
}

TEST_CASE("DoubleEngine: each Tracks source shifts independently at zero variation")
{
    constexpr double sr = 48000.0, inputHz = 217.0;
    const Channels in { dbl::dev::harmonic(sr, 1.8, inputHz, 0.4f),
                        dbl::dev::harmonic(sr, 1.8, inputHz, 0.4f) };
    for (int source = 0; source < 3; ++source)
        for (float cents : { -2500.0f, -731.0f, 863.0f, 2500.0f })
        {
            auto p = isolatedTrack(source);
            float* offsets[] { &p.dryCents, &p.voice1Cents, &p.voice2Cents };
            *offsets[source] = cents;
            DoubleEngine e;
            setup(e, sr, 2, p);
            const auto channel = static_cast<size_t>(source == 2 ? 1 : 0);
            const auto output = feed(e, in);
            const auto steady = std::span<const float>(output[channel]).subspan(38400, 38400);
            const double expected = inputHz * std::exp2(cents / 1200.0);
            const double measured = dbl::test::estimateF0(steady, sr, expected * 0.9, expected * 1.1);
            CAPTURE(source, cents, measured, expected);
            CHECK(dbl::test::rmsDb(steady) > -20.0);
            CHECK(std::abs(measured - expected) < 0.005 * expected);

            std::array<dbl::TelemetryColumn, DoubleEngine::kTelemetryPending> columns;
            const int count = e.drainColumns(columns.data(), static_cast<int>(columns.size()));
            REQUIRE(count > 0);
            const auto& col = columns[static_cast<size_t>(count - 1)];
            const auto start = static_cast<size_t>(col.index * DoubleEngine::kTelemetryColumn);
            const auto window = std::span<const float>(output[channel]).subspan(start, DoubleEngine::kTelemetryColumn);
            const auto [lo, hi] = std::minmax_element(window.begin(), window.end());
            CHECK(std::array{ col.dryMin, col.voice1Min, col.voice2Min }[source] == *lo);
            CHECK(std::array{ col.dryMax, col.voice1Max, col.voice2Max }[source] == *hi);

            for (int other = 0; other < 3; ++other)
                if (other != source)
                    *offsets[other] = -cents;
            DoubleEngine independent;
            setup(independent, sr, 2, p);
            CHECK(feed(independent, in) == output);
        }
}

namespace
{
void checkOriginalPitchFade(double sr)
{
    CAPTURE(sr);
    constexpr size_t on = 28800, off = 57600, end = 76800;
    const auto fade = static_cast<size_t>(sr * 0.02), latency = static_cast<size_t>(sr * 0.4);
    const Channels in { dbl::dev::harmonic(sr, 1.8, 217.0, 0.4f),
                        dbl::dev::harmonic(sr, 1.8, 268.0, 0.3f) };
    const auto clean = isolatedTrack(0);
    auto shifted = clean;
    shifted.dryCents = 863.0f;
    auto varied = shifted;
    varied.plan.pitchVarCents = 50.0f;
    varied.plan.timingMs = 30.0f;
    varied.plan.volumeVarDb = 6.0f;
    DoubleEngine e, reference, variant;
    setup(e, sr, 2, clean);
    setup(reference, sr, 2, clean);
    setup(variant, sr, 2, clean);
    const auto dry = feed(reference, in);
    const auto before = feed(e, in, 0, on);
    CHECK(before == feed(variant, in, 0, on, 1));
    for (size_t c = 0; c < in.size(); ++c)
    {
        CHECK(std::all_of(before[c].begin(), before[c].begin() + latency, [](float x) { return x == 0.0f; }));
        CHECK(std::equal(before[c].begin() + latency, before[c].end(), in[c].begin()));
    }
    e.setParams(shifted);
    variant.setParams(varied);
    const auto pitched = feed(e, in, on, off);
    CHECK(feed(variant, in, on, off, 4097) == pitched);
    CHECK(std::abs(pitched[0][0] - dry[0][on]) <= 0.001f);
    CHECK(dbl::test::maxAbsDiff(pitched[0], std::span<const float>(dry[0]).subspan(on, off - on)) > 0.1f);

    const auto stillPitched = feed(variant, in, off, end);
    e.setParams(clean);
    const auto returned = feed(e, in, off, end);
    for (size_t c = 0; c < in.size(); ++c)
    {
        float error = 0.0f;
        for (size_t i = 0; i + 1 < fade; ++i)
        {
            const auto mix = static_cast<float>(fade - i - 1) / static_cast<float>(fade);
            const float expected = std::lerp(dry[c][off + i], stillPitched[c][i], mix);
            error = std::max(error, std::abs(returned[c][i] - expected));
        }
        CHECK(error < 1e-6f);
        CHECK(std::equal(returned[c].begin() + fade - 1, returned[c].end(),
                         in[c].begin() + off + fade - 1 - latency));
    }
    CHECK(e.latencySamples() == latency);
}
} // namespace

TEST_CASE("DoubleEngine: Original pitch crossfades and returns to exact delayed stereo")
{
    checkOriginalPitchFade(44100.0);
    checkOriginalPitchFade(48000.0);
}

TEST_CASE("DoubleEngine: extreme Tracks pitch survives seek and is block invariant")
{
    constexpr double sr = 48000.0;
    const Channels in { dbl::dev::harmonic(sr, 1.4, 207.0, 0.4f),
                        dbl::dev::harmonic(sr, 1.4, 261.0, 0.3f) };
    auto p = identityParams();
    p.tracks = p.dual = true;
    p.plan.pitchVarCents = 50.0f;
    p.plan.timingMs = 30.0f;
    p.dryCents = -2500.0f;
    p.voice1Cents = 2500.0f;
    p.voice2Cents = -2500.0f;
    DoubleEngine a, b, c;
    constexpr int64_t seek = -4117;
    setup(a, sr, 2, p, seek);
    setup(b, sr, 2, p);
    setup(c, sr, 2, p, seek);
    feed(b, in, 0, 36000);
    b.reset(seek);
    const auto out = feed(a, in, 1);
    CHECK(allFinite(out, 2.0f));
    CHECK(feed(b, in) == out);
    CHECK(feed(c, in, 8193) == out);

    std::array<dbl::TelemetryColumn, DoubleEngine::kTelemetryPending> columns;
    const int count = a.drainColumns(columns.data(), static_cast<int>(columns.size()));
    REQUIRE(count > 0);
    const auto& last = columns[static_cast<size_t>(count - 1)];
    CHECK(last.cents > 2450.0f);
    CHECK(last.cents < 2550.0f);
    CHECK(last.dryMin < -0.02f);
    CHECK(last.voice1Min < -0.02f);
    CHECK(last.voice2Min < -0.02f);
}

TEST_CASE("DoubleEngine: Tracks pitch offsets are bounded and ignored in legacy routing")
{
    constexpr double sr = 48000.0;
    const Channels in { dbl::dev::harmonic(sr, 0.8, 217.0, 0.4f) };
    auto extreme = isolatedTrack(1);
    extreme.dryCents = std::numeric_limits<float>::infinity();
    extreme.voice1Cents = 9000.0f;
    extreme.voice2Cents = std::numeric_limits<float>::quiet_NaN();
    auto bounded = isolatedTrack(1);
    bounded.voice1Cents = 2500.0f;
    DoubleEngine a, b;
    setup(a, sr, 1, extreme);
    setup(b, sr, 1, bounded);
    CHECK(feed(a, in) == feed(b, in));
    extreme.tracks = bounded.tracks = false;
    bounded.voice1Cents = 0.0f;
    for (bool dual : { false, true })
    {
        extreme.dual = bounded.dual = dual;
        a.setParams(extreme);
        b.setParams(bounded);
        a.reset(0);
        b.reset(0);
        CHECK(feed(a, in) == feed(b, in));
    }
}

TEST_CASE("DoubleEngine: identity when variation knobs are zero")
{
    CHECK(identityError(48000.0) <= 1e-4f);
}

TEST_CASE("DoubleEngine: identity at multiple sample rates")
{
    CHECK(identityError(44100.0) <= 1e-4f);
    CHECK(identityError(96000.0) <= 1e-4f);
}

TEST_CASE("DoubleEngine: block-size independence")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);

    DoubleEngine a, b, c;
    setup(a, sr, 2, {});
    setup(b, sr, 2, {});
    setup(c, sr, 2, {});
    const auto outRandom = feed(a, in, 0, in[0].size(), [](int64_t i) {
        return 1 + static_cast<int>(0.5f * (dbl::randSigned(99, i, 0) + 1.0f) * 8191.0f);
    });
    const auto out512 = feed(b, in, 512);
    const auto out1 = feed(c, in, 1);

    CHECK(dbl::test::rmsDb(out512[0]) > -40.0);
    CHECK((outRandom == out512));
    CHECK((out1 == out512));
}

TEST_CASE("DoubleEngine: deterministic by seed")
{
    constexpr double sr = 48000.0;
    const Channels in { phrases(sr) };
    EngineParams p;
    DoubleEngine a, b, c;
    setup(a, sr, 1, p);
    setup(b, sr, 1, p);
    p.plan.seed = 2;
    setup(c, sr, 1, p);
    const auto outA = feed(a, in);
    const auto outB = feed(b, in, 777);
    const auto outC = feed(c, in);
    CHECK((outA == outB));

    std::vector<float> diff(outA[0].size());
    for (size_t n = 0; n < diff.size(); ++n)
        diff[n] = outA[0][n] - outC[0][n];
    const double rel = dbl::test::rmsDb(diff) - dbl::test::rmsDb(outA[0]);
    INFO("seed 2 vs 1 difference " << rel << " dB");
    CHECK(rel > -40.0);
}

TEST_CASE("DoubleEngine: start from middle converges after silence")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);
    constexpr size_t P = 17777; // inside the first phrase
    const size_t gapEnd = dbl::dev::numSamples(sr, secondPhraseStartSec());

    DoubleEngine a, b;
    setup(a, sr, 2, {});
    setup(b, sr, 2, {}, static_cast<int64_t>(P));
    const auto outA = feed(a, in);
    const auto outB = feed(b, in, P, in[0].size());

    const size_t from = gapEnd + static_cast<size_t>(a.latencySamples());
    REQUIRE(from < in[0].size());
    size_t mismatches = 0, first = 0;
    for (size_t c = 0; c < 2; ++c)
        for (size_t n = from; n < in[0].size(); ++n)
            if (outA[c][n] != outB[c][n - P] && mismatches++ == 0)
                first = n;
    INFO("first mismatch at " << first);
    CHECK(mismatches == 0);
    CHECK(dbl::test::rmsDb(std::span<const float>(outA[0].data() + from, in[0].size() - from)) > -40.0);
}

TEST_CASE("DoubleEngine: transport jump")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);
    const size_t s1 = dbl::dev::numSamples(sr, 1.0);
    const size_t s2 = dbl::dev::numSamples(sr, 2.0);
    const size_t s4 = dbl::dev::numSamples(sr, 4.0);
    const size_t s5 = dbl::dev::numSamples(sr, 5.0);

    DoubleEngine e;
    setup(e, sr, 2, {});
    const auto part1 = feed(e, in, 0, s2);
    e.reset(static_cast<int64_t>(s5));
    const auto part2 = feed(e, in, s5, in[0].size());
    e.reset(static_cast<int64_t>(s1));
    const auto part3 = feed(e, in, s1, s4);
    CHECK(e.nextPos() == static_cast<int64_t>(s4));

    DoubleEngine fresh;
    setup(fresh, sr, 2, {}, static_cast<int64_t>(s1));
    const auto ref = feed(fresh, in, s1, s4);

    CHECK(allFinite(part1));
    CHECK(allFinite(part2));
    CHECK(allFinite(part3));
    CHECK((part3 == ref));
    CHECK(dbl::test::rmsDb(ref[0]) > -40.0);
}

TEST_CASE("DoubleEngine: stereo identical channels stay identical")
{
    constexpr double sr = 48000.0;
    const auto x = phrases(sr);
    const Channels in { x, x };
    DoubleEngine e;
    setup(e, sr, 2, {});
    const auto out = feed(e, in, 300);
    CHECK(dbl::test::rmsDb(out[0]) > -40.0);
    CHECK((out[0] == out[1]));
}

TEST_CASE("DoubleEngine: timing stays bounded")
{
    constexpr double sr = 48000.0;
    const Channels in { phrases(sr) };
    EngineParams p;
    p.plan.timingMs = 30.0f;
    DoubleEngine e;
    setup(e, sr, 1, p);
    const auto out = feed(e, in);
    const auto lat = static_cast<size_t>(e.latencySamples());

    std::vector<float> delayed(in[0].size(), 0.0f);
    std::copy(in[0].begin(), in[0].end() - static_cast<std::ptrdiff_t>(lat), delayed.begin() + static_cast<std::ptrdiff_t>(lat));
    const auto envIn = envelope(delayed, sr);
    const auto envOut = envelope(out[0], sr);

    constexpr int kMaxLagMs = 80;
    const int latMs = static_cast<int>(lat * 1000 / static_cast<size_t>(sr));
    int worst = 0;
    for (double onset : onsets())
    {
        const int m0 = static_cast<int>(std::lround(onset * 1000.0)) + latMs - 20;
        const int m1 = static_cast<int>(std::lround((onset + kSyllableSec) * 1000.0)) + latMs + 20;
        REQUIRE(m1 + kMaxLagMs < static_cast<int>(envOut.size()));
        int bestLag = 0;
        double best = -1.0;
        for (int lag = -kMaxLagMs; lag <= kMaxLagMs; ++lag)
        {
            double xy = 0.0, xx = 0.0, yy = 0.0;
            for (int m = m0; m < m1; ++m)
            {
                const double a = envIn[static_cast<size_t>(m)];
                const double b = envOut[static_cast<size_t>(m + lag)];
                xy += a * b;
                xx += a * a;
                yy += b * b;
            }
            const double r = xx * yy > 0.0 ? xy / std::sqrt(xx * yy) : 0.0;
            if (r > best)
            {
                best = r;
                bestLag = lag;
            }
        }
        UNSCOPED_INFO("syllable at " << onset << " s: lag " << bestLag << " ms");
        worst = std::max(worst, std::abs(bestLag));
    }
    CHECK(worst <= 30 + 6);
}

TEST_CASE("DoubleEngine: coherence drops with new defaults")
{
    constexpr double sr = 48000.0;
    const Channels in { phrases(sr) };
    auto coherence = [&](const EngineParams& p) {
        DoubleEngine e;
        setup(e, sr, 1, p);
        const auto out = feed(e, in);
        const auto lat = static_cast<size_t>(e.latencySamples());
        std::vector<float> delayed(in[0].size(), 0.0f);
        std::copy(in[0].begin(), in[0].end() - static_cast<std::ptrdiff_t>(lat), delayed.begin() + static_cast<std::ptrdiff_t>(lat));
        return dbl::test::meanCoherence(delayed, out[0], sr);
    };

    // same timing (30 ms, min offset 12), so the drop comes from pitch decorrelation, not from the delay itself
    EngineParams noPitch;
    noPitch.plan.timingMs = 30.0f;
    noPitch.plan.minOffsetMs = 12.0f;
    noPitch.plan.pitchVarCents = 0.0f;
    EngineParams withPitch = noPitch;
    withPitch.plan.pitchVarCents = 12.0f;
    const double cOld = coherence(noPitch);
    const double cNew = coherence(withPitch);

    EngineParams v1;
    v1.plan.timingMs = 20.0f;
    v1.plan.minOffsetMs = 0.0f;
    v1.plan.pitchVarCents = 6.0f;
    const double cV1 = coherence(v1);
    const double cDefaults = coherence({});

    INFO("coherence pitch 0 " << cOld << ", pitch 12 " << cNew << "; v1-like " << cV1 << ", new defaults " << cDefaults);
    // MSC misses the time-varying comb sweep heard as phasing, so this is only a sanity bound
    CHECK(cNew <= cOld + 0.02);
    CHECK(cDefaults < cV1);
}

TEST_CASE("DoubleEngine: extreme input stays finite")
{
    constexpr double sr = 48000.0;
    const size_t sec = dbl::dev::numSamples(sr, 1.0);
    std::vector<float> x;
    for (size_t n = 0; n < 2 * sec; ++n)
        x.push_back(((n / 240) % 2 == 0 ? 1.0f : -1.0f) + 0.5f); // 100 Hz full-scale square + DC 0.5
    x.resize(3 * sec, 0.0f);
    for (size_t n = 0; n < sec; ++n)
        x.push_back(n % 2 == 0 ? 1e-38f : -1e-38f);
    x.resize(x.size() + sec, 0.0f);
    const Channels in { x, x };

    DoubleEngine e;
    setup(e, sr, 2, {});
    const auto out = feed(e, in);
    CHECK(allFinite(out, 4.0f));
    CHECK(dbl::test::rmsDb(out[0]) > -20.0);
}

TEST_CASE("DoubleEngine: param change mid-stream")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);
    EngineParams p;
    p.plan.timingMs = 0.0f;
    DoubleEngine e;
    setup(e, sr, 2, p);
    const size_t half = in[0].size() / 2;
    const auto first = feed(e, in, 0, half);
    p.plan.timingMs = 60.0f;
    p.plan.seed = 77;
    p.plan.stretchLimit = 0.30f;
    e.setParams(p);
    const auto second = feed(e, in, half, in[0].size());

    CHECK(allFinite(first));
    CHECK(allFinite(second));
    CHECK(e.boundaryCount() > 10);
    CHECK(e.plannerCommitClampCount() == 0);
}

TEST_CASE("DoubleEngine: output gain change is ramped over 20 ms")
{
    constexpr double sr = 48000.0;
    const Channels in { phrases(sr) };
    EngineParams quiet;
    quiet.outputGainDb = -24.0f;
    DoubleEngine e, ref;
    setup(e, sr, 1, quiet);
    setup(ref, sr, 1, {});

    const size_t change = dbl::dev::numSamples(sr, 1.0) + 7; // output here reflects input inside a syllable
    const auto before = feed(e, in, 0, change, 300);
    e.setParams({});
    const auto after = feed(e, in, change, in[0].size(), 300);
    const auto full = feed(ref, in, 300);

    std::vector<float> out(before[0]);
    out.insert(out.end(), after[0].begin(), after[0].end());
    const double g0 = std::pow(10.0, -24.0 / 20.0);
    const double maxStep = (1.0 - g0) / (0.02 * sr) + 1e-5;
    const size_t rampEnd = change + dbl::dev::numSamples(sr, 0.02) + 2 * DoubleEngine::kChunk;

    double worst = 0.0, last = g0;
    bool haveLast = false;
    for (size_t n = change - 1000; n < rampEnd + 1000; ++n)
    {
        if (std::abs(full[0][n]) < 1e-3f)
        {
            haveLast = false;
            continue;
        }
        const double g = static_cast<double>(out[n]) / full[0][n];
        if (haveLast)
            worst = std::max(worst, std::abs(g - last));
        if (n < change)
            REQUIRE(std::abs(g - g0) < 1e-5);
        if (n >= rampEnd)
            REQUIRE(std::abs(g - 1.0) < 1e-5);
        last = g;
        haveLast = true;
    }
    INFO("max per-sample gain step " << worst << ", allowed " << maxStep);
    CHECK(worst <= maxStep);
    CHECK(worst > 0.0);
}

TEST_CASE("DoubleEngine: commit margin holds")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto in = stereoPhrases(sr);
        DoubleEngine e;
        setup(e, sr, 2, {});
        feed(e, in);
        INFO("sample rate " << sr);
        CHECK(e.boundaryCount() > 10);
        CHECK(e.plannerCommitClampCount() == 0);
    }
}

TEST_CASE("DoubleEngine: commit margin holds at maximum timing")
{
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto in = stereoPhrases(sr);
        for (uint64_t seed : { 1u, 2u, 3u })
        {
            EngineParams p;
            p.plan.timingMs = 60.0f;
            p.plan.stretchLimit = 0.30f;
            p.plan.seed = seed;
            DoubleEngine e;
            setup(e, sr, 2, p);
            feed(e, in);
            INFO("sample rate " << sr << ", seed " << seed);
            CHECK(e.boundaryCount() > 10);
            CHECK(e.plannerCommitClampCount() == 0);
        }
    }
}

TEST_CASE("DoubleEngine: non-finite input is treated as silence")
{
    constexpr double sr = 48000.0;
    const auto clean = stereoPhrases(sr);
    auto dirty = clean;
    const size_t burst = dbl::dev::numSamples(sr, 0.55); // inside the first phrase
    const float specials[] = { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                               -std::numeric_limits<float>::infinity() };
    REQUIRE(dbl::test::rmsDb(std::span<const float>(clean[0].data() + burst, 480)) > -30.0);
    for (size_t n = 0; n < 480; ++n)
        for (size_t c = 0; c < 2; ++c)
            dirty[c][burst + n] = specials[(n + c) % 3];
    auto zeroed = clean;
    for (size_t c = 0; c < 2; ++c)
        std::fill(zeroed[c].begin() + static_cast<std::ptrdiff_t>(burst), zeroed[c].begin() + static_cast<std::ptrdiff_t>(burst + 480), 0.0f);

    DoubleEngine a, b;
    setup(a, sr, 2, {});
    setup(b, sr, 2, {});
    const auto outDirty = feed(a, dirty);
    const auto outZeroed = feed(b, zeroed);

    CHECK(allFinite(outDirty, 4.0f));
    const size_t from = dbl::dev::numSamples(sr, secondPhraseStartSec()) + static_cast<size_t>(a.latencySamples());
    size_t mismatchesAfterGap = 0, mismatches = 0;
    for (size_t c = 0; c < 2; ++c)
        for (size_t n = 0; n < outDirty[c].size(); ++n)
            if (outDirty[c][n] != outZeroed[c][n])
            {
                ++mismatches;
                mismatchesAfterGap += n >= from ? 1u : 0u;
            }
    CHECK(mismatchesAfterGap == 0);
    CHECK(mismatches == 0); // sanitised to exact zeros, so identical from the start
    CHECK(dbl::test::rmsDb(std::span<const float>(outDirty[0].data() + from, outDirty[0].size() - from)) > -40.0);
}

TEST_CASE("DoubleEngine: performance", "[perf]")
{
#ifndef NDEBUG
    SKIP("performance is only measured in optimized builds");
#else
    constexpr double sr = 48000.0;
    const auto a = stereoPhrases(sr);
    Channels in(2);
    for (size_t c = 0; c < 2; ++c)
    {
        in[c] = a[c];
        in[c].insert(in[c].end(), a[c].begin(), a[c].end());
        in[c].resize(dbl::dev::numSamples(sr, 10.0));
    }
    DoubleEngine e;
    setup(e, sr, 2, {});
    const auto t0 = std::chrono::steady_clock::now();
    const auto out = feed(e, in, 512);
    const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    INFO("10 s stereo processed in " << sec << " s");
    CHECK(sec < 3.0);
    CHECK(allFinite(out));
#endif
}

namespace
{
struct MixGains
{
    double aL, aR, bL, bR;
};

MixGains mixGains(float panL, float panR, bool link)
{
    const double k = std::pow(10.0, -6.0 / 20.0);
    const double pi = 3.14159265358979323846;
    const double l = static_cast<double>(panL), r = static_cast<double>(link ? panL : panR);
    const double a = (1.0 - l / 100.0) * pi / 4.0, b = (1.0 + r / 100.0) * pi / 4.0;
    return { k * std::cos(a), k * std::sin(a), k * std::cos(b), k * std::sin(b) };
}

EngineParams dualParams(const EngineParams& base = identityParams())
{
    EngineParams p = base;
    p.dual = true;
    return p;
}

std::vector<float> monoOf(const Channels& c)
{
    std::vector<float> m(c[0].size(), 0.0f);
    for (const auto& ch : c)
        for (size_t n = 0; n < m.size(); ++n)
            m[n] += ch[n] / static_cast<float>(c.size());
    return m;
}

double relDiffDb(const std::vector<float>& a, const std::vector<float>& b)
{
    std::vector<float> d(a.size());
    for (size_t n = 0; n < d.size(); ++n)
        d[n] = a[n] - b[n];
    return dbl::test::rmsDb(d) - dbl::test::rmsDb(a);
}

float maxAbsDiffFrom(const std::vector<float>& a, const std::vector<float>& b, size_t from, size_t to)
{
    float m = 0.0f;
    for (size_t n = from; n < to; ++n)
        m = std::max(m, std::abs(a[n] - b[n]));
    return m;
}
} // namespace

TEST_CASE("Dual: dry is the input read at exactly t-L, per channel, and -60 dB mutes it")
{
    for (double sr : { 48000.0, 44100.0 })
    {
        const auto in = stereoPhrases(sr);
        EngineParams p = dualParams({}); // default drift: the wet voices are shifted, the dry never is
        p.panL = 60.0f;
        p.panR = 20.0f;
        p.panLink = false;
        p.dryGainDb = 0.0f;
        EngineParams muted = p;
        muted.dryGainDb = -60.0f;
        EngineParams deeper = p;
        deeper.dryGainDb = -90.0f;

        DoubleEngine a, b, c;
        setup(a, sr, 2, p);
        setup(b, sr, 2, muted);
        setup(c, sr, 2, deeper);
        const auto withDry = feed(a, in, 333);
        const auto noDry = feed(b, in, 333);
        const auto noDry2 = feed(c, in, 512);
        const auto lat = static_cast<size_t>(a.latencySamples());

        INFO("sample rate " << sr);
        CHECK(dbl::test::rmsDb(noDry[0]) > -40.0);
        CHECK((noDry == noDry2));
        for (size_t ch = 0; ch < 2; ++ch)
        {
            float worst = 0.0f;
            for (size_t n = 0; n < in[0].size(); ++n)
            {
                const float dry = n >= lat ? in[ch][n - lat] : 0.0f;
                worst = std::max(worst, std::abs(withDry[ch][n] - noDry[ch][n] - dry));
            }
            CHECK(worst <= 2e-6f);
        }
    }
}

TEST_CASE("Dual: dry impulse lands at L and mix gains follow the equal-power law")
{
    struct Case
    {
        float panL, panR;
        bool link;
        float dryDb;
    };
    const Case cases[] = { { 100.f, 100.f, true, 0.f }, { 0.f, 100.f, true, -6.f }, { 0.f, 100.f, false, -60.f },
                           { 100.f, 0.f, false, -3.f }, { 100.f, 0.f, true, 0.f },  { 50.f, 25.f, false, 0.f },
                           { 0.f, 0.f, false, 0.f } };
    for (double sr : { 48000.0, 96000.0 })
        for (const Case& cs : cases)
            for (int chans : { 1, 2 })
            {
                // all variations are zero, so both wet voices are the delayed mean of the channels
                Channels in(static_cast<size_t>(chans), std::vector<float>(dbl::dev::numSamples(sr, 1.2), 0.0f));
                for (size_t n = 0; n < in[0].size(); ++n)
                {
                    const double ph = static_cast<double>(n) / sr;
                    in[0][n] = 0.4f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 220.0 * ph));
                    if (chans == 2)
                        in[1][n] = 0.25f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 330.0 * ph + 1.0));
                }
                in[0][3000] += 1.0f;

                EngineParams p = dualParams();
                p.panL = cs.panL;
                p.panR = cs.panR;
                p.panLink = cs.link;
                p.dryGainDb = cs.dryDb;
                DoubleEngine e;
                setup(e, sr, chans, p);
                const auto out = feed(e, in, 777);
                const auto lat = static_cast<size_t>(e.latencySamples());
                const auto g = mixGains(cs.panL, cs.panR, cs.link);
                const double dry = cs.dryDb <= -60.0f ? 0.0 : std::pow(10.0, static_cast<double>(cs.dryDb) / 20.0);
                const size_t grain = static_cast<size_t>(e.grainSize());

                double worst = 0.0;
                for (size_t n = lat + grain; n < in[0].size(); ++n)
                {
                    const size_t m = n - lat;
                    const double x0 = in[0][m], x1 = chans == 2 ? in[1][m] : x0;
                    const double wet = chans == 2 ? 0.5 * (x0 + x1) : x0;
                    const double left = dry * x0 + wet * (g.aL + g.bL);
                    const double right = dry * x1 + wet * (g.aR + g.bR);
                    if (chans == 2)
                    {
                        worst = std::max(worst, std::abs(static_cast<double>(out[0][n]) - left));
                        worst = std::max(worst, std::abs(static_cast<double>(out[1][n]) - right));
                    }
                    else
                        worst = std::max(worst, std::abs(static_cast<double>(out[0][n]) - 0.5 * (left + right)));
                }
                INFO("sr " << sr << " pans " << cs.panL << "/" << cs.panR << " link " << cs.link << " dry " << cs.dryDb
                           << " channels " << chans);
                CHECK(worst <= 2e-3);
                // nothing is audible before the latency has passed
                for (size_t n = 0; n < lat; ++n)
                    REQUIRE(std::abs(out[0][n]) <= 1e-6f);
            }
}

TEST_CASE("Dual: dry impulse at exactly L")
{
    constexpr double sr = 48000.0;
    Channels in(2, std::vector<float>(dbl::dev::numSamples(sr, 1.0), 0.0f));
    in[0][5000] = 1.0f;
    in[1][5000] = -0.5f;
    EngineParams p = dualParams();
    p.dryGainDb = 0.0f;
    EngineParams m = p;
    m.dryGainDb = -60.0f;
    DoubleEngine a, b;
    setup(a, sr, 2, p);
    setup(b, sr, 2, m);
    const auto withDry = feed(a, in, 100);
    const auto noDry = feed(b, in, 100);
    const auto lat = static_cast<size_t>(a.latencySamples());
    for (size_t n = 0; n < in[0].size(); ++n)
    {
        const float d0 = withDry[0][n] - noDry[0][n], d1 = withDry[1][n] - noDry[1][n];
        REQUIRE(d0 == (n == 5000 + lat ? 1.0f : 0.0f));
        REQUIRE(d1 == (n == 5000 + lat ? -0.5f : 0.0f));
    }
}

TEST_CASE("Dual: voices are distinct for a mono source and the secondary is not a copy")
{
    for (double sr : { 48000.0, 96000.0 })
    {
        const auto x = phrases(sr);
        const Channels in { x, x };
        EngineParams single;
        EngineParams p = dualParams({});
        p.dryGainDb = -60.0f; // muted dry
        p.panL = 100.0f;      // linked: voice 1 hard left, voice 2 hard right
        p.panLink = true;

        DoubleEngine s, d;
        setup(s, sr, 2, single);
        setup(d, sr, 2, p);
        const auto ref = feed(s, in, 400);
        const auto out = feed(d, in, 400);
        const double k = std::pow(10.0, -6.0 / 20.0);

        INFO("sample rate " << sr);
        CHECK(dbl::test::rmsDb(out[0]) > -40.0);
        CHECK(dbl::test::rmsDb(out[1]) > -40.0);
        // the left side is the primary voice, which is the Single voice (timing 30 ms is not capped)
        float worst = 0.0f;
        for (size_t n = 0; n < x.size(); ++n)
            worst = std::max(worst, std::abs(out[0][n] - static_cast<float>(k) * ref[0][n]));
        CHECK(worst <= 1e-5f);
        // the right side is the independently randomised secondary voice
        CHECK(relDiffDb(out[0], out[1]) > -20.0);
    }
}

TEST_CASE("Dual: deterministic stereo across block sizes and sample rates")
{
    for (double sr : { 48000.0, 44100.0 })
    {
        const auto in = stereoPhrases(sr);
        EngineParams p = dualParams({});
        p.panL = 70.0f;
        p.panR = 40.0f;
        p.panLink = false;
        p.dryGainDb = -6.0f;
        p.outputGainDb = -3.0f;

        DoubleEngine a, b, c, d;
        setup(a, sr, 2, p);
        setup(b, sr, 2, p);
        setup(c, sr, 2, p);
        setup(d, sr, 2, p);
        const auto out512 = feed(a, in, 512);
        const auto out1 = feed(b, in, 1);
        const auto out8192 = feed(c, in, 8192);
        const auto outRandom = feed(d, in, 0, in[0].size(), [](int64_t i) {
            return 1 + static_cast<int>(0.5f * (dbl::randSigned(99, i, 0) + 1.0f) * 8191.0f);
        });

        INFO("sample rate " << sr);
        CHECK(dbl::test::rmsDb(out512[0]) > -40.0);
        CHECK(dbl::test::rmsDb(out512[1]) > -40.0);
        CHECK((out1 == out512));
        CHECK((out8192 == out512));
        CHECK((outRandom == out512));
        CHECK(relDiffDb(out512[0], out512[1]) > -20.0); // L and R really differ
        CHECK(allFinite(out512, 4.0f));
    }
}

TEST_CASE("Dual: mono fold is the mean of the stereo mix")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);
    EngineParams p = dualParams({});
    p.panL = 80.0f;
    p.panR = 30.0f;
    p.panLink = false;
    p.dryGainDb = -4.0f;

    // a one-channel instance sees the mean of the stereo input, as the plugin feeds it
    Channels mono { monoOf(in) };
    DoubleEngine m;
    setup(m, sr, 1, p);
    const auto out = feed(m, mono, 512);

    // the same single channel through a stereo instance and a mono host buffer
    DoubleEngine s;
    setup(s, sr, 2, p);
    Channels host { mono[0] };
    const auto fromStereo = feed(s, host, 512);

    CHECK(dbl::test::rmsDb(out[0]) > -40.0);
    CHECK(allFinite(out, 4.0f));
    CHECK(allFinite(fromStereo, 4.0f));

    // with identical channels the stereo instance's two sides are the pan law applied to one signal; their mean
    // is the one-channel result
    Channels dup { mono[0], mono[0] };
    DoubleEngine t;
    setup(t, sr, 2, p);
    const auto both = feed(t, dup, 512);
    float worst = 0.0f;
    for (size_t n = 0; n < out[0].size(); ++n)
        worst = std::max(worst, std::abs(out[0][n] - 0.5f * (both[0][n] + both[1][n])));
    CHECK(worst <= 1e-6f);
    CHECK((fromStereo[0].size() == out[0].size()));
    float foldWorst = 0.0f;
    for (size_t n = 0; n < out[0].size(); ++n)
        foldWorst = std::max(foldWorst, std::abs(fromStereo[0][n] - out[0][n]));
    CHECK(foldWorst <= 1e-6f);
}

TEST_CASE("Dual: toggling after warm-up crossfades over 20 ms")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);
    const size_t change = dbl::dev::numSamples(sr, 1.0) + 7; // output here reflects input inside a syllable
    const size_t ramp = dbl::dev::numSamples(sr, 0.02) + 2 * DoubleEngine::kChunk;

    for (bool toDual : { true, false })
    {
        EngineParams on = dualParams(), off = identityParams();
        on.dryGainDb = -3.0f;
        off.dryGainDb = -3.0f;
        const EngineParams& from = toDual ? off : on;
        const EngineParams& to = toDual ? on : off;

        DoubleEngine e, refFrom, refTo;
        setup(e, 48000.0, 2, from);
        setup(refFrom, 48000.0, 2, from);
        setup(refTo, 48000.0, 2, to);
        const auto before = feed(e, in, 0, change, 300);
        e.setParams(to);
        const auto after = feed(e, in, change, in[0].size(), 300);
        const auto a = feed(refFrom, in, 300);
        const auto b = feed(refTo, in, 300);

        INFO("to dual " << toDual);
        REQUIRE(allFinite(before, 4.0f));
        REQUIRE(allFinite(after, 4.0f));
        for (size_t c = 0; c < 2; ++c)
        {
            std::vector<float> out(before[c]);
            out.insert(out.end(), after[c].begin(), after[c].end());
            CHECK(maxAbsDiffFrom(out, a[c], 0, change) == 0.0f);
            CHECK(maxAbsDiffFrom(out, b[c], change + ramp, out.size()) <= 1e-5f);
            // not a step: the old and the new sound are blended in between
            CHECK(maxAbsDiffFrom(out, b[c], change, change + ramp) > 1e-3f);
            CHECK(maxAbsDiffFrom(out, a[c], change, change + ramp) > 1e-3f);
            // no sample-to-sample jump beyond what the signal itself does
            float step = 0.0f, signalStep = 0.0f;
            for (size_t n = change; n < change + ramp; ++n)
            {
                step = std::max(step, std::abs(out[n] - out[n - 1]));
                signalStep = std::max(signalStep, std::max(std::abs(a[c][n] - a[c][n - 1]), std::abs(b[c][n] - b[c][n - 1])));
            }
            CHECK(step <= 3.0f * signalStep + 1e-3f);
        }
    }
}

TEST_CASE("Dual: output gain is applied once, last")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);
    EngineParams loud = dualParams({});
    loud.panL = 100.0f;
    loud.panLink = false;
    loud.panR = 30.0f;
    EngineParams quiet = loud;
    quiet.outputGainDb = -9.0f;
    DoubleEngine a, b;
    setup(a, sr, 2, loud);
    setup(b, sr, 2, quiet);
    const auto x = feed(a, in);
    const auto y = feed(b, in);
    const auto gain = static_cast<float>(std::pow(10.0, -9.0 / 20.0));
    for (size_t c = 0; c < 2; ++c)
        for (size_t n = 0; n < x[c].size(); ++n)
            REQUIRE(std::abs(y[c][n] - gain * x[c][n]) <= 1e-6f);
}

TEST_CASE("Dual: pan and dry changes are ramped without clicks")
{
    constexpr double sr = 48000.0;
    Channels in(2, dbl::dev::sine(sr, 2.0, 200.0, 0.5f));
    EngineParams p = dualParams();
    p.dryGainDb = 0.0f;
    p.panL = 100.0f;
    DoubleEngine e;
    setup(e, sr, 2, p);
    const size_t change = dbl::dev::numSamples(sr, 1.0) + 3;
    const auto before = feed(e, in, 0, change, 256);
    p.panL = 0.0f;
    p.dryGainDb = -60.0f;
    e.setParams(p);
    const auto after = feed(e, in, change, in[0].size(), 256);
    std::vector<float> out(before[0]);
    out.insert(out.end(), after[0].begin(), after[0].end());
    // a 200 Hz sine at 0.5 changes by at most 2*pi*200/48000*0.5 per sample; the ramps move the gain by < 2 in 960 samples
    float worst = 0.0f;
    for (size_t n = change - 500; n < change + 3000; ++n)
        worst = std::max(worst, std::abs(out[n] - out[n - 1]));
    CHECK(worst < 0.05f);
}

TEST_CASE("Dual: timing is capped at 30 ms and Single keeps 60 ms")
{
    constexpr double sr = 48000.0;
    const Channels in { phrases(sr) };
    auto maxShiftMs = [&](bool dual) {
        EngineParams p;
        p.dual = dual;
        p.plan.timingMs = 60.0f;
        p.plan.minOffsetMs = 40.0f; // above the Dual cap: it lowers with the cap
        p.plan.variation = 1.0f;
        DoubleEngine e;
        setup(e, sr, 1, p);
        float best = 0.0f;
        std::vector<float> buf(in[0].begin(), in[0].end());
        dbl::TelemetryColumn cols[DoubleEngine::kTelemetryPending];
        for (size_t pos = 0; pos < buf.size(); pos += 4096)
        {
            float* ch = buf.data() + pos;
            e.process(&ch, 1, static_cast<int>(std::min<size_t>(4096, buf.size() - pos)));
            const int n = e.drainColumns(cols, DoubleEngine::kTelemetryPending);
            for (int i = 0; i < n; ++i)
                best = std::max(best, std::abs(cols[i].shiftMs));
        }
        return best;
    };
    const float single = maxShiftMs(false), dual = maxShiftMs(true);
    INFO("max shift Single " << single << " ms, Dual " << dual << " ms");
    CHECK(single > 40.0f);
    CHECK(single <= 60.5f);
    CHECK(dual > 12.0f);
    CHECK(dual <= 30.5f);
}

TEST_CASE("Dual: negative transport positions")
{
    for (int64_t start : { int64_t { -20000 }, int64_t { -19993 }, int64_t { -48000 * 3 } })
    {
        constexpr double sr = 48000.0;
        const auto in = stereoPhrases(sr);
        EngineParams p = dualParams({});
        EngineParams m = p;
        m.dryGainDb = -60.0f;
        DoubleEngine a, b, c;
        setup(a, sr, 2, p, start);
        setup(b, sr, 2, m, start);
        setup(c, sr, 2, p, start);
        const auto withDry = feed(a, in, 300);
        const auto noDry = feed(b, in, 300);
        const auto other = feed(c, in, 1);
        const auto lat = static_cast<size_t>(a.latencySamples());
        INFO("start " << start);
        CHECK(a.nextPos() == start + static_cast<int64_t>(in[0].size()));
        CHECK(allFinite(withDry, 4.0f));
        CHECK(dbl::test::rmsDb(noDry[0]) > -40.0);
        CHECK((other == withDry));
        float worst = 0.0f;
        for (size_t n = 0; n < in[0].size(); ++n)
            worst = std::max(worst, std::abs(withDry[0][n] - noDry[0][n] - (n >= lat ? in[0][n - lat] : 0.0f)));
        CHECK(worst <= 2e-6f);
    }
}

TEST_CASE("Dual: parameters set after reset apply from the first processed sample")
{
    constexpr double sr = 48000.0;
    const auto in = stereoPhrases(sr);
    EngineParams p = dualParams({});
    p.outputGainDb = -12.0f;
    p.dryGainDb = -6.0f;
    p.panL = 25.0f;

    // old parameters at reset time, new ones set afterwards: same take as setting them before reset
    DoubleEngine a, b;
    a.prepare(sr, 2, 512);
    a.reset(-7777);
    a.setParams(p);
    setup(b, sr, 2, p, -7777);
    CHECK((feed(a, in, 700) == feed(b, in, 700)));

    // and again after an earlier take with other parameters
    a.setParams({});
    feed(a, in, 0, 5000, 100);
    a.reset(-40000);
    a.setParams(p);
    b.reset(-40000);
    CHECK((feed(a, in, 100) == feed(b, in, 100)));
}
TEST_CASE("Dual: the two voices lead and lag the original on opposite sides")
{
    constexpr double sr = 48000.0;
    const auto x = phrases(sr);
    const Channels in { x, x };
    EngineParams p = dualParams({});
    p.dryGainDb = -60.0f;
    p.panL = 100.0f;
    p.panLink = true;
    DoubleEngine e;
    setup(e, sr, 2, p);
    const auto out = feed(e, in, 512);
    const auto lat = static_cast<size_t>(e.latencySamples());

    std::vector<float> delayed(x.size(), 0.0f);
    std::copy(x.begin(), x.end() - static_cast<std::ptrdiff_t>(lat), delayed.begin() + static_cast<std::ptrdiff_t>(lat));
    const auto envIn = envelope(delayed, sr);
    const auto envA = envelope(out[0], sr);
    const auto envB = envelope(out[1], sr);
    const int latMs = static_cast<int>(lat * 1000 / static_cast<size_t>(sr));

    auto lagOf = [&](const std::vector<double>& envOut, double onset) {
        const int m0 = static_cast<int>(std::lround(onset * 1000.0)) + latMs - 20;
        const int m1 = static_cast<int>(std::lround((onset + kSyllableSec) * 1000.0)) + latMs + 20;
        int bestLag = 0;
        double best = -1.0;
        for (int lag = -60; lag <= 60; ++lag)
        {
            double xy = 0.0, xx = 0.0, yy = 0.0;
            for (int m = m0; m < m1; ++m)
            {
                const double a = envIn[static_cast<size_t>(m)], b = envOut[static_cast<size_t>(m + lag)];
                xy += a * b;
                xx += a * a;
                yy += b * b;
            }
            const double r = xx * yy > 0.0 ? xy / std::sqrt(xx * yy) : 0.0;
            if (r > best)
            {
                best = r;
                bestLag = lag;
            }
        }
        return bestLag;
    };

    int opposite = 0, counted = 0;
    const auto starts = onsets();
    for (size_t i = 0; i < starts.size(); ++i)
    {
        if (i == 0 || i == 6 || i == 14) // the first syllable of a phrase is still ramping up
            continue;
        const int la = lagOf(envA, starts[i]), lb = lagOf(envB, starts[i]);
        UNSCOPED_INFO("syllable at " << starts[i] << " s: lags " << la << " / " << lb << " ms");
        ++counted;
        opposite += (la > 0 && lb < 0) || (la < 0 && lb > 0) ? 1 : 0;
    }
    CHECK(opposite >= counted - 2);
}
TEST_CASE("Dual: voices stay on opposite sides after short gaps between phrases")
{
    constexpr double sr = 48000.0;
    // two phrases of five syllables, 70 ms of silence between them: long enough to be a phrase break, short enough
    // that the shifts have not returned to zero, so a voice may be forced to keep its side
    int measured = 0, wrong = 0;
    for (uint64_t seed = 1; seed <= 40; ++seed)
        for (double gapSec : { 0.065, 0.075, 0.09 })
        {
            std::vector<double> on;
            for (int j = 0; j < 5; ++j)
                on.push_back(0.1 + 0.2 * j);
            const double second = 0.1 + 0.2 * 4 + 0.17 + gapSec;
            for (int j = 0; j < 5; ++j)
                on.push_back(second + 0.2 * j);
            auto x = dbl::dev::syllables(sr, on, 0.17, 200.0f, 0.5f, 3);
            x.resize(dbl::dev::numSamples(sr, 3.0), 0.0f);
            const Channels in { x, x };
            EngineParams p = dualParams({});
            p.plan.seed = seed;
            p.plan.variation = 1.0f;
            p.dryGainDb = -60.0f;
            p.panL = 100.0f;
            DoubleEngine e;
            setup(e, sr, 2, p);
            const auto out = feed(e, in, 512);
            const auto lat = static_cast<size_t>(e.latencySamples());

            std::vector<float> delayed(x.size(), 0.0f);
            std::copy(x.begin(), x.end() - static_cast<std::ptrdiff_t>(lat), delayed.begin() + static_cast<std::ptrdiff_t>(lat));
            const auto envIn = envelope(delayed, sr);
            const auto envA = envelope(out[0], sr);
            const auto envB = envelope(out[1], sr);
            const int latMs = static_cast<int>(lat * 1000 / static_cast<size_t>(sr));
            auto lagOf = [&](const std::vector<double>& envOut, double onset) {
                const int m0 = static_cast<int>(std::lround(onset * 1000.0)) + latMs - 20;
                const int m1 = static_cast<int>(std::lround((onset + 0.17) * 1000.0)) + latMs + 20;
                int bestLag = 0;
                double best = -1.0;
                for (int lag = -60; lag <= 60; ++lag)
                {
                    double xy = 0.0, xx = 0.0, yy = 0.0;
                    for (int m = m0; m < m1; ++m)
                    {
                        const double a = envIn[static_cast<size_t>(m)], b = envOut[static_cast<size_t>(m + lag)];
                        xy += a * b;
                        xx += a * a;
                        yy += b * b;
                    }
                    const double r = xx * yy > 0.0 ? xy / std::sqrt(xx * yy) : 0.0;
                    if (r > best)
                    {
                        best = r;
                        bestLag = lag;
                    }
                }
                return bestLag;
            };
            for (size_t i = 7; i < on.size(); ++i) // from the third syllable of the second phrase: shifts have built up
            {
                const int la = lagOf(envA, on[i]), lb = lagOf(envB, on[i]);
                ++measured;
                if (!((la > 0 && lb < 0) || (la < 0 && lb > 0)))
                {
                    ++wrong;
                    UNSCOPED_INFO("seed " << seed << " gap " << gapSec << " syllable " << on[i] << " s: lags " << la << " / " << lb << " ms");
                }
            }
        }
    CHECK(measured == 40 * 3 * 3);
    CHECK(wrong == 0);
}

namespace
{
EngineParams tracksParams(const EngineParams& base = identityParams())
{
    auto p = base;
    p.tracks = true;
    p.gain1Db = p.gain2Db = 0.0f;
    return p;
}

Channels renderTracksTest(const Channels& in, const EngineParams& p)
{
    DoubleEngine e;
    setup(e, 48000.0, static_cast<int>(in.size()), p);
    return feed(e, in);
}
} // namespace

TEST_CASE("Tracks: delayed dry nulls per channel and balance preserves the near side")
{
    Channels in(2, std::vector<float>(32000));
    in[0][5024] = 0.75f;
    in[1][5024] = -0.5f;
    in[1][5025] = 0.25f;
    auto p = tracksParams();
    p.dual = p.mute1 = p.mute2 = true;
    p.pan1 = 100.0f;

    for (float pan : { 0.0f, -100.0f, 100.0f })
    {
        CAPTURE(pan);
        p.dryPan = pan;
        const auto out = renderTracksTest(in, p);
        Channels delayed(2, std::vector<float>(in[0].size()));
        if (pan <= 0.0f)
            std::copy_n(in[0].begin(), in[0].size() - 19200, delayed[0].begin() + 19200);
        if (pan >= 0.0f)
            std::copy_n(in[1].begin(), in[1].size() - 19200, delayed[1].begin() + 19200);
        CHECK((out == delayed));
    }
}

TEST_CASE("Tracks: Single adds centred mono voice 1 to stereo dry and omits voice 2")
{
    const Channels in { std::vector<float>(32000, 0.5f), std::vector<float>(32000, -0.25f) };
    auto p = tracksParams();
    p.pan1 = 0.0f;
    p.pan2 = 100.0f;
    p.panLink = false;
    p.outputGainDb = -6.0205999f;
    const auto out = renderTracksTest(in, p);
    CHECK(std::abs(out[0].back() - 0.29419417f) < 1e-6f);
    CHECK(std::abs(out[1].back() + 0.08080583f) < 1e-6f);

    const Channels mono { monoOf(in) };
    const auto folded = renderTracksTest(mono, p);
    DoubleEngine stereo;
    setup(stereo, 48000.0, 2, p);
    CHECK((feed(stereo, mono) == folded));
    CHECK(maxAbsDiffFrom(folded[0], monoOf(out), 21000, in[0].size()) < 1e-6f);
}

TEST_CASE("Tracks: Dual isolates both voices, with independent signed pans or mirrored link")
{
    auto in = stereoPhrases(48000.0);
    for (auto& ch : in)
        ch.resize(57600);
    auto p = tracksParams(dualParams({}));
    p.muteDry = true;
    p.pan1 = 100.0f;
    p.pan2 = -100.0f;
    p.panLink = false;
    const auto both = renderTracksTest(in, p);
    const std::vector<float> silence(in[0].size());
    CHECK(dbl::test::rmsDb(both[0]) > -40.0);
    CHECK(dbl::test::rmsDb(both[1]) > -40.0);
    CHECK(relDiffDb(both[0], both[1]) > -20.0);

    p.mute2 = true;
    const auto first = renderTracksTest(in, p);
    CHECK((first[0] == silence));
    CHECK((first[1] == both[1]));
    p.mute2 = false;
    p.mute1 = true;
    p.pan2 = 100.0f; // Same side when unlinked; left when mirrored.
    const auto second = renderTracksTest(in, p);
    CHECK((second[0] == silence));
    CHECK((second[1] == both[0]));
    p.panLink = true;
    const auto mirrored = renderTracksTest(in, p);
    CHECK((mirrored[0] == both[0]));
    CHECK((mirrored[1] == silence));

    p.muteDry = p.mute1 = false;
    p.dryGainDb = p.gain1Db = -60.0f;
    p.gain2Db = -90.0f;
    CHECK((renderTracksTest(in, p) == Channels(2, silence)));
    p.dryGainDb = 0.0f;
    p.outputGainDb = -60.0f;
    CHECK((renderTracksTest(in, p) == Channels(2, silence)));
}

TEST_CASE("Tracks: the 20 ms handoff preserves voice 1 and stays block invariant")
{
    constexpr int change = 32007, grid = 32032, duration = 960, end = 33600;
    const Channels in(2, std::vector<float>(end, 0.25f));
    for (bool dual : { false, true })
    {
        CAPTURE(dual);
        auto legacy = identityParams();
        legacy.dual = dual;
        auto tracks = tracksParams(legacy);
        tracks.pan1 = -100.0f;
        tracks.mute2 = true;
        const auto oldMix = renderTracksTest(in, legacy);
        const auto newMix = renderTracksTest(in, tracks);
        CHECK(std::abs(oldMix[0].back() - newMix[0].back()) > 0.05f);

        for (bool enable : { false, true })
        {
            CAPTURE(enable);
            const auto run = [&](int block) {
                DoubleEngine e;
                setup(e, 48000.0, 2, enable ? legacy : tracks);
                feed(e, in, 0, change, block);
                e.setParams(enable ? tracks : legacy);
                return feed(e, in, change, end, block);
            };
            const auto actual = run(512);
            CHECK((actual == run(1)));
            CHECK((actual == run(8192)));
            for (size_t ch = 0; ch < actual.size(); ++ch)
            {
                float error = 0.0f;
                for (int n = change; n < end; ++n)
                {
                    const float t = std::clamp(static_cast<float>(n - grid + 1) / duration, 0.0f, 1.0f);
                    const float blend = enable ? t : 1.0f - t;
                    const float expected = (1.0f - blend) * oldMix[ch][n] + blend * newMix[ch][n];
                    error = std::max(error, std::abs(actual[ch][n - change] - expected));
                }
                CHECK(error < 2e-5f);
            }
        }
    }
}

TEST_CASE("Tracks: telemetry measures delayed dry and both raw voices, even when silent in the mix")
{
    constexpr int width = DoubleEngine::kTelemetryColumn;
    const auto in = stereoPhrases(48000.0);
    auto p = tracksParams(dualParams({}));
    p.muteDry = true;
    p.pan1 = -100.0f;
    const auto isolated = renderTracksTest(in, p); // left is unity voice 1, right unity voice 2
    p.mute1 = p.mute2 = true;
    p.outputGainDb = -12.0f;
    DoubleEngine e;
    setup(e, 48000.0, 2, p);
    const auto dryMono = monoOf(in);
    const std::vector<float> delayed = [&] {
        std::vector<float> x(dryMono.size());
        std::copy_n(dryMono.begin(), dryMono.size() - 19200, x.begin() + 19200);
        return x;
    }();
    bool heardDry = false, heardBoth = false, distinctWetPeaks = false;
    for (size_t start = 0; start + width <= in[0].size(); start += width)
    {
        feed(e, in, start, start + width, 187);
        dbl::TelemetryColumn col {};
        REQUIRE(e.drainColumns(&col, 1) == 1);
        REQUIRE(col.index == static_cast<int64_t>(start / width));
        const auto peaks = [start](const auto& x) {
            return std::minmax_element(x.begin() + start, x.begin() + start + width);
        };
        const auto [dryMin, dryMax] = peaks(delayed);
        const auto [aMin, aMax] = peaks(isolated[0]);
        const auto [bMin, bMax] = peaks(isolated[1]);
        REQUIRE(col.dryMin == *dryMin);
        REQUIRE(col.dryMax == *dryMax);
        REQUIRE(col.voice1Min == *aMin);
        REQUIRE(col.voice1Max == *aMax);
        REQUIRE(col.voice2Min == *bMin);
        REQUIRE(col.voice2Max == *bMax);
        REQUIRE(col.outMin == 0.0f);
        REQUIRE(col.outMax == 0.0f);
        heardDry |= col.dryMin < -0.05f && col.dryMax > 0.05f;
        heardBoth |= col.voice1Max > 0.05f && col.voice2Max > 0.05f;
        distinctWetPeaks |= std::abs(col.voice1Max - col.voice2Max) > 0.01f;
    }
    CHECK(heardDry);
    CHECK(heardBoth);
    CHECK(distinctWetPeaks);
}
