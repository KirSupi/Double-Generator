#pragma once

#include <vector>

namespace dbl
{
// Iterative radix-2 FFT of a real signal; magnitudes() does not allocate.
class RealFft
{
public:
    explicit RealFft(int order);

    int size() const noexcept { return n_; }

    // in: size() samples; outMags: size()/2 + 1 bins (unnormalized |X[k]|).
    void magnitudes(const float* in, float* outMags) noexcept;

private:
    int n_;
    std::vector<int> bitrev_;
    std::vector<double> cos_;
    std::vector<double> sin_;
    std::vector<double> re_;
    std::vector<double> im_;
};
} // namespace dbl
