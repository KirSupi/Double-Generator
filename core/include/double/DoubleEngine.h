#pragma once

#include "double/FrameAnalyzer.h"
#include "double/GrainEngine.h"
#include "double/Planner.h"
#include "double/RingBuffer.h"
#include "double/Segmenter.h"
#include "double/Telemetry.h"

#include <array>
#include <cstdint>
#include <vector>

namespace dbl
{
struct EngineParams
{
    SegmenterParams seg;
    PlannerParams plan;
    float outputGainDb = 0.f;
    bool dual = false;     // two voices around the dry signal; Single plays the primary voice only
    float panL = 100.f;    // outward pan of voice 1, percent
    float panR = 100.f;    // outward pan of voice 2, percent (ignored while panLink)
    bool panLink = true;   // voice 2 uses panL
    float dryGainDb = 0.f; // Dual or Tracks; <= -60 is an exact mute
    bool tracks = false;
    float dryPan = 0.f, pan1 = -75.f, pan2 = 75.f; // signed pan, percent
    float gain1Db = -6.0205999f, gain2Db = -6.0205999f;
    bool muteDry = false, mute1 = false, mute2 = false;
    float dryCents = 0.0f, voice1Cents = 0.0f, voice2Cents = 0.0f;
    bool soloDry = false, solo1 = false, solo2 = false;
};

inline std::array<bool, 3> silencedTracks(bool dual, const std::array<bool, 3>& muted,
                                         const std::array<bool, 3>& soloed) noexcept
{
    const bool anySolo = soloed[0] || soloed[1] || (dual && soloed[2]);
    return { muted[0] || (anySolo && !soloed[0]),
             muted[1] || (anySolo && !soloed[1]),
             !dual || muted[2] || (anySolo && !soloed[2]) };
}

// Real-time doubler: input -> analysis -> segmentation -> drift plan -> grain synthesis, constant latency.
class DoubleEngine
{
public:
    static constexpr int kChunk = 32; // internal processing grid (absolute)
    static constexpr double kGainRampMs = 20.0; // output gain, mix and pan changes are ramped over this time

    DoubleEngine() = default;
    DoubleEngine(const DoubleEngine&) = delete; // holds a self-pointer (grain source)
    DoubleEngine(DoubleEngine&&) = delete;
    DoubleEngine& operator=(const DoubleEngine&) = delete;
    DoubleEngine& operator=(DoubleEngine&&) = delete;

    void prepare(double sampleRate, int numChannels, int maxBlockSize); // allocates everything
    int latencySamples() const noexcept;                                // round(0.4*sr)
    int grainSize() const noexcept;
    void reset(int64_t startAbs); // also zeroes boundaryCount() and plannerCommitClampCount()
    void setParams(const EngineParams&) noexcept; // takes effect at next process()
    void process(float* const* channels, int numChannels, int numSamples) noexcept; // in-place, any numSamples >= 0
    int64_t nextPos() const noexcept;
    uint32_t boundaryCount() const noexcept; // +1 per Onset/SilenceEnd
    int plannerCommitClampCount() const noexcept;

    // Telemetry, same thread as process(). Up to kTelemetryPending columns/segments are kept; if not drained, the
    // oldest are overwritten. reset() discards pending telemetry; after reset(startAbs) inside a column, that
    // column's min/max cover only the samples from startAbs on.
    static constexpr int kTelemetryColumn = 256;
    static constexpr int kTelemetryPending = 64;
    int drainColumns(TelemetryColumn* out, int max) noexcept;   // columns completed since last drain, oldest first
    int drainSegments(TelemetrySegment* out, int max) noexcept; // events passed to the planner, oldest first

private:
    enum RampId { kOut, kMode, kDry, kAL, kAR, kBL, kBR, kRamps };
    enum MixRampId { kStereoVoice1, kDryLeft, kDryRight, kVoice1Left, kVoice1Right, kVoice2Left, kVoice2Right, kMixRamps };
    using Mix = std::array<float, kMixRamps>;

    template <class T>
    struct Pending // fixed-size FIFO that overwrites its oldest item when full
    {
        std::array<T, kTelemetryPending> items {};
        int first = 0, count = 0;

        void push(const T& v) noexcept;
        int drain(T* out, int max) noexcept;
    };

    struct Source : GrainSource
    {
        const DoubleEngine* engine = nullptr;
        const Planner* planner = nullptr;
        float cents = 0.0f;
        GrainRequest grainFor(int64_t k) override;
    };

    void processSpan(float* const* channels, int hostChannels, int offset, int n) noexcept;
    void updateTargets() noexcept; // mix, pan and gain ramp targets from pending_
    Mix legacyMix(bool current) const noexcept;
    void beginMixChunk(int64_t span) noexcept;
    void analyze() noexcept;
    double inputPosAt(double t, const Planner& planner) const noexcept; // u = t - L - shift(u), fixed-point iteration
    void completeColumn() noexcept;
    void resetColumn() noexcept;

    double sampleRate_ = 48000.0;
    int numChannels_ = 0;
    int latency_ = 0;

    RingBuffer ring_;
    FrameAnalyzer analyzer_;
    Segmenter segmenter_;
    Planner planner_;  // primary voice, plays alone in Single
    Planner planner2_; // secondary voice: own magnitudes, pitch and gain, opposite phrase sign
    GrainEngine grain_, grain2_, dryGrain_;
    Source source_, source2_, drySource_;

    std::vector<FrameFeatures> frames_;
    std::vector<SegEvent> events_;
    std::vector<std::vector<float>> in_; // sanitised input span
    std::vector<std::vector<float>> out_, out2_, pitchedDry_;
    std::vector<float*> outPtrs_, out2Ptrs_, pitchedDryPtrs_;
    std::vector<const float*> inPtrs_;

    // Linear ramp that follows the absolute kChunk grid, so block sizes cannot change it.
    struct Ramp
    {
        float current = 0.0f; // value reached at the end of the last completed chunk
        float target = 0.0f, step = 0.0f;
        float from = 0.0f, to = 0.0f; // span of the chunk in progress

        void latch(float v) noexcept;
        void begin(float newTarget, int rampSamples, int64_t span) noexcept;
        void end() noexcept { current = to; }
        float at(float f) const noexcept { return from + (to - from) * f; }
    };

    EngineParams pending_;
    int gainRampSamples_ = 1;
    int dryPitchLevel_ = 0, dryPitchStep_ = 0; // fade position in samples and direction for the current chunk
    float targets_[kRamps] {};
    Ramp ramps_[kRamps];
    Mix mixTargets_ {};
    std::array<Ramp, kMixRamps> mixRamps_;
    bool matrixActive_ = false;     // Tracks, including handoffs to and from legacy routing
    bool latchPending_ = true;     // first processing after reset takes the parameters without a fade
    int64_t chunkStart_ = 0, chunkEnd_ = 0; // span the current ramps cover

    int64_t nextPos_ = 0;
    uint32_t boundaries_ = 0;

    float colInMin_ = 0.0f, colInMax_ = 0.0f, colOutMin_ = 0.0f, colOutMax_ = 0.0f; // current column so far
    std::array<float, 3> sourceMin_ {}, sourceMax_ {}; // Original, voice 1, voice 2
    Pending<TelemetryColumn> columns_;
    Pending<TelemetrySegment> segments_;
};
} // namespace dbl
