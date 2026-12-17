#pragma once

#include <cstdint>
#include <vector>

namespace dbl
{
// Multichannel history addressed by absolute sample position, plus a mono (channel mean) mirror.
class RingBuffer
{
public:
    void prepare(int numChannels, int minCapacity); // capacity = next pow2 >= minCapacity; allocates
    void reset(int64_t startAbs);                    // clears; writePos() = startAbs
    void push(const float* const* channels, int numSamples);

    int64_t writePos() const noexcept { return writePos_; }
    int numChannels() const noexcept { return numChannels_; }
    int capacity() const noexcept { return static_cast<int>(mask_ + 1); }

    // 0 if abs < startAbs, abs >= writePos, or older than capacity.
    float sample(int ch, int64_t abs) const noexcept;
    float mono(int64_t abs) const noexcept;

    // 4-point Catmull-Rom; exact at integer positions.
    float readInterp(int ch, double absPos) const noexcept;
    float readInterpMono(double absPos) const noexcept;

private:
    bool valid(int64_t abs) const noexcept;
    size_t index(int64_t abs) const noexcept { return static_cast<size_t>(static_cast<uint64_t>(abs) & mask_); }
    float interp(const float* buf, double absPos) const noexcept;

    int numChannels_ = 0;
    uint64_t mask_ = 0;
    int64_t startAbs_ = 0;
    int64_t writePos_ = 0;
    std::vector<std::vector<float>> data_;
    std::vector<float> mono_;
};
} // namespace dbl
