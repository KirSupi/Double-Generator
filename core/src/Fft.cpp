#include "double/Fft.h"

#include <cmath>
#include <numbers>

namespace dbl
{
RealFft::RealFft(int order)
    : n_(1 << order)
{
    const auto n = static_cast<size_t>(n_);
    bitrev_.resize(n);
    for (int i = 0; i < n_; ++i)
    {
        int r = 0;
        for (int b = 0; b < order; ++b)
            r |= ((i >> b) & 1) << (order - 1 - b);
        bitrev_[static_cast<size_t>(i)] = r;
    }
    cos_.resize(n / 2);
    sin_.resize(n / 2);
    for (size_t k = 0; k < n / 2; ++k)
    {
        const double a = -2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(n_);
        cos_[k] = std::cos(a);
        sin_[k] = std::sin(a);
    }
    re_.resize(n);
    im_.resize(n);
}

void RealFft::magnitudes(const float* in, float* outMags) noexcept
{
    const auto n = static_cast<size_t>(n_);
    for (size_t i = 0; i < n; ++i)
    {
        re_[static_cast<size_t>(bitrev_[i])] = in[i];
        im_[i] = 0.0;
    }

    for (size_t len = 2; len <= n; len <<= 1)
    {
        const size_t half = len / 2;
        const size_t step = n / len;
        for (size_t base = 0; base < n; base += len)
        {
            for (size_t j = 0; j < half; ++j)
            {
                const double wr = cos_[j * step];
                const double wi = sin_[j * step];
                const size_t a = base + j;
                const size_t b = a + half;
                const double tr = re_[b] * wr - im_[b] * wi;
                const double ti = re_[b] * wi + im_[b] * wr;
                re_[b] = re_[a] - tr;
                im_[b] = im_[a] - ti;
                re_[a] += tr;
                im_[a] += ti;
            }
        }
    }

    for (size_t k = 0; k <= n / 2; ++k)
        outMags[k] = static_cast<float>(std::sqrt(re_[k] * re_[k] + im_[k] * im_[k]));
}
} // namespace dbl
