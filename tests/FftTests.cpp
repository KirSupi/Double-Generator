#include <catch2/catch_test_macros.hpp>

#include "double/Fft.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

using dbl::RealFft;

TEST_CASE("RealFft: sine at bin 10 peaks at bin 10")
{
    RealFft fft(10);
    REQUIRE(fft.size() == 1024);
    std::vector<float> in(1024);
    for (int n = 0; n < 1024; ++n)
        in[static_cast<size_t>(n)] = static_cast<float>(std::sin(2.0 * std::numbers::pi * 10.0 * n / 1024.0));

    std::vector<float> mags(513);
    fft.magnitudes(in.data(), mags.data());

    const auto peak = std::max_element(mags.begin(), mags.end()) - mags.begin();
    CHECK(peak == 10);
    CHECK(std::abs(mags[10] - 512.0f) < 1e-2f);
    CHECK(mags[11] < 1e-2f);
}

TEST_CASE("RealFft: impulse gives flat magnitude")
{
    RealFft fft(10);
    std::vector<float> in(1024, 0.0f);
    in[37] = 1.0f;
    std::vector<float> mags(513);
    fft.magnitudes(in.data(), mags.data());

    for (float m : mags)
        CHECK(std::abs(m - mags[0]) <= 1e-5f);
    CHECK(std::abs(mags[0] - 1.0f) <= 1e-5f);
}
