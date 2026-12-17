#pragma once

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <limits>
#include <span>
#include <vector>

namespace dbl::test
{
inline double rmsDb(std::span<const float> x)
{
    double sum = 0.0;
    for (float v : x)
        sum += static_cast<double>(v) * v;
    const double meanSq = x.empty() ? 0.0 : sum / static_cast<double>(x.size());
    return 10.0 * std::log10(meanSq + 1e-12);
}

// Normalized autocorrelation pitch estimate with parabolic interpolation. Returns 0 if no periodicity is found.
inline double estimateF0(std::span<const float> x, double sr, double minHz = 60.0, double maxHz = 1000.0)
{
    const auto n = static_cast<std::ptrdiff_t>(x.size());
    const auto minLag = static_cast<std::ptrdiff_t>(std::floor(sr / maxHz));
    const auto maxLag = static_cast<std::ptrdiff_t>(std::ceil(sr / minHz));
    if (minLag < 1 || maxLag + 2 >= n)
        return 0.0;

    std::vector<double> r(static_cast<size_t>(maxLag + 2), 0.0);
    for (std::ptrdiff_t lag = minLag - 1; lag <= maxLag + 1; ++lag)
    {
        double xy = 0.0, xx = 0.0, yy = 0.0;
        for (std::ptrdiff_t i = 0; i + lag < n; ++i)
        {
            const double a = x[static_cast<size_t>(i)];
            const double b = x[static_cast<size_t>(i + lag)];
            xy += a * b;
            xx += a * a;
            yy += b * b;
        }
        const double den = std::sqrt(xx * yy);
        r[static_cast<size_t>(lag)] = den > 0.0 ? xy / den : 0.0;
    }

    double best = 0.0;
    for (std::ptrdiff_t lag = minLag; lag <= maxLag; ++lag)
        best = std::max(best, r[static_cast<size_t>(lag)]);
    if (best <= 0.0)
        return 0.0;

    // Smallest-lag local maximum close to the global maximum avoids octave-down errors.
    for (std::ptrdiff_t lag = minLag; lag <= maxLag; ++lag)
    {
        const double c = r[static_cast<size_t>(lag)];
        const double l = r[static_cast<size_t>(lag - 1)];
        const double h = r[static_cast<size_t>(lag + 1)];
        if (c >= 0.9 * best && c >= l && c >= h)
        {
            const double den = l - 2.0 * c + h;
            const double delta = den != 0.0 ? 0.5 * (l - h) / den : 0.0;
            return sr / (static_cast<double>(lag) + delta);
        }
    }
    return 0.0;
}

inline float maxAbsDiff(std::span<const float> a, std::span<const float> b)
{
    if (a.size() != b.size())
        return std::numeric_limits<float>::infinity();
    float m = 0.0f;
    for (size_t i = 0; i < a.size(); ++i)
    {
        const float diff = std::abs(a[i] - b[i]);
        if (!std::isfinite(diff))
            return std::numeric_limits<float>::infinity();
        m = std::max(m, diff);
    }
    return m;
}

inline float maxStep(std::span<const float> x)
{
    float m = 0.0f;
    for (size_t i = 1; i < x.size(); ++i)
    {
        const float step = std::abs(x[i] - x[i - 1]);
        if (!std::isfinite(step))
            return std::numeric_limits<float>::infinity();
        m = std::max(m, step);
    }
    return m;
}

// In-place iterative radix-2 complex FFT; size must be a power of two.
inline void fftInPlace(std::vector<std::complex<double>>& a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    const double pi = std::acos(-1.0);
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const std::complex<double> wl = std::polar(1.0, -2.0 * pi / static_cast<double>(len));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<double> w(1.0);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[i + k];
                const auto v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// Welch magnitude-squared coherence: Hann 8192, hop 2048, spectra averaged over consecutive blocks of 8 frames.
// The long window keeps the bias from a time offset small for shifts up to ~60 ms.
// Mean over bins in [loHz, hiHz] and over blocks; blocks whose `a` energy is below -60 dBFS are skipped
// (returns 0 if every block is skipped).
inline double meanCoherence(std::span<const float> a, std::span<const float> b, double sr, double loHz = 300,
                            double hiHz = 5000)
{
    constexpr size_t kN = 8192, kHop = 2048, kFrames = 8;
    const size_t len = std::min(a.size(), b.size());
    const double pi = std::acos(-1.0);
    std::vector<double> win(kN);
    for (size_t i = 0; i < kN; ++i)
        win[i] = 0.5 - 0.5 * std::cos(2.0 * pi * static_cast<double>(i) / static_cast<double>(kN));

    const auto lo = static_cast<size_t>(std::ceil(loHz * kN / sr));
    const auto hi = std::min(kN / 2, static_cast<size_t>(std::floor(hiHz * kN / sr)));
    if (len < kN || hi < lo)
        return 0.0;
    const size_t frames = (len - kN) / kHop + 1;
    const size_t bins = hi - lo + 1;

    std::vector<std::complex<double>> fa(kN), fb(kN), sab(bins);
    std::vector<double> saa(bins), sbb(bins);
    double total = 0.0;
    size_t blocks = 0;
    for (size_t f0 = 0; f0 + kFrames <= frames; f0 += kFrames)
    {
        const size_t s0 = f0 * kHop, s1 = (f0 + kFrames - 1) * kHop + kN;
        double energy = 0.0;
        for (size_t n = s0; n < s1; ++n)
            energy += static_cast<double>(a[n]) * a[n];
        if (10.0 * std::log10(energy / static_cast<double>(s1 - s0) + 1e-30) < -60.0)
            continue;

        std::fill(sab.begin(), sab.end(), std::complex<double>{});
        std::fill(saa.begin(), saa.end(), 0.0);
        std::fill(sbb.begin(), sbb.end(), 0.0);
        for (size_t f = f0; f < f0 + kFrames; ++f)
        {
            for (size_t i = 0; i < kN; ++i)
            {
                fa[i] = win[i] * static_cast<double>(a[f * kHop + i]);
                fb[i] = win[i] * static_cast<double>(b[f * kHop + i]);
            }
            fftInPlace(fa);
            fftInPlace(fb);
            for (size_t k = 0; k < bins; ++k)
            {
                sab[k] += fa[lo + k] * std::conj(fb[lo + k]);
                saa[k] += std::norm(fa[lo + k]);
                sbb[k] += std::norm(fb[lo + k]);
            }
        }
        double sum = 0.0;
        for (size_t k = 0; k < bins; ++k)
        {
            const double den = saa[k] * sbb[k];
            sum += den > 0.0 ? std::norm(sab[k]) / den : 0.0;
        }
        total += sum / static_cast<double>(bins);
        ++blocks;
    }
    return blocks > 0 ? total / static_cast<double>(blocks) : 0.0;
}
} // namespace dbl::test
