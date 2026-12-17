#include <catch2/catch_test_macros.hpp>

#include "double/RingBuffer.h"
#include "double/dev/TestSignals.h"

#include <limits>
#include <vector>

using dbl::RingBuffer;

TEST_CASE("RingBuffer: integer readInterp is exact")
{
    const auto x = dbl::dev::noise(48000.0, 0.01, 0.8f, 3);
    RingBuffer ring;
    ring.prepare(1, 1024);
    ring.reset(0);
    const float* chans[] = { x.data() };
    ring.push(chans, static_cast<int>(x.size()));

    CHECK(ring.readInterp(0, 100.0) == ring.sample(0, 100));
    CHECK(ring.sample(0, 100) == x[100]);
    CHECK(ring.readInterpMono(250.0) == ring.mono(250));
}

TEST_CASE("RingBuffer: out-of-range reads return 0")
{
    std::vector<float> ones(300, 1.0f);
    RingBuffer ring;
    ring.prepare(1, 200); // capacity 256
    ring.reset(10);
    const float* chans[] = { ones.data() };
    ring.push(chans, 300); // abs [10, 310), only [54, 310) retained

    CHECK(ring.writePos() == 310);
    CHECK(ring.sample(0, 9) == 0.0f);
    CHECK(ring.sample(0, 310) == 0.0f);
    CHECK(ring.sample(0, 53) == 0.0f);
    CHECK(ring.sample(0, 54) == 1.0f);
    CHECK(ring.sample(0, 309) == 1.0f);
    CHECK(ring.mono(-100) == 0.0f);
    CHECK(ring.mono(1000) == 0.0f);
    CHECK(ring.readInterp(0, 5000.5) == 0.0f);
    CHECK(ring.readInterp(0, -5000.5) == 0.0f);
}

TEST_CASE("RingBuffer: non-finite interp positions return 0")
{
    std::vector<float> ones(64, 1.0f);
    RingBuffer ring;
    ring.prepare(1, 64);
    ring.reset(0);
    const float* chans[] = { ones.data() };
    ring.push(chans, 64);

    CHECK(ring.readInterp(0, std::numeric_limits<double>::quiet_NaN()) == 0.0f);
    CHECK(ring.readInterp(0, std::numeric_limits<double>::infinity()) == 0.0f);
    CHECK(ring.readInterpMono(-std::numeric_limits<double>::infinity()) == 0.0f);
    CHECK(ring.readInterpMono(1e300) == 0.0f);
    CHECK(ring.readInterp(0, 10.5) == 1.0f);
}

TEST_CASE("RingBuffer: mono is channel mean")
{
    std::vector<float> a { 1.0f, 0.5f, -1.0f, 0.25f };
    std::vector<float> b { 0.0f, 0.5f, 1.0f, -0.75f };
    RingBuffer ring;
    ring.prepare(2, 16);
    ring.reset(0);
    const float* chans[] = { a.data(), b.data() };
    ring.push(chans, 4);

    CHECK(ring.numChannels() == 2);
    CHECK(ring.mono(0) == 0.5f);
    CHECK(ring.mono(1) == 0.5f);
    CHECK(ring.mono(2) == 0.0f);
    CHECK(ring.mono(3) == -0.25f);
    CHECK(ring.sample(1, 3) == -0.75f);
}

TEST_CASE("RingBuffer: reset with negative start works")
{
    const auto x = dbl::dev::noise(48000.0, 1000.0 / 48000.0, 0.5f, 9);
    REQUIRE(x.size() == 1000);
    RingBuffer ring;
    ring.prepare(1, 2048);
    ring.reset(-500);
    const float* chans[] = { x.data() };
    ring.push(chans, 1000);

    CHECK(ring.writePos() == 500);
    CHECK(ring.sample(0, -500) == x[0]);
    CHECK(ring.sample(0, -1) == x[499]);
    CHECK(ring.sample(0, 0) == x[500]);
    CHECK(ring.sample(0, -501) == 0.0f);
    CHECK(ring.readInterp(0, -400.0) == x[100]);
}
