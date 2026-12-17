#pragma once

#include "double/RingBuffer.h"

#include <cstdint>
#include <limits>
#include <vector>

namespace dbl
{
struct GrainRequest
{
    double centerU;    // input position under the grain center
    float pitchFactor; // input samples read per output sample
    float gain;
};

struct GrainSource
{
    virtual ~GrainSource() = default;
    // k: grain output span [k*Hs, k*Hs+N), center k*Hs + N/2
    virtual GrainRequest grainFor(int64_t k) = 0;
};

// Pitch-preserving variable-delay synthesis: WSOLA-aligned Hann grains overlap-added at 50 %.
class GrainEngine
{
public:
    void prepare(double sampleRate, int numChannels); // N = 2*round(0.015*sr), Hs = N/2, R = round(0.008*sr)
    int grainSize() const noexcept { return n_; }
    int hopSize() const noexcept { return hs_; }
    int searchRadius() const noexcept { return r_; }
    int inputHistory() const noexcept; // maximum distance behind the output cursor, including interpolation

    void reset(int64_t startAbs); // clears OLA + WSOLA chain; first grain k = floorDiv(startAbs, Hs) - 1

    // Writes output for abs positions [pos, pos+numSamples); pos must equal the previous call's end (or reset start),
    // otherwise the engine resets to pos. Invalid requests (non-finite, gain 0) yield a silent grain; pitch is
    // clamped to the factors corresponding to ±2550 cents.
    void render(const RingBuffer& in, int64_t pos, int numSamples, float* const* out, GrainSource& src) noexcept;

    // Highest abs input index any rendered grain has read (INT64_MIN before the first read).
    int64_t maxInputPosRead() const noexcept { return maxRead_; }

private:
    void synthesize(const RingBuffer& in, int64_t k, GrainSource& src) noexcept;
    double align(const RingBuffer& in, double t, double q, double p, double prevP) noexcept;
    double estimatePeriod(const RingBuffer& in, double t) noexcept; // source samples, 0 if not clearly periodic
    bool hasOnset(const RingBuffer& in, double q, double prevP) const noexcept;
    void noteRead(double highestPos) noexcept;

    int numChannels_ = 0;
    int n_ = 0, hs_ = 0, r_ = 0;
    int periodStep_ = 1, periodCount_ = 0, periodMinLag_ = 0, periodMaxLag_ = 0, corrMinLen_ = 1;
    std::vector<float> window_;
    std::vector<std::vector<float>> acc_; // circular OLA accumulator per channel
    uint64_t accMask_ = 0;
    std::vector<float> cont_;          // mono continuation segment
    std::vector<float> region_;        // mono input around the target, for the search
    std::vector<float> periodIn_;      // decimated mono input for the periodicity estimate
    std::vector<double> periodEnergy_; // running energy of periodIn_
    std::vector<double> periodCorr_;   // normalized autocorrelation per decimated lag
    std::vector<int> tapIndex_;
    std::vector<float> tapWeights_; // 4 Catmull-Rom weights per search sample
    const float* sincTable_ = nullptr; // shared immutable table, initialized in prepare()

    int64_t nextGrain_ = 0;
    int64_t cursor_ = 0; // next output position to emit
    bool hasPrev_ = false;
    double prevStart_ = 0.0;
    double prevP_ = 1.0;
    int64_t maxRead_ = std::numeric_limits<int64_t>::min();
};
} // namespace dbl
