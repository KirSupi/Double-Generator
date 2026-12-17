#include "double/FrameAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dbl
{
namespace
{
int64_t floorDiv(int64_t a, int64_t b) noexcept
{
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0)))
        --q;
    return q;
}

int64_t ceilDiv(int64_t a, int64_t b) noexcept
{
    return -floorDiv(-a, b);
}
} // namespace

void FrameAnalyzer::prepare(double sampleRate)
{
    const auto minSize = static_cast<int>(std::ceil(0.02 * sampleRate));
    int order = 2; // four samples minimum so the quarter-window hop is positive
    while ((1 << order) < minSize)
        ++order;
    fftSize_ = 1 << order;
    hop_ = fftSize_ / 4;

    fft_ = std::make_unique<RealFft>(order);
    const auto n = static_cast<size_t>(fftSize_);
    window_.resize(n);
    double windowSum = 0.0;
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(n));
        window_[i] = static_cast<float>(w);
        windowSum += window_[i];
    }
    magScale_ = static_cast<float>(2.0 / windowSum);

    const int numBins = fftSize_ / 2 + 1;
    binLo_ = std::clamp(static_cast<int>(std::ceil(80.0 * fftSize_ / sampleRate)), 0, numBins - 1);
    binHi_ = std::clamp(static_cast<int>(std::floor(8000.0 * fftSize_ / sampleRate)), 0, numBins - 1);

    frame_.assign(n, 0.0f);
    mags_.assign(static_cast<size_t>(numBins), 0.0f);
    prevLogMags_.assign(static_cast<size_t>(numBins), 0.0f);
    reset(0);
}

void FrameAnalyzer::reset(int64_t startAbs)
{
    nextFrame_ = ceilDiv(startAbs, hop_);
    hasPrev_ = false;
}

void FrameAnalyzer::process(const RingBuffer& ring, std::vector<FrameFeatures>& out)
{
    const auto n = static_cast<size_t>(fftSize_);
    while (nextFrame_ * hop_ + fftSize_ <= ring.writePos())
    {
        const int64_t start = nextFrame_ * hop_;

        double sumSq = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const float v = ring.mono(start + static_cast<int64_t>(i));
            sumSq += static_cast<double>(v) * v;
            frame_[i] = v * window_[i];
        }
        const auto levelDb = static_cast<float>(10.0 * std::log10(sumSq / static_cast<double>(n) + 1e-12));

        fft_->magnitudes(frame_.data(), mags_.data());

        double fluxSum = 0.0;
        for (int k = binLo_; k <= binHi_; ++k)
        {
            const auto kk = static_cast<size_t>(k);
            const float lm = std::log1p(100.0f * mags_[kk] * magScale_);
            if (hasPrev_)
                fluxSum += std::max(0.0f, lm - prevLogMags_[kk]);
            prevLogMags_[kk] = lm;
        }
        const int numFluxBins = binHi_ - binLo_ + 1;
        const float flux = (hasPrev_ && numFluxBins > 0) ? static_cast<float>(fluxSum / numFluxBins) : 0.0f;
        hasPrev_ = true;

        out.push_back({ nextFrame_, start + fftSize_ / 2, levelDb, flux });
        ++nextFrame_;
    }
}
} // namespace dbl
