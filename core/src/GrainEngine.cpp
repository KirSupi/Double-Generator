#include "double/GrainEngine.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace dbl
{
namespace
{
constexpr double kSilentMeanSq = 1e-7;
constexpr double kTieEps = 1e-7;
constexpr int kCoarseStep = 4;
constexpr int kCoarseStride = 2;
// Round the limits to the same float precision as GrainRequest::pitchFactor.
const double kMinPitch = static_cast<float>(std::exp2(-2550.0 / 1200.0));
const double kMaxPitch = static_cast<float>(std::exp2(2550.0 / 1200.0));
constexpr double kSincThreshold = 1.1;
constexpr int kSincTaps = 48, kSincRadius = kSincTaps / 2;
constexpr int kSincPhases = 64, kSincCutoffSteps = 48;
constexpr int kSincRow = (kSincPhases + 1) * kSincTaps;
constexpr double kMaxAbsPos = 1e15;
constexpr double kPeriodAnalysisHz = 12000.0;
constexpr double kMinF0 = 80.0, kMaxF0 = 500.0;
constexpr double kPeriodMinCorr = 0.7, kPeriodBestFraction = 0.9;
constexpr double kMinCorrWindowMs = 6.0;
constexpr int kOnsetBins = 3; // 5 ms each for the 15 ms overlap
constexpr double kOnsetRatio = 4.0;
constexpr double kOnsetFloorMeanSq = 1e-6;

const auto& sincTable()
{
    static const auto table = [] {
        std::vector<float> coefficients((kSincCutoffSteps + 1) * kSincRow);
        for (int cutoff = 0; cutoff <= kSincCutoffSteps; ++cutoff)
        {
            const double p = kSincThreshold + (kMaxPitch - kSincThreshold) * cutoff / kSincCutoffSteps;
            // Leave room for the Blackman window's transition band below the output Nyquist.
            const double fc = 0.5 / p - 1.75 / kSincTaps;
            for (int phase = 0; phase <= kSincPhases; ++phase)
            {
                auto* row = coefficients.data() + cutoff * kSincRow + phase * kSincTaps;
                double sum = 0.0;
                for (int i = 0; i < kSincTaps; ++i)
                {
                    const double x = i - kSincRadius + 1 - static_cast<double>(phase) / kSincPhases;
                    const double a = std::numbers::pi * x / kSincRadius;
                    const double window = 0.42 + 0.5 * std::cos(a) + 0.08 * std::cos(2.0 * a);
                    const double sinc = x == 0.0 ? 2.0 * fc : std::sin(2.0 * std::numbers::pi * fc * x) / (std::numbers::pi * x);
                    row[i] = static_cast<float>(window * sinc);
                    sum += row[i];
                }
                for (int i = 0; i < kSincTaps; ++i)
                    row[i] = static_cast<float>(row[i] / sum);
            }
        }
        return coefficients;
    }();
    return table;
}

int64_t floorDiv(int64_t a, int64_t b) noexcept
{
    const int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
} // namespace

void GrainEngine::prepare(double sampleRate, int numChannels)
{
    sincTable_ = sincTable().data();
    numChannels_ = std::max(1, numChannels);
    hs_ = std::max(1, static_cast<int>(std::lround(0.015 * sampleRate)));
    n_ = 2 * hs_;
    r_ = std::max(0, static_cast<int>(std::lround(0.008 * sampleRate)));

    window_.resize(static_cast<size_t>(n_));
    for (int j = 0; j < n_; ++j)
        window_[static_cast<size_t>(j)] =
            static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * j / static_cast<double>(n_)));

    uint64_t size = 1;
    while (size < static_cast<uint64_t>(2 * n_))
        size <<= 1;
    accMask_ = size - 1;
    acc_.assign(static_cast<size_t>(numChannels_), std::vector<float>(size, 0.0f));

    const int half = n_ / 2;
    cont_.assign(static_cast<size_t>(half), 0.0f);
    const int regionLen = 2 * r_ + 4 + static_cast<int>(std::ceil((half - 1) * kMaxPitch)) + 1;
    region_.assign(static_cast<size_t>(regionLen), 0.0f);
    tapIndex_.assign(static_cast<size_t>(half), 0);
    tapWeights_.assign(static_cast<size_t>(4 * half), 0.0f);

    periodStep_ = std::max(1, static_cast<int>(std::lround(sampleRate / kPeriodAnalysisHz)));
    periodCount_ = n_ / periodStep_;
    periodMinLag_ = std::max(2, static_cast<int>(std::floor(sampleRate / kMaxF0 / periodStep_)));
    periodMaxLag_ = std::min(static_cast<int>(std::ceil(sampleRate / kMinF0 / periodStep_)), periodCount_ / 2);
    periodIn_.assign(static_cast<size_t>(periodCount_), 0.0f);
    periodEnergy_.assign(static_cast<size_t>(periodCount_) + 1, 0.0);
    periodCorr_.assign(static_cast<size_t>(std::max(periodMaxLag_, periodMinLag_) + 2), 0.0);
    corrMinLen_ = std::max(1, static_cast<int>(std::lround(kMinCorrWindowMs * 0.001 * sampleRate)));
    reset(0);
}

int GrainEngine::inputHistory() const noexcept
{
    // At reset inside a hop, the previous grain's centre is up to one hop behind the cursor.
    return static_cast<int>(std::ceil((1.0 + kMaxPitch) * hs_)) + r_ + kSincRadius;
}

void GrainEngine::reset(int64_t startAbs)
{
    for (auto& ch : acc_)
        std::fill(ch.begin(), ch.end(), 0.0f);
    nextGrain_ = floorDiv(startAbs, hs_) - 1;
    cursor_ = startAbs;
    hasPrev_ = false;
    prevStart_ = 0.0;
    prevP_ = 1.0;
    maxRead_ = std::numeric_limits<int64_t>::min();
}

void GrainEngine::render(const RingBuffer& in, int64_t pos, int numSamples, float* const* out, GrainSource& src) noexcept
{
    if (pos != cursor_)
        reset(pos);
    for (int i = 0; i < numSamples; ++i)
    {
        const int64_t n = pos + i;
        while (nextGrain_ * hs_ <= n)
            synthesize(in, nextGrain_++, src);
        const auto idx = static_cast<size_t>(static_cast<uint64_t>(n) & accMask_);
        for (int c = 0; c < numChannels_; ++c)
        {
            float& a = acc_[static_cast<size_t>(c)][idx];
            out[c][i] = a;
            a = 0.0f;
        }
        cursor_ = n + 1;
    }
}

void GrainEngine::noteRead(double highestPos) noexcept
{
    maxRead_ = std::max(maxRead_, static_cast<int64_t>(std::ceil(highestPos)) + 2);
}

void GrainEngine::synthesize(const RingBuffer& in, int64_t k, GrainSource& src) noexcept
{
    const GrainRequest req = src.grainFor(k);
    const bool valid = std::isfinite(req.centerU) && std::abs(req.centerU) < kMaxAbsPos && std::isfinite(req.pitchFactor)
                       && req.pitchFactor > 0.0f && std::isfinite(req.gain) && req.gain != 0.0f;
    if (!valid)
    {
        hasPrev_ = false; // nothing to continue from
        return;
    }

    const double p = std::clamp(static_cast<double>(req.pitchFactor), kMinPitch, kMaxPitch);
    const double t = req.centerU - 0.5 * n_ * p;
    const double start = hasPrev_ ? align(in, t, prevStart_ + hs_ * prevP_, p, prevP_) : t;

    const int64_t base = k * hs_;
    const int j0 = static_cast<int>(std::clamp<int64_t>(cursor_ - base, 0, n_)); // never write already-emitted slots
    const int inChannels = in.numChannels();
    const float g = req.gain;
    if (p > kSincThreshold)
    {
        // Round toward the more conservative cutoff for this ratio.
        const auto cutoff = std::min(kSincCutoffSteps, static_cast<int>(
            std::ceil((p - kSincThreshold) * kSincCutoffSteps / (kMaxPitch - kSincThreshold))));
        const float* phases = sincTable_ + cutoff * kSincRow;
        for (int j = j0; j < n_; ++j)
        {
            const double pos = start + j * p;
            const double basePos = std::floor(pos);
            const auto phase = static_cast<int>((pos - basePos) * kSincPhases + 0.5);
            const float* weights = phases + phase * kSincTaps;
            const int64_t first = static_cast<int64_t>(basePos) - kSincRadius + 1;
            const float gain = g * window_[static_cast<size_t>(j)];
            const auto idx = static_cast<uint64_t>(base + j) & accMask_;
            for (int c = 0; c < numChannels_; ++c)
            {
                const int ic = std::min(c, inChannels - 1);
                float sample = 0.0f;
                for (int tap = 0; tap < kSincTaps; ++tap)
                    sample += weights[tap] * in.sample(ic, first + tap);
                acc_[static_cast<size_t>(c)][idx] += gain * sample;
            }
        }
        maxRead_ = std::max(maxRead_, static_cast<int64_t>(std::floor(start + (n_ - 1) * p)) + kSincRadius);
    }
    else
    {
        const bool integral = p == 1.0 && start == std::floor(start);
        for (int c = 0; c < numChannels_; ++c)
        {
            const int ic = std::min(c, inChannels - 1);
            float* acc = acc_[static_cast<size_t>(c)].data();
            if (integral)
            {
                const auto s = static_cast<int64_t>(start);
                for (int j = j0; j < n_; ++j)
                    acc[static_cast<uint64_t>(base + j) & accMask_] +=
                        g * window_[static_cast<size_t>(j)] * in.sample(ic, s + j);
            }
            else
            {
                for (int j = j0; j < n_; ++j)
                    acc[static_cast<uint64_t>(base + j) & accMask_] +=
                        g * window_[static_cast<size_t>(j)] * in.readInterp(ic, start + j * p);
            }
        }
        noteRead(start + (n_ - 1) * p);
    }

    prevStart_ = start;
    prevP_ = p;
    hasPrev_ = true;
}

bool GrainEngine::hasOnset(const RingBuffer& in, double q, double prevP) const noexcept
{
    const int half = n_ / 2;
    const int bins = std::min(kOnsetBins, half);
    // Mean square over [first, first + count); negative indices are what the previous grain played before the overlap.
    auto meanSq = [&](int first, int count) {
        double e = 0.0;
        for (int j = first; j < first + count; ++j)
        {
            const float v = j < 0 ? in.readInterpMono(q + j * prevP) : cont_[static_cast<size_t>(j)];
            e += static_cast<double>(v) * v;
        }
        return e / count;
    };

    // The overlap is split into contiguous bins that cover it exactly; the first is compared with the equally
    // long interval just before it.
    double before = meanSq(-(half / bins), half / bins);
    for (int i = 0; i < bins; ++i)
    {
        const int first = i * half / bins;
        const double cur = meanSq(first, (i + 1) * half / bins - first);
        if (cur >= kOnsetFloorMeanSq && cur >= kOnsetRatio * before)
            return true;
        before = cur;
    }
    return false;
}
double GrainEngine::estimatePeriod(const RingBuffer& in, double t) noexcept
{
    if (periodMaxLag_ <= periodMinLag_)
        return 0.0;

    const int count = periodCount_;
    const auto base = static_cast<int64_t>(std::floor(t));
    const int64_t last = base + static_cast<int64_t>(count - 1) * periodStep_;
    if (last >= in.writePos() || in.writePos() - base > in.capacity())
        return 0.0; // some of the analysis window is not (or no longer) available
    maxRead_ = std::max(maxRead_, last);

    periodEnergy_[0] = 0.0;
    for (int i = 0; i < count; ++i)
    {
        const float v = in.mono(base + static_cast<int64_t>(i) * periodStep_);
        periodIn_[static_cast<size_t>(i)] = v;
        periodEnergy_[static_cast<size_t>(i) + 1] = periodEnergy_[static_cast<size_t>(i)] + static_cast<double>(v) * v;
    }
    if (periodEnergy_[static_cast<size_t>(count)] / count < kSilentMeanSq)
        return 0.0;

    // Normalized over the valid overlap of the two shifted copies.
    for (int lag = periodMinLag_ - 1; lag <= periodMaxLag_ + 1; ++lag)
    {
        const int len = count - lag;
        double xy = 0.0;
        for (int i = 0; i < len; ++i)
            xy += static_cast<double>(periodIn_[static_cast<size_t>(i)]) * periodIn_[static_cast<size_t>(i + lag)];
        const double xx = periodEnergy_[static_cast<size_t>(len)];
        const double yy = periodEnergy_[static_cast<size_t>(count)] - periodEnergy_[static_cast<size_t>(lag)];
        periodCorr_[static_cast<size_t>(lag)] = (xx > 0.0 && yy > 0.0) ? xy / std::sqrt(xx * yy) : 0.0;
    }

    double best = 0.0;
    for (int lag = periodMinLag_; lag <= periodMaxLag_; ++lag)
        best = std::max(best, periodCorr_[static_cast<size_t>(lag)]);
    if (best < kPeriodMinCorr)
        return 0.0;

    for (int lag = periodMinLag_; lag <= periodMaxLag_; ++lag)
    {
        const double c = periodCorr_[static_cast<size_t>(lag)];
        const double l = periodCorr_[static_cast<size_t>(lag - 1)];
        const double h = periodCorr_[static_cast<size_t>(lag + 1)];
        if (c >= kPeriodMinCorr && c >= kPeriodBestFraction * best && c > l && c >= h)
        {
            const double den = l - 2.0 * c + h;
            const double delta = den < 0.0 ? std::clamp(0.5 * (l - h) / den, -0.5, 0.5) : 0.0;
            return (lag + delta) * periodStep_;
        }
    }
    return 0.0;
}

double GrainEngine::align(const RingBuffer& in, double t, double q, double p, double prevP) noexcept
{
    const int half = n_ / 2;

    // The previous grain's own samples over the overlap, read at its rate.
    double fullEnergy = 0.0;
    for (int j = 0; j < half; ++j)
    {
        const float v = in.readInterpMono(q + j * prevP);
        cont_[static_cast<size_t>(j)] = v;
        fullEnergy += static_cast<double>(v) * v;
    }
    noteRead(q + (half - 1) * prevP);
    if (fullEnergy / half < kSilentMeanSq)
        return t;

    // An attack the previous grain already plays must not be started again: keep the grain where it continues.
    if (hasOnset(in, q, prevP))
    {
        const double delta = std::round(q - t);
        if (std::abs(delta) <= r_)
            return t + delta;
    }

    // Correlate over about two periods centred on the overlap; the whole overlap when the period is unclear.
    int first = 0, count = half;
    const double period = estimatePeriod(in, t);
    if (period > 0.0)
    {
        const auto want = static_cast<int>(std::lround(2.0 * period / p));
        count = std::clamp(want, std::min(corrMinLen_, half), half);
        first = (half - count) / 2;
    }
    double contEnergy = 0.0, contEnergyCoarse = 0.0;
    for (int j = first; j < first + count; ++j)
    {
        const double v = cont_[static_cast<size_t>(j)];
        contEnergy += v * v;
        if ((j - first) % kCoarseStride == 0)
            contEnergyCoarse += v * v;
    }
    if (contEnergy / count < kSilentMeanSq)
    {
        first = 0;
        count = half;
        contEnergy = fullEnergy;
        contEnergyCoarse = 0.0;
        for (int j = 0; j < half; j += kCoarseStride)
            contEnergyCoarse += static_cast<double>(cont_[static_cast<size_t>(j)]) * cont_[static_cast<size_t>(j)];
    }

    // Mono input covering every candidate t + d + j*p, d in [-R, R], plus Catmull-Rom neighbours.
    const double fl = std::floor(t);
    const int64_t b0 = static_cast<int64_t>(fl) - r_ - 1;
    const int len = std::min(static_cast<int>(region_.size()), 2 * r_ + 4 + static_cast<int>(std::ceil((half - 1) * p)));
    for (int i = 0; i < len; ++i)
        region_[static_cast<size_t>(i)] = in.mono(b0 + i);
    maxRead_ = std::max(maxRead_, b0 + len - 1);

    // Interpolation taps per j, relative to d = -R (fractional part is independent of the integer shift).
    const double rel0 = (t - fl) + 1.0;
    const bool integral = p == 1.0 && t == fl;
    for (int j = 0; j < half; ++j)
    {
        const double rel = rel0 + j * p;
        const double ri = std::floor(rel);
        tapIndex_[static_cast<size_t>(j)] = static_cast<int>(ri) - 1;
        const auto f = static_cast<float>(rel - ri);
        float* w = &tapWeights_[static_cast<size_t>(4 * j)];
        w[0] = f * (-0.5f + f * (1.0f - 0.5f * f));
        w[1] = 1.0f + f * f * (-2.5f + 1.5f * f);
        w[2] = f * (0.5f + f * (2.0f - 1.5f * f));
        w[3] = f * f * (-0.5f + 0.5f * f);
    }

    auto score = [&](int delta, int stride) {
        const int off = delta + r_;
        double xy = 0.0, xx = 0.0;
        for (int j = first; j < first + count; j += stride)
        {
            const float* x = &region_[static_cast<size_t>(tapIndex_[static_cast<size_t>(j)] + off)];
            float a;
            if (integral)
                a = x[1];
            else
            {
                const float* w = &tapWeights_[static_cast<size_t>(4 * j)];
                a = w[0] * x[0] + w[1] * x[1] + w[2] * x[2] + w[3] * x[3];
            }
            xy += static_cast<double>(a) * cont_[static_cast<size_t>(j)];
            xx += static_cast<double>(a) * a;
        }
        const double den = xx * (stride == 1 ? contEnergy : contEnergyCoarse);
        return den > 0.0 ? xy / std::sqrt(den) : 0.0;
    };

    // Candidates visited in order of increasing |delta|, so ties keep the smaller shift.
    int best = 0;
    double bestScore = score(0, kCoarseStride);
    for (int m = kCoarseStep; m <= r_; m += kCoarseStep)
        for (int d : { -m, m })
        {
            const double s = score(d, kCoarseStride);
            if (s > bestScore + kTieEps)
            {
                bestScore = s;
                best = d;
            }
        }

    const int lo = std::max(-r_, best - kCoarseStep), hi = std::min(r_, best + kCoarseStep);
    int fine = best;
    double fineScore = score(best, 1);
    for (int m = 1; m <= kCoarseStep; ++m)
        for (int d : { best - m, best + m })
        {
            if (d < lo || d > hi)
                continue;
            const double s = score(d, 1);
            const bool tie = std::abs(s - fineScore) <= kTieEps;
            if ((s > fineScore && !tie) || (tie && std::abs(d) < std::abs(fine)))
            {
                fineScore = std::max(s, fineScore);
                fine = d;
            }
        }
    return t + fine;
}
} // namespace dbl
