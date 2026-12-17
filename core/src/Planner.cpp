#include "double/Planner.h"

#include "double/Random.h"

#include <algorithm>
#include <cmath>

namespace dbl
{
void Planner::prepare(double sampleRate)
{
    sampleRate_ = sampleRate;
    shift_.reserve(kMaxCurvePoints);
    cents_.reserve(kMaxCurvePoints);
    gain_.reserve(kMaxCurvePoints);
    seedChanges_.reserve(kMaxCurvePoints);
    reset(0);
}

void Planner::reset(int64_t startAbs)
{
    shift_.clear();
    cents_.clear();
    gain_.clear();
    committed_ = static_cast<double>(startAbs);
    lastBoundary_ = committed_;
    lastSilenceStart_ = committed_;
    phrase_ = 0.0;
    sign_ = 1.0;
    clampCount_ = 0;
    initialWanderSeed_ = params_.seed;
    seedChanges_.clear();
    latchOnParams_ = true;
}

void Planner::setParams(const PlannerParams& p) noexcept
{
    params_ = p;
    if (latchOnParams_)
        initialWanderSeed_ = p.seed;
}

void Planner::setCommitted(int64_t pos) noexcept
{
    if (static_cast<double>(pos) > committed_)
        latchOnParams_ = false;
    committed_ = std::max(committed_, static_cast<double>(pos));
}

void Planner::onEvent(const SegEvent& e, double requestedSign) noexcept
{
    const double pos = static_cast<double>(e.pos);
    const double rampMax = kRampMaxMs * sampleRate_ / 1000.0;
    latchOnParams_ = false;
    switch (e.type)
    {
        case EventType::SilenceEnd:
        {
            // the new wander seed takes over inside the silence, never inside the committed region
            const uint64_t lastSeed = seedChanges_.empty() ? initialWanderSeed_ : seedChanges_.back().seed;
            if (params_.seed != lastSeed)
            {
                if (seedChanges_.size() == kMaxCurvePoints)
                {
                    initialWanderSeed_ = seedChanges_.front().seed;
                    seedChanges_.erase(seedChanges_.begin());
                }
                seedChanges_.push_back({ std::max(std::min(lastSilenceStart_, pos), committed_), params_.seed });
            }
            phrase_ = randSigned(params_.seed, e.frameIndex, 1);
            sign_ = phrase_ >= 0.0 ? 1.0 : -1.0;
            if (requestedSign > 0.0 || requestedSign < 0.0)
                sign_ = requestedSign > 0.0 ? 1.0 : -1.0;
            const double rampStart = std::max(pos - rampMax, lastSilenceStart_);
            // after a short silence the shift may not have returned to zero; if an opposite-sign target of at least
            // Dmin cannot be reached by the phrase start, keep the previous sign instead of crossing zero mid-syllable
            const double locked = lockedSignAt(pos);
            if (locked != 0.0)
                sign_ = locked;
            boundary(pos, rampStart, kSilenceSlope, e.frameIndex);
            break;
        }
        case EventType::Onset:
        {
            const double guard = std::min(kOnsetGuardMs * sampleRate_ / 1000.0, (pos - lastBoundary_) / 3.0);
            boundary(pos, std::max(pos - rampMax, lastBoundary_ + guard), static_cast<double>(params_.stretchLimit), e.frameIndex);
            break;
        }
        case EventType::SilenceStart:
            silenceStart(pos);
            break;
    }
}

double Planner::lockedSignAt(double pos) const noexcept
{
    const double rampMax = kRampMaxMs * sampleRate_ / 1000.0;
    const double start = std::max(std::max(pos - rampMax, lastSilenceStart_), committed_);
    const double s0 = shift_.eval(start);
    const double reach = kSilenceSlope * std::max(0.0, pos - start);
    if (s0 != 0.0 && std::abs(s0) + minOffsetSamples() > reach)
        return s0 > 0.0 ? 1.0 : -1.0;
    return 0.0;
}

double Planner::target(int64_t frame) const noexcept
{
    // the sign is fixed per phrase and the magnitude stays in [Dmin, Dmax]: the shift never crosses zero mid-phrase
    const double dmax = static_cast<double>(std::min(params_.timingMs, kMaxTimingMs)) * sampleRate_ / 1000.0;
    const double dmin = minOffsetSamples();
    const double v = params_.variation;
    const double r = 0.5 * static_cast<double>(randSigned(params_.seed, frame, 2)) + 0.5;
    const double mix = std::clamp((1.0 - v) * std::abs(phrase_) + v * r, 0.0, 1.0);
    return sign_ * (dmin + (dmax - dmin) * mix);
}

double Planner::minOffsetSamples() const noexcept
{
    const float timing = std::min(params_.timingMs, kMaxTimingMs);
    return static_cast<double>(std::max(0.f, std::min(params_.minOffsetMs, timing))) * sampleRate_ / 1000.0;
}

double Planner::wander(double u) const noexcept
{
    const double x = u / (kWanderKnotMs * sampleRate_ / 1000.0);
    const double k = std::floor(x);
    const double t = x - k;
    const auto ki = static_cast<int64_t>(k);
    const auto next = std::upper_bound(seedChanges_.begin(), seedChanges_.end(), u,
                                       [](double pos, const SeedChange& change) { return pos < change.pos; });
    const uint64_t seed = next == seedChanges_.begin() ? initialWanderSeed_ : (next - 1)->seed;
    const double p0 = randSigned(seed, ki - 1, 5), p1 = randSigned(seed, ki, 5), p2 = randSigned(seed, ki + 1, 5),
                 p3 = randSigned(seed, ki + 2, 5);
    const double w = 0.5 * (2.0 * p1 + (p2 - p0) * t + (2.0 * p0 - 5.0 * p1 + 4.0 * p2 - p3) * t * t
                            + (3.0 * (p1 - p2) + p3 - p0) * t * t * t);
    return std::clamp(w, -1.0, 1.0);
}

void Planner::boundary(double b, double rampStart, double slope, int64_t frame) noexcept
{
    double start = rampStart;
    if (committed_ > start)
    {
        ++clampCount_;
        start = committed_;
    }

    // committed past the boundary: the shift there is frozen, leave it as is.
    // A committed clamp shrinks the reach (down to 0), so the target may be missed at this boundary; the shift then
    // keeps moving toward the phrase sign at the slope limit on the following boundaries and, once it reaches
    // Dmin with the phrase sign, stays there (consecutive targets share the sign and are all >= Dmin).
    if (start <= b)
    {
        const double s0 = shift_.eval(start);
        const double reach = slope * (b - start);
        const double t = std::clamp(target(frame), s0 - reach, s0 + reach);
        shift_.truncateFrom(start);
        shift_.add(start, s0);
        shift_.add(b, t);
    }

    transition(cents_, b, static_cast<double>(params_.pitchVarCents * randSigned(params_.seed, frame, 3)));
    transition(gain_, b, static_cast<double>(params_.volumeVarDb * randSigned(params_.seed, frame, 4)));
    lastBoundary_ = b;
}

void Planner::transition(Curve& c, double b, double value) noexcept
{
    const double start = std::max(b, committed_);
    const double end = b + kTransitionMs * sampleRate_ / 1000.0;
    if (end <= start)
        return;
    const double v0 = c.eval(start);
    c.truncateFrom(start);
    c.add(start, v0);
    c.add(end, value);
}

void Planner::silenceStart(double s) noexcept
{
    double start = s;
    if (committed_ > start)
    {
        ++clampCount_;
        start = committed_;
    }
    const double s0 = shift_.eval(start);
    shift_.truncateFrom(start);
    shift_.add(start, s0);
    shift_.add(start + std::abs(s0) / kSilenceSlope, 0.0);
    returnToZero(cents_, s);
    returnToZero(gain_, s);
    lastSilenceStart_ = s;
}

void Planner::returnToZero(Curve& c, double s) noexcept
{
    const double start = std::max(s, committed_);
    const double v0 = c.eval(start);
    c.truncateFrom(start);
    c.add(start, v0);
    c.add(start + kTransitionMs * sampleRate_ / 1000.0, 0.0);
}

double Planner::shiftAt(double u) const noexcept
{
    return shift_.eval(u);
}

float Planner::centsAt(double u) const noexcept
{
    const double var = static_cast<double>(params_.pitchVarCents);
    const double x = 0.4 * cents_.eval(u) / std::max(var, 1e-9) + 0.6 * wander(u);
    return static_cast<float>(var * std::clamp(x, -1.0, 1.0));
}

float Planner::gainDbAt(double u) const noexcept
{
    return static_cast<float>(gain_.eval(u));
}

void Planner::discardBefore(int64_t pos) noexcept
{
    const double u = static_cast<double>(pos);
    shift_.discardBefore(u);
    cents_.discardBefore(u);
    gain_.discardBefore(u);
    const auto next = std::find_if(seedChanges_.begin(), seedChanges_.end(), [u](const SeedChange& c) { return c.pos > u; });
    if (next != seedChanges_.begin())
    {
        initialWanderSeed_ = (next - 1)->seed;
        seedChanges_.erase(seedChanges_.begin(), next);
    }
}

int Planner::commitClampCount() const noexcept
{
    return clampCount_;
}
} // namespace dbl
