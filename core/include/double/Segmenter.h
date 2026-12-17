#pragma once

#include "double/FrameAnalyzer.h"

#include <array>
#include <cstdint>
#include <vector>

namespace dbl
{
enum class EventType
{
    Onset,
    SilenceStart,
    SilenceEnd
};

struct SegEvent
{
    EventType type;
    int64_t pos;
    int64_t frameIndex;
};

struct SegmenterParams
{
    float sensitivity = 0.5f;
    float minSegmentMs = 90.f;
    float silenceThresholdDb = -50.f;
};

// Turns consecutive analysis frames into onset / silence events. SilenceEnd doubles as a phrase's first onset.
class Segmenter
{
public:
    static constexpr int kDecisionDelayFrames = 4; // decision for frame f happens when frame f+4 is pushed

    void prepare(double sampleRate, int hop);
    void reset(); // state = silent, no events for initial silence
    void setParams(const SegmenterParams&) noexcept;

    // Events are strictly increasing in pos. No allocation if `out` has capacity.
    void push(const FrameFeatures& f, std::vector<SegEvent>& out);

private:
    static constexpr int kHistory = 32; // power of two, > 16 + 1 + 3 + kDecisionDelayFrames

    const FrameFeatures& at(int64_t n) const noexcept { return history_[static_cast<size_t>(n) & (kHistory - 1)]; }
    float smoothedLevel(int64_t n) const noexcept;
    bool fluxOnset(int64_t n) const noexcept;
    bool levelRise(int64_t n) const noexcept;
    bool silenceAhead(int64_t n) const noexcept;

    double sampleRate_ = 48000.0;
    int hop_ = 256;
    int hold_ = 1;
    SegmenterParams params_;

    std::array<FrameFeatures, kHistory> history_ {};
    int64_t count_ = 0; // frames pushed since reset

    bool sounding_ = false;
    int runLength_ = 0;
    int64_t runStartPos_ = 0;
    int64_t runStartFrame_ = 0;
    bool hasLastOnset_ = false;
    int64_t lastOnsetPos_ = 0;
};
} // namespace dbl
