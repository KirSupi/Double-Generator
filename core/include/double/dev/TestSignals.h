#pragma once

// Deterministic test-signal generators for tests and dev tools. Not for the real-time path.

#include "double/Random.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <vector>

namespace dbl::dev
{
inline size_t numSamples(double sr, double sec)
{
    return static_cast<size_t>(std::max(0.0, std::round(sr * sec)));
}

inline std::vector<float> sine(double sr, double sec, double hz, float amp)
{
    std::vector<float> x(numSamples(sr, sec));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / sr));
    return x;
}

// 8 harmonics with amplitude 1/k (those above Nyquist are skipped), normalized to peak `amp`.
inline std::vector<float> harmonic(double sr, double sec, double f0, float amp, double vibratoCents = 0.0, double vibratoHz = 5.0)
{
    std::vector<float> x(numSamples(sr, sec));
    double phase = 0.0; // fundamental phase in cycles
    double peak = 0.0;
    std::vector<double> y(x.size());
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = static_cast<double>(i) / sr;
        const double f = f0 * std::exp2(vibratoCents * std::sin(2.0 * std::numbers::pi * vibratoHz * t) / 1200.0);
        double v = 0.0;
        for (int k = 1; k <= 8; ++k)
            if (k * f < 0.5 * sr)
                v += std::sin(2.0 * std::numbers::pi * k * phase) / k;
        y[i] = v;
        peak = std::max(peak, std::abs(v));
        phase += f / sr;
        phase -= std::floor(phase);
    }
    const double g = peak > 0.0 ? amp / peak : 0.0;
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = static_cast<float>(y[i] * g);
    return x;
}

inline std::vector<float> noise(double sr, double sec, float amp, uint64_t seed)
{
    std::vector<float> x(numSamples(sr, sec));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = amp * randSigned(seed, static_cast<int64_t>(i), 0);
    return x;
}

inline std::vector<float> silence(double sr, double sec)
{
    return std::vector<float>(numSamples(sr, sec), 0.0f);
}

inline std::vector<float> concat(std::initializer_list<std::vector<float>> parts)
{
    size_t total = 0;
    for (const auto& p : parts)
        total += p.size();
    std::vector<float> x;
    x.reserve(total);
    for (const auto& p : parts)
        x.insert(x.end(), p.begin(), p.end());
    return x;
}

// Per syllable: 15 ms noise burst at -12 dB rel `amp`, then a harmonic tone (10 ms attack) whose level falls
// linearly (in dB) to -20 dB over the last 30 % of `syllableSec`. Later syllables overwrite overlap.
inline std::vector<float> syllables(double sr, std::vector<double> onsetSec, double syllableSec, float f0, float amp, uint64_t seed)
{
    double endSec = 0.0;
    for (double t : onsetSec)
        endSec = std::max(endSec, t + syllableSec);
    std::vector<float> x(numSamples(sr, endSec), 0.0f);

    const size_t burstLen = numSamples(sr, 0.015);
    const size_t sylLen = numSamples(sr, syllableSec);
    const size_t attackLen = std::max<size_t>(1, numSamples(sr, 0.010));
    const double fadeStart = 0.7 * static_cast<double>(sylLen);
    const float burstAmp = amp * std::pow(10.0f, -12.0f / 20.0f);

    for (size_t i = 0; i < onsetSec.size(); ++i)
    {
        const size_t start = numSamples(sr, onsetSec[i]);
        const double pitch = f0 * (1.0 + 0.03 * randSigned(seed, static_cast<int64_t>(i), 7));
        const size_t toneLen = sylLen > burstLen ? sylLen - burstLen : 0;
        const auto tone = harmonic(sr, static_cast<double>(toneLen) / sr, pitch, amp);

        for (size_t n = 0; n < sylLen && start + n < x.size(); ++n)
        {
            float v = 0.0f;
            if (n < burstLen)
            {
                v = burstAmp * randSigned(seed, static_cast<int64_t>(i) * 1000000 + static_cast<int64_t>(n), 8);
            }
            else if (n - burstLen < tone.size())
            {
                const size_t k = n - burstLen;
                double g = std::min(1.0, static_cast<double>(k) / static_cast<double>(attackLen));
                if (static_cast<double>(n) >= fadeStart)
                {
                    const double frac = (static_cast<double>(n) - fadeStart) / (static_cast<double>(sylLen) - fadeStart);
                    g *= std::pow(10.0, -20.0 * frac / 20.0);
                }
                v = static_cast<float>(tone[k] * g);
            }
            x[start + n] = v;
        }
    }
    return x;
}
} // namespace dbl::dev
