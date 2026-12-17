#include <catch2/catch_test_macros.hpp>

#include "double/dev/TestSignals.h"
#include "support/Measure.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace dbl;

TEST_CASE("TestSignals: lengths, peak and determinism")
{
    const auto h = dev::harmonic(48000.0, 0.25, 220.0, 0.5f, 20.0, 5.0);
    CHECK(h.size() == 12000);
    float peak = 0.0f;
    for (float v : h)
        peak = std::max(peak, std::abs(v));
    CHECK(std::abs(peak - 0.5f) < 1e-6f);

    CHECK(dev::noise(48000.0, 0.1, 0.5f, 4) == dev::noise(48000.0, 0.1, 0.5f, 4));
    CHECK(dev::noise(48000.0, 0.1, 0.5f, 4) != dev::noise(48000.0, 0.1, 0.5f, 5));
    CHECK(dev::concat({ dev::silence(48000.0, 0.01), dev::sine(48000.0, 0.02, 100.0, 1.0f) }).size() == 1440);
}

TEST_CASE("Measure: rmsDb and estimateF0")
{
    const auto s = dev::sine(48000.0, 0.5, 1000.0, 1.0f);
    CHECK(std::abs(test::rmsDb(s) - (-3.0103)) < 0.01);
    CHECK(test::rmsDb(dev::silence(48000.0, 0.1)) <= -119.0);

    for (double f0 : { 82.0, 220.0, 440.0, 880.0 })
    {
        const auto h = dev::harmonic(48000.0, 0.2, f0, 0.5f);
        CHECK(std::abs(test::estimateF0(h, 48000.0) - f0) < 0.005 * f0);
    }
    CHECK(test::estimateF0(dev::silence(48000.0, 0.1), 48000.0) == 0.0);
}

TEST_CASE("Measure: maxAbsDiff and maxStep")
{
    const std::vector<float> a { 0.0f, 1.0f, 0.5f };
    const std::vector<float> b { 0.0f, 0.75f, 0.5f };
    CHECK(test::maxAbsDiff(a, b) == 0.25f);
    CHECK(test::maxStep(a) == 1.0f);
    const std::vector<float> broken { 0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f };
    CHECK(std::isinf(test::maxAbsDiff(broken, a)));
    CHECK(std::isinf(test::maxStep(broken)));
}

TEST_CASE("Measure: coherence of identical signals ~1, of independent noise ~0")
{
    constexpr double sr = 48000.0;
    const auto x = dev::noise(sr, 4.0, 0.5f, 21);
    const auto y = dev::noise(sr, 4.0, 0.5f, 22);
    auto delayedBy = [&](size_t d) {
        std::vector<float> v(x.size(), 0.0f);
        std::copy(x.begin(), x.end() - static_cast<std::ptrdiff_t>(d), v.begin() + static_cast<std::ptrdiff_t>(d));
        return v;
    };
    const double same = test::meanCoherence(x, x, sr);
    const double independent = test::meanCoherence(x, y, sr);
    const double shifted = test::meanCoherence(x, delayedBy(1440), sr); // 30 ms
    INFO("identical " << same << ", independent " << independent << ", delayed 30 ms " << shifted);
    CHECK(same > 0.99);
    // 8 Hann frames at 75 % overlap are ~4.7 independent averages: noise floor ~0.21
    CHECK(independent < 0.3);
    // a 30 ms offset inside the 8192 window keeps rho^2 ~0.66 (plus the noise floor)
    CHECK(shifted > 0.6);
    CHECK(test::meanCoherence(dev::silence(sr, 1.0), dev::silence(sr, 1.0), sr) == 0.0);
}
