#pragma once

#include "double/Curve.h"
#include "double/Segmenter.h"

#include <cstdint>
#include <vector>

namespace dbl
{
struct PlannerParams
{
    uint64_t seed = 1;
    float timingMs = 30.f;
    float minOffsetMs = 12.f;
    float variation = 0.6f;
    float stretchLimit = 0.12f;
    float pitchVarCents = 12.f;
    float volumeVarDb = 1.f;
};

// Deterministic per-syllable drift: time shift, pitch and gain as piecewise-linear curves over input position.
// The shift keeps one sign per phrase with a minimum magnitude, and the pitch carries a continuous wander,
// so the double does not comb-filter against the original when summed.
class Planner
{
public:
    static constexpr double kRampMaxMs = 200.0, kSilenceSlope = 0.5, kTransitionMs = 30.0, kOnsetGuardMs = 30.0;
    static constexpr float kMaxTimingMs = 60.f; // upper end of the `timing` parameter; |shift| never exceeds it
    static constexpr int kMaxCurvePoints = 4096;
    static constexpr double kWanderKnotMs = 150.0;

    void prepare(double sampleRate);
    // all curves = 0, committed = startAbs, state = silent; when starting mid-phrase the first syllables ramp up from
    // a zero shift (sign +1 until the next SilenceEnd), so Dmin is not guaranteed before the shift has built up
    void reset(int64_t startAbs);
    // the wander seed is latched per phrase (at SilenceEnd and reset): a seed change moves the pitch from the next phrase
    void setParams(const PlannerParams&) noexcept;
    void setCommitted(int64_t pos) noexcept; // positions < pos are frozen
    // requestedSign (+1/-1, 0 = none) replaces the random phrase sign at a SilenceEnd, before the short-gap check
    // that may still keep the previous sign
    void onEvent(const SegEvent& e, double requestedSign = 0.0) noexcept;
    // sign (+1/-1) a SilenceEnd at pos must keep because the shift cannot cross zero and reach Dmin on the other side
    // by then, 0 if either sign is reachable; the state must be that before the event
    double lockedSignAt(double pos) const noexcept;
    double phraseSign() const noexcept { return sign_; } // sign (+1/-1) the current phrase's shift is heading to

    double shiftAt(double u) const noexcept; // samples
    float centsAt(double u) const noexcept;
    float gainDbAt(double u) const noexcept;

    void discardBefore(int64_t pos) noexcept;
    int commitClampCount() const noexcept; // times a ramp start was pushed later by the committed limit

private:
    double target(int64_t frame) const noexcept;
    double minOffsetSamples() const noexcept; // Dmin = clamp(minOffset, 0, timing)
    double wander(double u) const noexcept; // Catmull-Rom through per-knot random values, in [-1, 1]
    void boundary(double b, double rampStart, double slope, int64_t frame) noexcept;
    void transition(Curve& c, double b, double value) noexcept;
    void returnToZero(Curve& c, double s) noexcept;
    void silenceStart(double s) noexcept;

    double sampleRate_ = 48000.0;
    PlannerParams params_;

    Curve shift_, cents_, gain_;
    double committed_ = 0.0;
    double lastBoundary_ = 0.0;
    double lastSilenceStart_ = 0.0;
    double phrase_ = 0.0;
    double sign_ = 1.0;
    int clampCount_ = 0;
    struct SeedChange
    {
        double pos;
        uint64_t seed;
    };
    uint64_t initialWanderSeed_ = 1;
    std::vector<SeedChange> seedChanges_; // phrase switches still in the render history
    bool latchOnParams_ = true; // setParams latches its seed until the first event or commit after reset
};
} // namespace dbl
