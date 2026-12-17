#include <catch2/catch_test_macros.hpp>

#include "double/Random.h"

#include <algorithm>
#include <cmath>

using dbl::hash64;
using dbl::randSigned;

TEST_CASE("hash64 is a pure function")
{
    const auto base = hash64(7, 123, 2);
    CHECK(base == hash64(7, 123, 2));
    CHECK(base != hash64(8, 123, 2));
    CHECK(base != hash64(7, 124, 2));
    CHECK(base != hash64(7, 123, 3));
}

TEST_CASE("hash64 pinned value")
{
    CHECK(hash64(0, 0, 0) == 0xA706DD2F4D197E6Full);
}

TEST_CASE("randSigned range and mean")
{
    constexpr int n = 100000;
    double sum = 0.0;
    float lo = 2.0f;
    float hi = -2.0f;
    bool allInRange = true;

    for (int i = 0; i < n; ++i)
    {
        const float v = randSigned(42, i, 1);
        allInRange = allInRange && v >= -1.0f && v <= 1.0f;
        sum += v;
        lo = std::min(lo, v);
        hi = std::max(hi, v);
    }

    CHECK(allInRange);
    CHECK(std::abs(sum / n) < 0.01);
    CHECK(lo < -0.99f);
    CHECK(hi > 0.99f);
}

TEST_CASE("randSigned negative index")
{
    const float v = randSigned(1, -5, 0);
    CHECK(v >= -1.0f);
    CHECK(v <= 1.0f);
    CHECK(v != randSigned(1, 5, 0));
}
