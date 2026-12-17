#pragma once

#include "double/Fft.h"
#include "double/RingBuffer.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace dbl
{
struct FrameFeatures
{
    int64_t frameIndex;
    int64_t centerPos;
    float levelDb;
    float flux;
};

// Frame f covers mono samples [f*hop, f*hop + fftSize).
class FrameAnalyzer
{
public:
    void prepare(double sampleRate); // fftSize = next pow2 >= max(4, 0.02*sr); hop = fftSize/4
    int fftSize() const noexcept { return fftSize_; }
    int hop() const noexcept { return hop_; }

    void reset(int64_t startAbs); // next frame index = ceil(startAbs / hop)

    // Appends features for every frame f with f*hop + fftSize <= ring.writePos(), in order.
    // No allocation if `out` has capacity.
    void process(const RingBuffer& ring, std::vector<FrameFeatures>& out);

private:
    int fftSize_ = 0;
    int hop_ = 0;
    int binLo_ = 0;
    int binHi_ = -1;
    float magScale_ = 0.0f;
    int64_t nextFrame_ = 0;
    bool hasPrev_ = false;
    std::unique_ptr<RealFft> fft_;
    std::vector<float> window_;
    std::vector<float> frame_;
    std::vector<float> mags_;
    std::vector<float> prevLogMags_;
};
} // namespace dbl
