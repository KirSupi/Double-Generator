#include "double/RingBuffer.h"

#include <algorithm>
#include <cmath>

namespace dbl
{
void RingBuffer::prepare(int numChannels, int minCapacity)
{
    numChannels_ = std::max(1, numChannels);
    uint64_t cap = 1;
    while (cap < static_cast<uint64_t>(std::max(1, minCapacity)))
        cap <<= 1;
    mask_ = cap - 1;
    data_.assign(static_cast<size_t>(numChannels_), std::vector<float>(cap, 0.0f));
    mono_.assign(cap, 0.0f);
    reset(0);
}

void RingBuffer::reset(int64_t startAbs)
{
    for (auto& ch : data_)
        std::fill(ch.begin(), ch.end(), 0.0f);
    std::fill(mono_.begin(), mono_.end(), 0.0f);
    startAbs_ = startAbs;
    writePos_ = startAbs;
}

void RingBuffer::push(const float* const* channels, int numSamples)
{
    const float invN = 1.0f / static_cast<float>(numChannels_);
    for (int i = 0; i < numSamples; ++i)
    {
        const size_t idx = index(writePos_);
        float sum = 0.0f;
        for (int ch = 0; ch < numChannels_; ++ch)
        {
            const float v = channels[ch][i];
            data_[static_cast<size_t>(ch)][idx] = v;
            sum += v;
        }
        mono_[idx] = sum * invN;
        ++writePos_;
    }
}

bool RingBuffer::valid(int64_t abs) const noexcept
{
    return abs >= startAbs_ && abs < writePos_ && writePos_ - abs <= static_cast<int64_t>(mask_ + 1);
}

float RingBuffer::sample(int ch, int64_t abs) const noexcept
{
    return valid(abs) ? data_[static_cast<size_t>(ch)][index(abs)] : 0.0f;
}

float RingBuffer::mono(int64_t abs) const noexcept
{
    return valid(abs) ? mono_[index(abs)] : 0.0f;
}

float RingBuffer::interp(const float* buf, double absPos) const noexcept
{
    if (!(std::abs(absPos) < 4.0e18)) // non-finite or beyond int64 range
        return 0.0f;
    const double fl = std::floor(absPos);
    const auto i = static_cast<int64_t>(fl);
    const auto t = static_cast<float>(absPos - fl);
    auto at = [&](int64_t a) { return valid(a) ? buf[index(a)] : 0.0f; };
    const float p0 = at(i - 1);
    const float p1 = at(i);
    const float p2 = at(i + 1);
    const float p3 = at(i + 2);
    const float c1 = 0.5f * (p2 - p0);
    const float c2 = p0 - 2.5f * p1 + 2.0f * p2 - 0.5f * p3;
    const float c3 = 0.5f * (p3 - p0) + 1.5f * (p1 - p2);
    return p1 + t * (c1 + t * (c2 + t * c3));
}

float RingBuffer::readInterp(int ch, double absPos) const noexcept
{
    return interp(data_[static_cast<size_t>(ch)].data(), absPos);
}

float RingBuffer::readInterpMono(double absPos) const noexcept
{
    return interp(mono_.data(), absPos);
}
} // namespace dbl
