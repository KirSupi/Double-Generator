#include "double/Segmenter.h"

#include <algorithm>
#include <cmath>

namespace dbl
{
namespace
{
constexpr double kHoldSec = 0.060; // gaps shorter than this (between words, plosive closures) are not silence
// kHoldSec also acts as a minimum segment at phrase starts: sound shorter than this never ends a silence.
constexpr float kSilenceEndMarginDb = 3.0f;
constexpr int kPeakRadius = 3;
constexpr int kFluxMeanFrames = 16;
constexpr int kRiseFrames = 4;
constexpr float kFluxThreshLow = 0.12f;  // at sensitivity 0
constexpr float kFluxThreshHigh = 0.02f; // at sensitivity 1
constexpr float kRiseDbLow = 12.0f;
constexpr float kRiseDbHigh = 4.0f;

float lerp(float a, float b, float t) noexcept
{
    return a + (b - a) * t;
}
} // namespace

void Segmenter::prepare(double sampleRate, int hop)
{
    sampleRate_ = sampleRate;
    hop_ = std::max(1, hop);
    hold_ = std::max(1, static_cast<int>(std::ceil(kHoldSec * sampleRate_ / hop_)));
    reset();
}

void Segmenter::reset()
{
    count_ = 0;
    sounding_ = false;
    runLength_ = 0;
    runStartPos_ = 0;
    runStartFrame_ = 0;
    hasLastOnset_ = false;
    lastOnsetPos_ = 0;
}

void Segmenter::setParams(const SegmenterParams& p) noexcept
{
    params_ = p;
    params_.sensitivity = std::clamp(p.sensitivity, 0.0f, 1.0f);
}

// n is a local frame number (0 = first frame after reset); windows are clipped to the frames available.
float Segmenter::smoothedLevel(int64_t n) const noexcept
{
    const int64_t lo = std::max<int64_t>(0, n - 1);
    const int64_t hi = std::min(count_ - 1, n + 1);
    float sum = 0.0f;
    for (int64_t i = lo; i <= hi; ++i)
        sum += at(i).levelDb;
    return sum / static_cast<float>(hi - lo + 1);
}

bool Segmenter::fluxOnset(int64_t n) const noexcept
{
    const float flux = at(n).flux;
    const int64_t lo = std::max<int64_t>(0, n - kPeakRadius);
    const int64_t hi = std::min(count_ - 1, n + kPeakRadius);
    for (int64_t i = lo; i <= hi; ++i)
        if (at(i).flux > flux)
            return false;

    const int64_t meanLo = std::max<int64_t>(0, n - kFluxMeanFrames);
    float mean = 0.0f;
    if (n > meanLo)
    {
        for (int64_t i = meanLo; i < n; ++i)
            mean += at(i).flux;
        mean /= static_cast<float>(n - meanLo);
    }
    return flux - mean > lerp(kFluxThreshLow, kFluxThreshHigh, params_.sensitivity);
}

bool Segmenter::levelRise(int64_t n) const noexcept
{
    if (n <= 0)
        return false;
    float minLevel = at(n - 1).levelDb;
    for (int64_t i = std::max<int64_t>(0, n - kRiseFrames); i < n - 1; ++i)
        minLevel = std::min(minLevel, at(i).levelDb);
    return at(n).levelDb - minLevel >= lerp(kRiseDbLow, kRiseDbHigh, params_.sensitivity);
}

// Abrupt note ends (cut-offs) also produce spectral flux; reject flux peaks followed right away by silence.
bool Segmenter::silenceAhead(int64_t n) const noexcept
{
    for (int64_t i = n + 1; i <= std::min(count_ - 1, n + kPeakRadius); ++i)
        if (at(i).levelDb < params_.silenceThresholdDb)
            return true;
    return false;
}

void Segmenter::push(const FrameFeatures& f, std::vector<SegEvent>& out)
{
    history_[static_cast<size_t>(count_) & (kHistory - 1)] = f;
    ++count_;

    const int64_t n = count_ - 1 - kDecisionDelayFrames;
    if (n < 0)
        return;

    const FrameFeatures& fr = at(n);
    const float level = smoothedLevel(n);
    const float thr = params_.silenceThresholdDb;

    if (sounding_)
    {
        if (level < thr)
        {
            if (runLength_++ == 0)
            {
                runStartPos_ = fr.centerPos;
                runStartFrame_ = fr.frameIndex;
            }
            if (runLength_ >= hold_)
            {
                out.push_back({ EventType::SilenceStart, runStartPos_, runStartFrame_ });
                sounding_ = false;
                runLength_ = 0;
            }
            return;
        }
        runLength_ = 0;

        const auto minSeg = static_cast<int64_t>(std::llround(params_.minSegmentMs * 0.001 * sampleRate_));
        if (hasLastOnset_ && fr.centerPos - lastOnsetPos_ < minSeg)
            return;
        if ((fluxOnset(n) && !silenceAhead(n)) || (levelRise(n) && !levelRise(n - 1)))
        {
            out.push_back({ EventType::Onset, fr.centerPos, fr.frameIndex });
            hasLastOnset_ = true;
            lastOnsetPos_ = fr.centerPos;
        }
        return;
    }

    if (level > thr + kSilenceEndMarginDb)
    {
        if (runLength_++ == 0)
        {
            runStartPos_ = fr.centerPos;
            runStartFrame_ = fr.frameIndex;
        }
        if (runLength_ >= hold_)
        {
            out.push_back({ EventType::SilenceEnd, runStartPos_, runStartFrame_ });
            sounding_ = true;
            runLength_ = 0;
            hasLastOnset_ = true;
            lastOnsetPos_ = runStartPos_;
        }
        return;
    }
    runLength_ = 0;
}
} // namespace dbl
