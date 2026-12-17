#include <catch2/catch_test_macros.hpp>

#include "double/Planner.h"
#include "double/Random.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using dbl::EventType;
using dbl::Planner;
using dbl::PlannerParams;
using dbl::SegEvent;

namespace
{
constexpr double kSr = 48000.0;

SegEvent ev(EventType t, int64_t pos)
{
    return { t, pos, pos / 256 };
}

Planner makePlanner(const PlannerParams& p)
{
    Planner pl;
    pl.prepare(kSr);
    pl.setParams(p);
    pl.reset(0);
    return pl;
}

// Phrase starting at 0.5 s with 50 onsets every 150 ms, then silence.
struct Phrase
{
    std::vector<SegEvent> events;
    int64_t phraseStart = 24000;
    int64_t silenceStart = 0;
    int64_t end = 0;
};

Phrase makePhrase()
{
    Phrase ph;
    ph.events.push_back(ev(EventType::SilenceEnd, ph.phraseStart));
    int64_t pos = ph.phraseStart;
    for (int k = 1; k <= 50; ++k)
    {
        pos += 7200;
        ph.events.push_back(ev(EventType::Onset, pos));
    }
    ph.silenceStart = pos + 7200;
    ph.events.push_back(ev(EventType::SilenceStart, ph.silenceStart));
    ph.end = ph.silenceStart + 48000;
    return ph;
}

double expectedTarget(const PlannerParams& p, int64_t phraseFrame, int64_t frame)
{
    const double dmax = static_cast<double>(p.timingMs) * kSr / 1000.0;
    const double dmin = static_cast<double>(std::max(0.f, std::min(p.minOffsetMs, p.timingMs))) * kSr / 1000.0;
    const double phrase = dbl::randSigned(p.seed, phraseFrame, 1);
    const double sign = phrase >= 0.0 ? 1.0 : -1.0;
    const double v = p.variation;
    const double mix = std::clamp((1.0 - v) * std::abs(phrase)
                                      + v * (0.5 * static_cast<double>(dbl::randSigned(p.seed, frame, 2)) + 0.5),
                                  0.0, 1.0);
    return sign * (dmin + (dmax - dmin) * mix);
}

// Reference pitch wander: Catmull-Rom through randSigned(seed, k, 5) knots every kWanderKnotMs.
double refWander(uint64_t seed, double u)
{
    const double x = u / (Planner::kWanderKnotMs * kSr / 1000.0);
    const double k = std::floor(x);
    const double t = x - k;
    const auto ki = static_cast<int64_t>(k);
    double p[4];
    for (int i = 0; i < 4; ++i)
        p[i] = static_cast<double>(dbl::randSigned(seed, ki - 1 + i, 5));
    const double w = 0.5 * (2.0 * p[1] + (p[2] - p[0]) * t + (2.0 * p[0] - 5.0 * p[1] + 4.0 * p[2] - p[3]) * t * t
                            + (3.0 * (p[1] - p[2]) + p[3] - p[0]) * t * t * t);
    return std::clamp(w, -1.0, 1.0);
}

// Per-syllable component of centsAt (the clamp never engages: 0.4 + 0.6 <= 1).
double syllableCents(const Planner& pl, const PlannerParams& p, double u)
{
    return (static_cast<double>(pl.centsAt(u)) - 0.6 * static_cast<double>(p.pitchVarCents) * refWander(p.seed, u)) / 0.4;
}
} // namespace

TEST_CASE("Planner: timing 0 gives zero shift")
{
    PlannerParams p;
    p.timingMs = 0.f;
    Planner pl = makePlanner(p);
    const Phrase ph = makePhrase();
    for (const auto& e : ph.events)
        pl.onEvent(e);
    pl.onEvent(ev(EventType::SilenceEnd, ph.end - 24000));
    pl.onEvent(ev(EventType::Onset, ph.end - 12000));

    for (int64_t u = 0; u < ph.end; u += 10)
        REQUIRE(pl.shiftAt(static_cast<double>(u)) == 0.0);
}

TEST_CASE("Planner: shift bounded by Dmax")
{
    PlannerParams p;
    p.timingMs = 40.f;
    Planner pl = makePlanner(p);
    const Phrase ph = makePhrase();
    for (const auto& e : ph.events)
        pl.onEvent(e);

    double maxAbs = 0.0;
    for (int64_t u = 0; u < ph.end; ++u)
    {
        const double s = pl.shiftAt(static_cast<double>(u));
        REQUIRE(std::abs(s) <= 1920.0 + 1e-9);
        maxAbs = std::max(maxAbs, std::abs(s));
    }
    REQUIRE(maxAbs > 0.0);
}

TEST_CASE("Planner: slope limits")
{
    PlannerParams p;
    p.timingMs = 40.f;
    Planner pl = makePlanner(p);
    const Phrase ph = makePhrase();
    for (const auto& e : ph.events)
        pl.onEvent(e);

    for (int64_t u = 0; u + 1 < ph.end; ++u)
    {
        const double d = std::abs(pl.shiftAt(static_cast<double>(u + 1)) - pl.shiftAt(static_cast<double>(u)));
        const bool inPhrase = u >= ph.phraseStart && u + 1 <= ph.silenceStart;
        if (inPhrase)
            REQUIRE(d <= static_cast<double>(p.stretchLimit) + 1e-9);
        else
            REQUIRE(d <= Planner::kSilenceSlope + 1e-9);
    }
}

TEST_CASE("Planner: reachable target hit exactly")
{
    PlannerParams p;
    p.timingMs = 10.f;
    p.stretchLimit = 0.12f;
    Planner pl = makePlanner(p);

    const int64_t P = 48000, B = 67200, next = 86400;
    pl.onEvent(ev(EventType::SilenceEnd, P));
    pl.onEvent(ev(EventType::Onset, B));
    pl.onEvent(ev(EventType::Onset, next));

    const double T = expectedTarget(p, P / 256, B / 256);
    REQUIRE(pl.shiftAt(static_cast<double>(B)) == T);
    REQUIRE(pl.shiftAt(static_cast<double>(P)) == expectedTarget(p, P / 256, P / 256));
    for (int64_t u = B; u <= B + 1440; ++u)
        REQUIRE(pl.shiftAt(static_cast<double>(u)) == T);
}

TEST_CASE("Planner: long silence returns to zero")
{
    PlannerParams p;
    p.timingMs = 60.f;
    Planner pl = makePlanner(p);
    pl.onEvent(ev(EventType::SilenceEnd, 48000));
    pl.onEvent(ev(EventType::Onset, 67200));
    pl.onEvent(ev(EventType::Onset, 84000));
    pl.onEvent(ev(EventType::SilenceStart, 96000));
    pl.onEvent(ev(EventType::SilenceEnd, 144000));

    REQUIRE(pl.shiftAt(84000.0) != 0.0);
    REQUIRE(pl.shiftAt(120000.0) == 0.0);
}

TEST_CASE("Planner: pitch and gain return to zero in silence")
{
    PlannerParams p;
    p.pitchVarCents = 20.f;
    p.volumeVarDb = 3.f;
    Planner pl = makePlanner(p);
    pl.onEvent(ev(EventType::SilenceEnd, 48000));
    pl.onEvent(ev(EventType::Onset, 67200));
    const double held = syllableCents(pl, p, 67200.0 + 1440.0);
    REQUIRE(std::abs(held) > 1e-3);
    REQUIRE(pl.gainDbAt(67200.0 + 1440.0) != 0.f);

    // the per-syllable component returns to zero; the wander keeps going
    const int64_t S = 96000;
    pl.onEvent(ev(EventType::SilenceStart, S));
    CHECK(std::abs(syllableCents(pl, p, static_cast<double>(S)) - held) < 1e-4);
    CHECK(std::abs(syllableCents(pl, p, static_cast<double>(S + 1440))) < 1e-4);
    CHECK(pl.gainDbAt(static_cast<double>(S + 1440)) == 0.f);
    CHECK(std::abs(syllableCents(pl, p, static_cast<double>(S + 48000))) < 1e-4);

    // committed past the silence start: the ramp starts at committed
    Planner q = makePlanner(p);
    q.onEvent(ev(EventType::SilenceEnd, 48000));
    q.onEvent(ev(EventType::Onset, 67200));
    q.setCommitted(S + 960);
    const float frozen = q.centsAt(static_cast<double>(S + 959));
    q.onEvent(ev(EventType::SilenceStart, S));
    CHECK(q.centsAt(static_cast<double>(S + 959)) == frozen);
    CHECK(std::abs(syllableCents(q, p, static_cast<double>(S + 960 + 1440))) < 1e-4);
    CHECK(q.gainDbAt(static_cast<double>(S + 960 + 1440)) == 0.f);
}

TEST_CASE("Planner: committed region is frozen")
{
    PlannerParams p;
    p.timingMs = 40.f;
    Planner pl = makePlanner(p);
    pl.onEvent(ev(EventType::SilenceEnd, 48000));
    pl.onEvent(ev(EventType::Onset, 67200));
    REQUIRE(pl.commitClampCount() == 0);

    auto record = [&](int64_t upTo) {
        std::vector<double> v;
        for (int64_t u = 0; u < upTo; ++u)
            v.push_back(pl.shiftAt(static_cast<double>(u)));
        return v;
    };
    auto requireUnchanged = [&](const std::vector<double>& ref) {
        for (size_t u = 0; u < ref.size(); ++u)
            REQUIRE(std::abs(pl.shiftAt(static_cast<double>(u)) - ref[u]) <= 1e-9);
    };

    // ramp for the onset at 1.6 s would start at 1.43 s, committed is 1.5 s
    pl.setCommitted(72000);
    auto frozen = record(72000);
    pl.onEvent(ev(EventType::Onset, 76800));
    requireUnchanged(frozen);
    REQUIRE(pl.commitClampCount() == 1);

    // degenerate: committed already past the boundary
    pl.setCommitted(81600);
    frozen = record(81600);
    pl.onEvent(ev(EventType::Onset, 79200));
    requireUnchanged(frozen);
    REQUIRE(pl.commitClampCount() == 2);
    REQUIRE(std::isfinite(pl.shiftAt(90000.0)));

    // silence start before committed
    pl.setCommitted(86400);
    frozen = record(86400);
    pl.onEvent(ev(EventType::SilenceStart, 84000));
    requireUnchanged(frozen);
    REQUIRE(pl.commitClampCount() == 3);
    REQUIRE(pl.shiftAt(86400.0 + 2.0 * 1920.0 / Planner::kSilenceSlope) == 0.0);

    // no clamp when the ramp starts after committed
    pl.onEvent(ev(EventType::SilenceEnd, 144000));
    REQUIRE(pl.commitClampCount() == 3);
}

TEST_CASE("Planner: deterministic by seed")
{
    const Phrase ph = makePhrase();
    PlannerParams p;
    p.timingMs = 30.f;
    Planner a = makePlanner(p), b = makePlanner(p);
    p.seed = 2;
    Planner c = makePlanner(p);
    for (const auto& e : ph.events)
    {
        a.onEvent(e);
        b.onEvent(e);
        c.onEvent(e);
    }
    for (int64_t u = 0; u < ph.end; u += 7)
    {
        const double x = static_cast<double>(u);
        REQUIRE(a.shiftAt(x) == b.shiftAt(x));
        REQUIRE(a.centsAt(x) == b.centsAt(x));
        REQUIRE(a.gainDbAt(x) == b.gainDbAt(x));
    }
    bool differs = false;
    for (const auto& e : ph.events)
        if (e.type == EventType::Onset && a.shiftAt(static_cast<double>(e.pos)) != c.shiftAt(static_cast<double>(e.pos)))
            differs = true;
    REQUIRE(differs);
}

TEST_CASE("Planner: pitch and gain bounded and transition in 30 ms")
{
    PlannerParams p;
    p.pitchVarCents = 6.f;
    p.volumeVarDb = 1.f;
    Planner pl = makePlanner(p);
    const Phrase ph = makePhrase();
    for (const auto& e : ph.events)
        pl.onEvent(e);

    for (int64_t u = 0; u < ph.end; ++u)
    {
        REQUIRE(std::abs(pl.centsAt(static_cast<double>(u))) <= p.pitchVarCents);
        REQUIRE(std::abs(pl.gainDbAt(static_cast<double>(u))) <= p.volumeVarDb);
    }
    bool nonZero = false;
    for (const auto& e : ph.events)
    {
        if (e.type == EventType::SilenceStart)
            continue;
        const double at = static_cast<double>(e.pos + 1440);
        const double syl = syllableCents(pl, p, at);
        REQUIRE(std::abs(syl - static_cast<double>(p.pitchVarCents * dbl::randSigned(p.seed, e.frameIndex, 3))) < 1e-4);
        REQUIRE(pl.gainDbAt(at) == p.volumeVarDb * dbl::randSigned(p.seed, e.frameIndex, 4));
        nonZero = nonZero || std::abs(syl) > 1e-3;
    }
    REQUIRE(nonZero);
}

TEST_CASE("Planner: shift keeps phrase sign and minimum magnitude")
{
    const int64_t silenceEnd = 48000, firstOnset = 55200, lastOnset = 144000, silenceStart = 148800;
    bool sawNegative = false, sawPositive = false;
    for (uint64_t seed = 1; seed <= 8; ++seed)
    {
        PlannerParams p;
        p.seed = seed;
        p.timingMs = 30.f;
        p.minOffsetMs = 12.f;
        p.stretchLimit = 0.30f;
        Planner pl = makePlanner(p);
        pl.onEvent(ev(EventType::SilenceEnd, silenceEnd));
        for (int64_t pos = firstOnset; pos <= lastOnset; pos += 7200)
            pl.onEvent(ev(EventType::Onset, pos));
        pl.onEvent(ev(EventType::SilenceStart, silenceStart));

        INFO("seed " << seed);
        const double sign = pl.shiftAt(static_cast<double>(firstOnset)) >= 0.0 ? 1.0 : -1.0;
        (sign < 0.0 ? sawNegative : sawPositive) = true;
        for (int64_t u = firstOnset; u < silenceStart; u += 10)
        {
            const double s = pl.shiftAt(static_cast<double>(u));
            REQUIRE(s * sign > 0.0);
            REQUIRE(std::abs(s) >= 12.0 * kSr / 1000.0 - 1e-6);
        }
    }
    CHECK(sawNegative);
    CHECK(sawPositive);
}

TEST_CASE("Planner: minOffset above timing is clamped to timing")
{
    PlannerParams p;
    p.timingMs = 20.f;
    p.minOffsetMs = 40.f;
    Planner pl = makePlanner(p);
    const Phrase ph = makePhrase();
    for (const auto& e : ph.events)
        pl.onEvent(e);
    for (const auto& e : ph.events)
        if (e.type != EventType::SilenceStart)
            REQUIRE(std::abs(pl.shiftAt(static_cast<double>(e.pos))) == 960.0);

    // negative minOffset acts as 0
    PlannerParams n, zero;
    n.minOffsetMs = -5.f;
    zero.minOffsetMs = 0.f;
    Planner a = makePlanner(n), b = makePlanner(zero);
    for (const auto& e : ph.events)
    {
        a.onEvent(e);
        b.onEvent(e);
    }
    for (int64_t u = 0; u < ph.end; u += 13)
        REQUIRE(a.shiftAt(static_cast<double>(u)) == b.shiftAt(static_cast<double>(u)));
}

TEST_CASE("Planner: pitch wander is deterministic and bounded")
{
    const Phrase ph = makePhrase();
    PlannerParams p;
    p.pitchVarCents = 12.f;
    Planner a = makePlanner(p), b = makePlanner(p);
    for (const auto& e : ph.events)
    {
        a.onEvent(e);
        b.onEvent(e);
    }
    for (int64_t u = 0; u < 5 * 48000; u += 3)
    {
        const double x = static_cast<double>(u);
        REQUIRE(a.centsAt(x) == b.centsAt(x));
        REQUIRE(std::abs(a.centsAt(x)) <= p.pitchVarCents);
    }

    // wander alone, no events at all
    Planner idle = makePlanner(p);
    bool nonZero = false;
    for (int64_t u = 0; u < 5 * 48000; u += 3)
    {
        const float c = idle.centsAt(static_cast<double>(u));
        REQUIRE(std::abs(c) <= p.pitchVarCents);
        nonZero = nonZero || c != 0.f;
    }
    CHECK(nonZero);

    p.pitchVarCents = 0.f;
    Planner flat = makePlanner(p);
    for (const auto& e : ph.events)
        flat.onEvent(e);
    for (int64_t u = 0; u < 5 * 48000; u += 3)
        REQUIRE(flat.centsAt(static_cast<double>(u)) == 0.f);
}

TEST_CASE("Planner: wander is continuous")
{
    for (uint64_t seed : { 1u, 7u })
    {
        PlannerParams p;
        p.seed = seed;
        p.pitchVarCents = 12.f;
        Planner pl = makePlanner(p);
        const Phrase ph = makePhrase();
        for (const auto& e : ph.events)
            pl.onEvent(e);

        double worst = 0.0;
        for (int64_t u = 0; u + 1 < ph.end; ++u)
            worst = std::max(worst, static_cast<double>(std::abs(pl.centsAt(static_cast<double>(u + 1))
                                                                 - pl.centsAt(static_cast<double>(u)))));
        INFO("seed " << seed << ", max cents step " << worst);
        CHECK(worst <= static_cast<double>(p.pitchVarCents) * 1e-3);
    }
}

TEST_CASE("Planner: phrase sign is kept across a short silence")
{
    constexpr double dmin = 12.0 * kSr / 1000.0;
    for (float stretch : { 0.12f, 0.30f })
        for (int64_t gap : { int64_t{ 2880 }, int64_t{ 3840 } }) // 60 and 80 ms
        {
            int opposite = 0;
            for (uint64_t seed = 1; seed <= 40; ++seed)
            {
                const int64_t end1 = 48000, s1 = end1 + 6 * 7200 + 4800, end2 = s1 + gap, s2 = end2 + 6 * 7200 + 4800;
                const bool drawnOpposite = (dbl::randSigned(seed, end1 / 256, 1) >= 0.f)
                                           != (dbl::randSigned(seed, end2 / 256, 1) >= 0.f);
                if (!drawnOpposite)
                    continue;
                ++opposite;

                PlannerParams p;
                p.seed = seed;
                p.timingMs = 30.f;
                p.minOffsetMs = 12.f;
                p.stretchLimit = stretch;
                Planner pl = makePlanner(p);
                for (int64_t start : { end1, end2 })
                {
                    pl.onEvent(ev(EventType::SilenceEnd, start));
                    for (int k = 1; k <= 6; ++k)
                        pl.onEvent(ev(EventType::Onset, start + k * 7200));
                    pl.onEvent(ev(EventType::SilenceStart, start + 6 * 7200 + 4800));
                }

                INFO("stretch " << stretch << ", gap " << gap << ", seed " << seed);
                const int64_t firstOnset = end2; // the phrase-start boundary is its first syllable onset
                const double sign = pl.shiftAt(static_cast<double>(firstOnset)) >= 0.0 ? 1.0 : -1.0;
                for (int64_t u = firstOnset; u < s2; u += 10)
                {
                    const double s = pl.shiftAt(static_cast<double>(u));
                    REQUIRE(s * sign > 0.0);
                    REQUIRE(std::abs(s) >= dmin - 1e-6);
                }
            }
            CHECK(opposite > 0);
        }
}

TEST_CASE("Planner: shift recovers after a committed-clamped phrase entry")
{
    // Guarantee: the shift never takes the opposite sign, and once it reaches Dmin with the phrase sign it stays.
    constexpr double dmin = 12.0 * kSr / 1000.0;
    for (uint64_t seed = 1; seed <= 8; ++seed)
    {
        PlannerParams p;
        p.seed = seed;
        p.timingMs = 30.f;
        p.minOffsetMs = 12.f;
        Planner pl = makePlanner(p);
        const int64_t P = 96000, S = P + 8 * 7200;
        pl.setCommitted(P - 10); // reach at the phrase start is only 5 samples
        pl.onEvent(ev(EventType::SilenceEnd, P));
        REQUIRE(pl.commitClampCount() == 1);
        REQUIRE(std::abs(pl.shiftAt(static_cast<double>(P))) < dmin);
        for (int k = 1; k <= 7; ++k)
            pl.onEvent(ev(EventType::Onset, P + k * 7200));
        pl.onEvent(ev(EventType::SilenceStart, S));

        INFO("seed " << seed);
        const double sign = dbl::randSigned(seed, P / 256, 1) >= 0.f ? 1.0 : -1.0;
        bool reached = false;
        int64_t reachedAt = 0;
        for (int64_t u = P; u < S; u += 10)
        {
            const double s = pl.shiftAt(static_cast<double>(u));
            REQUIRE(s * sign >= 0.0);
            if (!reached && std::abs(s) >= dmin)
            {
                reached = true;
                reachedAt = u;
            }
            if (reached)
                REQUIRE(std::abs(s) >= dmin - 1e-6);
        }
        REQUIRE(reached);
        CHECK(reachedAt <= P + 7200); // stretch 12 % over a 120 ms ramp covers Dmin by the first onset
    }
}

TEST_CASE("Planner: successive short phrases preserve earlier pitch wander")
{
    PlannerParams p;
    Planner pl = makePlanner(p);
    pl.onEvent(ev(EventType::SilenceEnd, 2400));
    const float first = pl.centsAt(4000);
    pl.onEvent(ev(EventType::SilenceStart, 6000));
    p.seed = 2;
    pl.setParams(p);
    pl.onEvent(ev(EventType::SilenceEnd, 9600));
    const float second = pl.centsAt(11500);
    pl.onEvent(ev(EventType::SilenceStart, 14000));
    p.seed = 3;
    pl.setParams(p);
    pl.onEvent(ev(EventType::SilenceEnd, 17600));
    CHECK(pl.centsAt(4000) == first);
    CHECK(pl.centsAt(11500) == second);
    pl.discardBefore(10000);
    CHECK(pl.centsAt(11500) == second);
}

TEST_CASE("Planner: seed change takes effect for the wander from the next phrase")
{
    PlannerParams p;
    p.pitchVarCents = 12.f;
    Planner pl = makePlanner(p);
    pl.onEvent(ev(EventType::SilenceEnd, 48000));
    for (int k = 1; k <= 6; ++k)
        pl.onEvent(ev(EventType::Onset, 48000 + k * 7200));
    const int64_t S = 96000, E = 144000, committed = S + 4800;
    pl.onEvent(ev(EventType::SilenceStart, S));

    std::vector<float> before;
    for (int64_t u = 0; u < 4 * 48000; u += 7)
        before.push_back(pl.centsAt(static_cast<double>(u)));

    // mid-phrase seed change: nothing moves until the next SilenceEnd
    PlannerParams q = p;
    q.seed = 2;
    pl.setParams(q);
    for (size_t i = 0; i < before.size(); ++i)
        REQUIRE(pl.centsAt(static_cast<double>(i * 7)) == before[i]);

    // from the next phrase on the wander follows the new seed; the committed region stays frozen
    pl.setCommitted(committed);
    pl.onEvent(ev(EventType::SilenceEnd, E));
    for (int64_t u = 0; u < committed; u += 7)
        REQUIRE(pl.centsAt(static_cast<double>(u)) == before[static_cast<size_t>(u / 7)]);
    const double syl = static_cast<double>(q.pitchVarCents * dbl::randSigned(q.seed, E / 256, 3));
    for (int64_t u = E + 1440; u < 4 * 48000; u += 7)
    {
        const double expected = static_cast<double>(q.pitchVarCents)
                                * std::clamp(0.4 * syl / static_cast<double>(q.pitchVarCents) + 0.6 * refWander(q.seed, static_cast<double>(u)), -1.0, 1.0);
        REQUIRE(std::abs(static_cast<double>(pl.centsAt(static_cast<double>(u))) - expected) < 1e-4);
    }

    // reset latches the current seed
    pl.reset(0);
    for (int64_t u = 0; u < 48000; u += 7)
        REQUIRE(std::abs(static_cast<double>(pl.centsAt(static_cast<double>(u))) - 0.6 * 12.0 * refWander(q.seed, static_cast<double>(u))) < 1e-4);
}

namespace
{
constexpr uint64_t kSecondaryXor = 0x9e3779b9ull;

double naturalSign(uint64_t seed, int64_t pos)
{
    return dbl::randSigned(seed, pos / 256, 1) >= 0.0 ? 1.0 : -1.0;
}

// primary first, then the secondary with the opposite of the primary's phrase sign, as the engine does
struct Pair
{
    Planner a, b;
    Pair(const PlannerParams& p)
    {
        PlannerParams q = p;
        q.seed = p.seed ^ kSecondaryXor;
        a = makePlanner(p);
        b = makePlanner(q);
    }
    // the engine's Dual path: a secondary that must keep its sign pulls the primary to the other side
    void feed(const SegEvent& e)
    {
        const bool pull = e.type == EventType::SilenceEnd;
        a.onEvent(e, pull ? -b.lockedSignAt(static_cast<double>(e.pos)) : 0.0);
        b.onEvent(e, -a.phraseSign());
    }
    // the first version: only the secondary follows the primary
    void feedWithoutPull(const SegEvent& e)
    {
        a.onEvent(e);
        b.onEvent(e, -a.phraseSign());
    }
};
} // namespace

TEST_CASE("Planner: requested sign replaces the phrase sign at SilenceEnd only")
{
    PlannerParams p;
    p.timingMs = 30.f;
    const double dmin = 12.0 * kSr / 1000.0, dmax = 30.0 * kSr / 1000.0;
    for (uint64_t seed : { 1u, 2u, 3u, 4u })
        for (double requested : { 1.0, -1.0 })
        {
            p.seed = seed;
            Planner pl = makePlanner(p);
            CHECK(pl.phraseSign() == 1.0);
            pl.onEvent(ev(EventType::SilenceEnd, 48000), requested);
            pl.onEvent(ev(EventType::Onset, 67200), -requested); // ignored away from SilenceEnd
            pl.onEvent(ev(EventType::Onset, 86400));
            INFO("seed " << seed << " requested " << requested);
            CHECK(pl.phraseSign() == requested);
            const double s = pl.shiftAt(86400.0);
            CHECK(s * requested > 0.0);
            CHECK(std::abs(s) >= dmin - 1e-9);
            CHECK(std::abs(s) <= dmax + 1e-9);
            // the target is the phrase's own magnitude with the requested sign
            CHECK(std::abs(s) == std::abs(expectedTarget(p, 48000 / 256, 86400 / 256)));
        }

    // no request: the random sign
    Planner pl = makePlanner(p);
    pl.onEvent(ev(EventType::SilenceEnd, 48000));
    CHECK(pl.phraseSign() == naturalSign(p.seed, 48000));
}

TEST_CASE("Planner: paired voices keep opposite signs with their own magnitudes")
{
    PlannerParams p;
    p.timingMs = 30.f;
    const double dmin = 12.0 * kSr / 1000.0, dmax = 30.0 * kSr / 1000.0;
    for (uint64_t seed : { 1u, 5u, 9u })
    {
        p.seed = seed;
        Pair pair(p);
        const Phrase ph = makePhrase();
        for (const auto& e : ph.events)
            pair.feed(e);
        REQUIRE(pair.b.phraseSign() == -pair.a.phraseSign());

        bool differ = false;
        for (int64_t u = ph.phraseStart + 3 * 7200; u <= ph.silenceStart; u += 100)
        {
            const double sa = pair.a.shiftAt(static_cast<double>(u)), sb = pair.b.shiftAt(static_cast<double>(u));
            INFO("seed " << seed << " u " << u);
            REQUIRE(sa * sb < 0.0);
            REQUIRE(std::abs(sa) >= dmin - 1e-9);
            REQUIRE(std::abs(sa) <= dmax + 1e-9);
            REQUIRE(std::abs(sb) >= dmin - 1e-9);
            REQUIRE(std::abs(sb) <= dmax + 1e-9);
            differ = differ || std::abs(std::abs(sa) - std::abs(sb)) > 1.0;
        }
        CHECK(differ);

        // the secondary's pitch and gain come from its own seed
        bool pitchDiffers = false;
        for (int64_t u = ph.phraseStart; u < ph.silenceStart; u += 500)
            pitchDiffers = pitchDiffers || std::abs(pair.a.centsAt(static_cast<double>(u)) - pair.b.centsAt(static_cast<double>(u))) > 0.1f;
        CHECK(pitchDiffers);
    }
}

TEST_CASE("Planner: paired voices keep both prior opposite signs across a short gap")
{
    PlannerParams p;
    p.timingMs = 30.f;
    const Phrase ph = makePhrase();
    const int64_t gap = 1000; // the shift cannot cross zero and reach Dmin on the other side in this time
    bool tested = false;
    for (uint64_t seed = 1; seed < 400 && !tested; ++seed)
    {
        p.seed = seed;
        const int64_t q = ph.silenceStart + gap;
        if (naturalSign(seed, q) == naturalSign(seed, ph.phraseStart))
            continue; // the primary would not even try to change sign
        tested = true;

        Pair pair(p);
        for (const auto& e : ph.events)
            pair.feed(e);
        const double signA = pair.a.phraseSign(), signB = pair.b.phraseSign();
        REQUIRE(signA == -signB);
        pair.feed(ev(EventType::SilenceEnd, q));
        pair.feed(ev(EventType::Onset, q + 7200));
        pair.feed(ev(EventType::Onset, q + 14400));

        INFO("seed " << seed);
        CHECK(pair.a.phraseSign() == signA);
        CHECK(pair.b.phraseSign() == signB);
        for (int64_t u = ph.silenceStart; u <= q + 14400; u += 20)
        {
            REQUIRE(pair.a.shiftAt(static_cast<double>(u)) * signA >= 0.0);
            REQUIRE(pair.b.shiftAt(static_cast<double>(u)) * signB >= 0.0);
        }
    }
    REQUIRE(tested);
}

TEST_CASE("Planner: paired voices swap signs after a long silence")
{
    PlannerParams p;
    p.timingMs = 30.f;
    const Phrase ph = makePhrase();
    p.seed = 1;
    // find a seed whose phrases have different natural signs, so the primary changes sign
    for (uint64_t seed = 1; seed < 400; ++seed)
        if (naturalSign(seed, ph.phraseStart) != naturalSign(seed, ph.end + 24000))
        {
            p.seed = seed;
            break;
        }
    Pair pair(p);
    for (const auto& e : ph.events)
        pair.feed(e);
    const double before = pair.a.phraseSign();
    pair.feed(ev(EventType::SilenceEnd, ph.end + 24000));
    pair.feed(ev(EventType::Onset, ph.end + 24000 + 7200));
    pair.feed(ev(EventType::Onset, ph.end + 24000 + 14400));
    CHECK(pair.a.phraseSign() == -before);
    CHECK(pair.b.phraseSign() == before);
    const double u = static_cast<double>(ph.end + 24000 + 14400);
    CHECK(pair.a.shiftAt(u) * pair.b.shiftAt(u) < 0.0);
}

TEST_CASE("Planner: Dual zero timing gives zero shift for both voices")
{
    PlannerParams p;
    p.timingMs = 0.f;
    Pair pair(p);
    const Phrase ph = makePhrase();
    for (const auto& e : ph.events)
        pair.feed(e);
    for (int64_t u = 0; u < ph.end; u += 10)
    {
        REQUIRE(pair.a.shiftAt(static_cast<double>(u)) == 0.0);
        REQUIRE(pair.b.shiftAt(static_cast<double>(u)) == 0.0);
    }
}
TEST_CASE("Planner: lockedSignAt reports the sign a short gap forces")
{
    PlannerParams p;
    p.timingMs = 30.f;
    Planner pl = makePlanner(p);
    CHECK(pl.lockedSignAt(24000.0) == 0.0); // zero shift: any sign is reachable
    const Phrase ph = makePhrase();
    for (const auto& e : ph.events)
        pl.onEvent(e);
    const double held = pl.shiftAt(static_cast<double>(ph.silenceStart)); // at least Dmin in magnitude
    REQUIRE(held != 0.0);
    CHECK(pl.lockedSignAt(static_cast<double>(ph.silenceStart + 1000)) == (held > 0.0 ? 1.0 : -1.0));
    CHECK(pl.lockedSignAt(static_cast<double>(ph.silenceStart + 48000)) == 0.0);
}

TEST_CASE("Planner: an asymmetric short gap cannot leave both voices on one side")
{
    PlannerParams p;
    p.timingMs = 30.f;
    const Phrase ph = makePhrase();
    int legacyBroken = 0, tried = 0;
    for (uint64_t seed = 1; seed <= 300; ++seed)
        for (int64_t gap : { 1200, 1800, 2400, 2900 })
        {
            p.seed = seed;
            Pair first(p);
            for (const auto& e : ph.events)
                first.feed(e);
            if (first.a.phraseSign() != -first.b.phraseSign())
                continue;
            const int64_t q = ph.silenceStart + gap;
            const auto run = [&](bool pull) {
                Pair pair = first;
                for (const SegEvent& e : { ev(EventType::SilenceEnd, q), ev(EventType::Onset, q + 7200),
                                           ev(EventType::Onset, q + 14400) })
                    pull ? pair.feed(e) : pair.feedWithoutPull(e);
                return pair;
            };
            const double lockA = first.a.lockedSignAt(static_cast<double>(q));
            const double lockB = first.b.lockedSignAt(static_cast<double>(q));
            if (lockA != 0.0 && lockB != 0.0)
                continue; // both keep their signs: nothing to fix
            ++tried;

            const Pair legacy = run(false);
            legacyBroken += legacy.a.phraseSign() == legacy.b.phraseSign() ? 1 : 0;

            const Pair fixed = run(true);
            INFO("seed " << seed << " gap " << gap << " locks " << lockA << "/" << lockB);
            REQUIRE(fixed.a.phraseSign() == -fixed.b.phraseSign());
            const double u = static_cast<double>(q + 14400);
            REQUIRE(fixed.a.shiftAt(u) * fixed.b.shiftAt(u) < 0.0);
            // a locked voice keeps its prior sign
            if (lockA != 0.0)
                REQUIRE(fixed.a.phraseSign() == lockA);
            if (lockB != 0.0)
                REQUIRE(fixed.b.phraseSign() == lockB);
        }
    REQUIRE(tried > 0);
    CHECK(legacyBroken > 0); // the scan does contain the asymmetric case that the first version got wrong
}