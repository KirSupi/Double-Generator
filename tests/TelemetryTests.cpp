#include <catch2/catch_test_macros.hpp>

#include "double/DoubleEngine.h"
#include "double/Random.h"
#include "double/SpscRing.h"
#include "double/Telemetry.h"
#include "double/dev/TestSignals.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <thread>
#include <vector>

using dbl::DoubleEngine;
using dbl::EngineParams;
using dbl::TelemetryColumn;
using dbl::TelemetrySegment;

namespace
{
using Channels = std::vector<std::vector<float>>;

constexpr double kSr = 48000.0;
constexpr int kCol = DoubleEngine::kTelemetryColumn;

std::vector<double> onsets()
{
    std::vector<double> t;
    double start = 0.1;
    for (int count : { 6, 8, 5 })
    {
        for (int j = 0; j < count; ++j)
            t.push_back(start + 0.2 * j);
        start += 0.2 * (count - 1) + 0.17 + 0.5;
    }
    return t;
}

Channels stereoPhrases()
{
    auto l = dbl::dev::syllables(kSr, onsets(), 0.17, 200.0f, 0.5f, 3);
    auto r = dbl::dev::syllables(kSr, onsets(), 0.17, 200.0f, 0.5f, 4);
    l.resize(dbl::dev::numSamples(kSr, 6.0), 0.0f);
    r.resize(l.size(), 0.0f);
    for (float& v : r)
        v *= 0.7f;
    return { l, r };
}

void setup(DoubleEngine& e, int chans, const EngineParams& p)
{
    e.prepare(kSr, chans, 512);
    e.setParams(p);
    e.reset(0);
}

struct Run
{
    Channels out;
    std::vector<TelemetryColumn> columns;
    std::vector<TelemetrySegment> segments;
};

// Feeds `in` in blocks of block(i) samples; drains telemetry after every block when `drain` is set.
template <class BlockFn>
Run feed(DoubleEngine& e, const Channels& in, BlockFn block, bool drain = true)
{
    Run r;
    r.out = in;
    std::vector<float*> ptrs(in.size());
    TelemetryColumn cols[64];
    TelemetrySegment segs[64];
    size_t pos = 0;
    for (int64_t i = 0; pos < in[0].size(); ++i)
    {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(block(i)), in[0].size() - pos));
        for (size_t c = 0; c < in.size(); ++c)
            ptrs[c] = r.out[c].data() + pos;
        e.process(ptrs.data(), static_cast<int>(in.size()), n);
        pos += static_cast<size_t>(n);
        if (!drain)
            continue;
        for (int k = e.drainColumns(cols, 64); k > 0; k = e.drainColumns(cols, 64))
            r.columns.insert(r.columns.end(), cols, cols + k);
        for (int k = e.drainSegments(segs, 64); k > 0; k = e.drainSegments(segs, 64))
            r.segments.insert(r.segments.end(), segs, segs + k);
    }
    return r;
}

Run feed(DoubleEngine& e, const Channels& in, int block = 512, bool drain = true)
{
    return feed(e, in, [block](int64_t) { return block; }, drain);
}

uint32_t bits(float v)
{
    return std::bit_cast<uint32_t>(v);
}

bool sameColumn(const TelemetryColumn& a, const TelemetryColumn& b)
{
    return a.index == b.index && bits(a.inMin) == bits(b.inMin) && bits(a.inMax) == bits(b.inMax)
        && bits(a.outMin) == bits(b.outMin) && bits(a.outMax) == bits(b.outMax) && bits(a.shiftMs) == bits(b.shiftMs)
         && bits(a.rate) == bits(b.rate) && bits(a.cents) == bits(b.cents) && bits(a.gainDb) == bits(b.gainDb)
         && bits(a.shift2Ms) == bits(b.shift2Ms);
}

std::vector<float> mono(const Channels& x)
{
    std::vector<float> m(x[0].size());
    for (size_t n = 0; n < m.size(); ++n)
    {
        float s = 0.0f;
        for (const auto& ch : x)
            s += ch[n];
        m[n] = s / static_cast<float>(x.size());
    }
    return m;
}
} // namespace

TEST_CASE("SpscRing: push/pop order, full returns false, dropped counts")
{
    dbl::SpscRing<int, 4> q;
    int v = 0;
    CHECK_FALSE(q.pop(v));
    for (int i = 0; i < 4; ++i)
        CHECK(q.push(i));
    CHECK_FALSE(q.push(99));
    CHECK_FALSE(q.push(100));
    CHECK(q.dropped() == 2);
    for (int i = 0; i < 4; ++i)
    {
        REQUIRE(q.pop(v));
        CHECK(v == i);
    }
    CHECK_FALSE(q.pop(v));
    CHECK(q.push(7));
    CHECK(q.push(8));
    q.clear();
    CHECK_FALSE(q.pop(v));
    CHECK(q.push(9));
    REQUIRE(q.pop(v));
    CHECK(v == 9);
    CHECK(q.dropped() == 2);
}

TEST_CASE("SpscRing: concurrent producer/consumer delivers all items in order")
{
    constexpr int kItems = 100000;
    static dbl::SpscRing<int, 1024> q;
    std::thread producer([] {
        for (int i = 0; i < kItems; ++i)
            while (!q.push(i))
                std::this_thread::yield();
    });
    int expected = 0;
    bool inOrder = true;
    while (expected < kItems)
    {
        int v = 0;
        if (q.pop(v))
        {
            inOrder = inOrder && v == expected;
            ++expected;
        }
    }
    producer.join();
    CHECK(inOrder);
    CHECK(expected == kItems);
}

TEST_CASE("Telemetry: draining does not change audio")
{
    const auto in = stereoPhrases();
    DoubleEngine a, b;
    setup(a, 2, {});
    setup(b, 2, {});
    const auto drained = feed(a, in, 512, true);
    const auto plain = feed(b, in, 512, false);
    CHECK(!drained.columns.empty());
    CHECK((drained.out == plain.out));
}

TEST_CASE("Telemetry: columns are block-size independent")
{
    const auto in = stereoPhrases();
    DoubleEngine a, b, c;
    setup(a, 2, {});
    setup(b, 2, {});
    setup(c, 2, {});
    const auto r1 = feed(a, in, 1);
    const auto r512 = feed(b, in, 512);
    const auto rRandom = feed(c, in, [](int64_t i) {
        return 1 + static_cast<int>(0.5f * (dbl::randSigned(41, i, 0) + 1.0f) * 4095.0f);
    });

    REQUIRE(r512.columns.size() == in[0].size() / kCol);
    REQUIRE(r1.columns.size() == r512.columns.size());
    REQUIRE(rRandom.columns.size() == r512.columns.size());
    size_t mismatches = 0;
    bool anyShift = false;
    for (size_t i = 0; i < r512.columns.size(); ++i)
    {
        CHECK(r512.columns[i].index == static_cast<int64_t>(i));
        mismatches += sameColumn(r1.columns[i], r512.columns[i]) ? 0u : 1u;
        mismatches += sameColumn(rRandom.columns[i], r512.columns[i]) ? 0u : 1u;
        anyShift = anyShift || r512.columns[i].shiftMs != 0.0f;
    }
    CHECK(mismatches == 0);
    CHECK(anyShift);
}

TEST_CASE("Telemetry: column min/max match signals")
{
    const auto in = stereoPhrases();
    DoubleEngine e;
    setup(e, 2, {});
    const auto r = feed(e, in, 300);
    const auto mIn = mono(in);
    const auto mOut = mono(r.out);

    REQUIRE(r.columns.size() == in[0].size() / kCol);
    size_t mismatches = 0;
    for (const auto& col : r.columns)
    {
        const auto b = static_cast<std::ptrdiff_t>(col.index * kCol);
        const auto [inLo, inHi] = std::minmax_element(mIn.begin() + b, mIn.begin() + b + kCol);
        const auto [outLo, outHi] = std::minmax_element(mOut.begin() + b, mOut.begin() + b + kCol);
        const bool ok = col.inMin == *inLo && col.inMax == *inHi && col.outMin == *outLo && col.outMax == *outHi;
        if (!ok && mismatches++ == 0)
            UNSCOPED_INFO("first mismatch in column " << col.index);
    }
    CHECK(mismatches == 0);
}

TEST_CASE("Telemetry: Dual reports an independent second shift at the same output column")
{
    EngineParams params;
    params.dual = true;
    params.plan.timingMs = 60.f; // Both planners are capped at 30 ms in Dual.
    const auto in = stereoPhrases();
    DoubleEngine a, b;
    setup(a, 2, params);
    setup(b, 2, params);
    const auto sampleBySample = feed(a, in, 1);
    const auto blocked = feed(b, in, 8192);
    REQUIRE(sampleBySample.columns.size() == blocked.columns.size());
    bool asymmetric = false;
    size_t mismatches = 0, invalid = 0;
    for (size_t i = 0; i < blocked.columns.size(); ++i)
    {
        const auto& col = blocked.columns[i];
        mismatches += !sameColumn(col, sampleBySample.columns[i]);
        invalid += !std::isfinite(col.shift2Ms) || std::abs(col.shift2Ms) > 30.f;
        asymmetric |= col.shiftMs * col.shift2Ms < -1.f && std::abs(col.shiftMs + col.shift2Ms) > 1.f;
    }
    CHECK(mismatches == 0);
    CHECK(invalid == 0);
    CHECK(asymmetric);
}

TEST_CASE("Telemetry: identity params give zero shift and unit rate")
{
    const auto in = stereoPhrases();
    EngineParams p;
    p.plan.timingMs = 0.0f;
    p.plan.pitchVarCents = 0.0f;
    p.plan.volumeVarDb = 0.0f;
    DoubleEngine e;
    setup(e, 2, p);
    const auto r = feed(e, in);
    REQUIRE(!r.columns.empty());
    size_t bad = 0;
    for (const auto& col : r.columns)
        bad += (col.shiftMs == 0.0f && col.shift2Ms == 0.0f && col.rate == 1.0f && col.cents == 0.0f) ? 0u : 1u;
    CHECK(bad == 0);
}

TEST_CASE("Telemetry: segments match boundary count")
{
    const auto in = stereoPhrases();
    DoubleEngine e;
    setup(e, 2, {});
    const auto r = feed(e, in);
    uint32_t boundaries = 0;
    bool increasing = true;
    for (size_t i = 0; i < r.segments.size(); ++i)
    {
        boundaries += r.segments[i].type != dbl::EventType::SilenceStart ? 1u : 0u;
        if (i > 0)
            increasing = increasing && r.segments[i].pos > r.segments[i - 1].pos;
    }
    CHECK(e.boundaryCount() > 10);
    CHECK(boundaries == e.boundaryCount());
    CHECK(increasing);
}

TEST_CASE("Telemetry: telemetry ring overflow is bounded")
{
    const Channels in { std::vector<float>(dbl::dev::numSamples(kSr, 60.0), 0.0f) };
    DoubleEngine e;
    setup(e, 1, {});
    feed(e, in, 512, false);

    TelemetryColumn cols[128];
    const int n = e.drainColumns(cols, 128);
    REQUIRE(n > 0);
    CHECK(n <= 64);
    const int64_t last = e.nextPos() / kCol - 1;
    CHECK(cols[n - 1].index == last);
    for (int i = 1; i < n; ++i)
        CHECK(cols[i].index == cols[i - 1].index + 1);
    CHECK(e.drainColumns(cols, 128) == 0);
}
