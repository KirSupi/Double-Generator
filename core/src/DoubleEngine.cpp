#include "double/DoubleEngine.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace dbl
{
namespace
{
constexpr int kShiftIterations = 4;
constexpr int64_t kDiscardInterval = 1024; // multiple of kChunk
constexpr size_t kFrameCapacity = 64;
constexpr size_t kEventCapacity = 16;
constexpr float kDualTimingMs = 30.0f;          // cap of each Dual voice's timing target
constexpr uint64_t kSecondarySeedXor = 0x9e3779b9ull;
constexpr double kVoiceGainDb = -6.0;
constexpr float kMuteDb = -60.0f;

int64_t floorDiv(int64_t a, int64_t b) noexcept
{
    const int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

float dbToGain(float db) noexcept
{
    return std::isfinite(db) ? std::pow(10.0f, db / 20.0f) : 1.0f;
}

float finiteOr(float v, float fallback) noexcept
{
    return std::isfinite(v) ? v : fallback;
}

float trackCents(float cents) noexcept
{
    return std::clamp(finiteOr(cents, 0.0f), -2500.0f, 2500.0f);
}

float trackGain(float db, bool mute = false) noexcept
{
    return mute || db <= kMuteDb ? 0.0f : dbToGain(db);
}

float signedPan(float pan, float fallback) noexcept
{
    return std::clamp(finiteOr(pan, fallback), -100.0f, 100.0f);
}

float balance(float pan) noexcept
{
    if (pan <= 0.0f)
        return 1.0f;
    if (pan >= 100.0f)
        return 0.0f;
    return static_cast<float>(std::cos(pan * (std::numbers::pi / 200.0)));
}

float wetPan(float pan) noexcept
{
    return static_cast<float>(std::sin((100.0 - pan) * (std::numbers::pi / 400.0)));
}
} // namespace

void DoubleEngine::Ramp::latch(float v) noexcept
{
    current = target = from = to = v;
    step = 0.0f;
}

void DoubleEngine::Ramp::begin(float newTarget, int rampSamples, int64_t span) noexcept
{
    if (newTarget != target)
    {
        target = newTarget;
        step = (target - current) / static_cast<float>(rampSamples);
    }
    float t = current + step * static_cast<float>(span);
    if ((step >= 0.0f && t >= target) || (step < 0.0f && t <= target))
        t = target;
    from = current;
    to = t;
}

void DoubleEngine::prepare(double sampleRate, int numChannels, int /*maxBlockSize: processing runs on kChunk spans*/)
{
    sampleRate_ = sampleRate;
    numChannels_ = std::max(1, numChannels);
    latency_ = static_cast<int>(std::lround(0.4 * sampleRate));

    analyzer_.prepare(sampleRate);
    segmenter_.prepare(sampleRate, analyzer_.hop());
    planner_.prepare(sampleRate);
    planner2_.prepare(sampleRate);
    grain_.prepare(sampleRate, numChannels_);
    grain2_.prepare(sampleRate, numChannels_);
    dryGrain_.prepare(sampleRate, numChannels_);
    source_.engine = this;
    source_.planner = &planner_;
    source2_.engine = this;
    source2_.planner = &planner2_;
    drySource_.engine = this;

    gainRampSamples_ = std::max(1, static_cast<int>(std::lround(kGainRampMs * sampleRate / 1000.0)));

    // History needed behind the write position: latency, the largest time shift (Planner clamps |shift| to
    // kMaxTimingMs), the furthest grain read at any pitch, and one FFT frame.
    const auto maxShift = static_cast<int>(std::ceil(static_cast<double>(Planner::kMaxTimingMs) * sampleRate / 1000.0));
    ring_.prepare(numChannels_, latency_ + maxShift + grain_.inputHistory() + analyzer_.fftSize() + kChunk);

    frames_.reserve(kFrameCapacity);
    events_.reserve(kEventCapacity);
    in_.assign(static_cast<size_t>(numChannels_), std::vector<float>(kChunk, 0.0f));
    out_.assign(static_cast<size_t>(numChannels_), std::vector<float>(kChunk, 0.0f));
    out2_.assign(static_cast<size_t>(numChannels_), std::vector<float>(kChunk, 0.0f));
    pitchedDry_.assign(static_cast<size_t>(numChannels_), std::vector<float>(kChunk, 0.0f));
    outPtrs_.assign(static_cast<size_t>(numChannels_), nullptr);
    out2Ptrs_.assign(static_cast<size_t>(numChannels_), nullptr);
    inPtrs_.assign(static_cast<size_t>(numChannels_), nullptr);
    pitchedDryPtrs_.resize(static_cast<size_t>(numChannels_));
    for (int c = 0; c < numChannels_; ++c)
        pitchedDryPtrs_[static_cast<size_t>(c)] = pitchedDry_[static_cast<size_t>(c)].data();

    reset(0);
}

int DoubleEngine::latencySamples() const noexcept
{
    return latency_;
}

int DoubleEngine::grainSize() const noexcept
{
    return grain_.grainSize();
}

void DoubleEngine::reset(int64_t startAbs)
{
    ring_.reset(startAbs);
    analyzer_.reset(startAbs);
    segmenter_.reset();
    planner_.reset(startAbs);
    planner2_.reset(startAbs);
    grain_.reset(startAbs);
    grain2_.reset(startAbs);
    dryGrain_.reset(startAbs);
    drySource_.cents = 0.0f;
    dryPitchLevel_ = dryPitchStep_ = 0;

    latchPending_ = true; // the next process() takes the parameters it is given, whatever the transport position
    chunkStart_ = chunkEnd_ = startAbs;
    nextPos_ = startAbs;
    boundaries_ = 0;

    columns_ = {};
    segments_ = {};
    resetColumn();
}

void DoubleEngine::setParams(const EngineParams& p) noexcept
{
    pending_ = p;
}

void DoubleEngine::process(float* const* channels, int numChannels, int numSamples) noexcept
{
    if (numChannels_ == 0)
        return;
    segmenter_.setParams(pending_.seg);
    PlannerParams primary = pending_.plan;
    PlannerParams secondary = primary;
    secondary.timingMs = std::min(primary.timingMs, kDualTimingMs);
    secondary.seed = primary.seed ^ kSecondarySeedXor;
    if (pending_.dual)
        primary.timingMs = secondary.timingMs;
    planner_.setParams(primary);
    planner2_.setParams(secondary);
    updateTargets();
    if (channels == nullptr || numChannels <= 0 || numSamples <= 0)
        return;
    if (latchPending_)
    {
        for (int r = 0; r < kRamps; ++r)
            ramps_[r].latch(targets_[r]);
        for (int r = 0; r < kMixRamps; ++r)
            mixRamps_[r].latch(mixTargets_[r]);
        matrixActive_ = pending_.tracks;
        latchPending_ = false;
    }

    int offset = 0;
    while (offset < numSamples)
    {
        const int64_t gridEnd = (floorDiv(nextPos_, kChunk) + 1) * kChunk;
        const int n = static_cast<int>(std::min<int64_t>(numSamples - offset, gridEnd - nextPos_));
        processSpan(channels, numChannels, offset, n);
        offset += n;
    }
}

void DoubleEngine::updateTargets() noexcept
{
    const double k = std::pow(10.0, kVoiceGainDb / 20.0);
    const double pi4 = std::numbers::pi / 4.0;
    const float panL = std::clamp(finiteOr(pending_.panL, 100.0f), 0.0f, 100.0f);
    const float panR = pending_.panLink ? panL : std::clamp(finiteOr(pending_.panR, 100.0f), 0.0f, 100.0f);
    const double a = (1.0 - static_cast<double>(panL) / 100.0) * pi4;
    const double b = (1.0 + static_cast<double>(panR) / 100.0) * pi4;
    const float dryDb = std::isnan(pending_.dryGainDb) ? 0.0f : pending_.dryGainDb;

    targets_[kOut] = pending_.tracks ? trackGain(pending_.outputGainDb) : dbToGain(pending_.outputGainDb);
    targets_[kMode] = pending_.dual ? 1.0f : 0.0f;
    targets_[kDry] = trackGain(dryDb);
    targets_[kAL] = static_cast<float>(k * std::cos(a));
    targets_[kAR] = static_cast<float>(k * std::sin(a));
    targets_[kBL] = static_cast<float>(k * std::cos(b));
    targets_[kBR] = static_cast<float>(k * std::sin(b));

    if (!pending_.tracks)
    {
        mixTargets_ = legacyMix(false);
        return;
    }

    const float dryPan = signedPan(pending_.dryPan, 0.0f);
    const float pan1 = signedPan(pending_.pan1, -75.0f);
    const float pan2 = pending_.panLink ? -pan1 : signedPan(pending_.pan2, 75.0f);
    const auto silent = silencedTracks(pending_.dual, { pending_.muteDry, pending_.mute1, pending_.mute2 },
                                       { pending_.soloDry, pending_.solo1, pending_.solo2 });
    const float dry = trackGain(dryDb, silent[0]);
    const float voice1 = trackGain(pending_.gain1Db, silent[1]);
    const float voice2 = trackGain(pending_.gain2Db, silent[2]);
    mixTargets_ = { 0.0f, dry * balance(dryPan), dry * balance(-dryPan),
                    voice1 * wetPan(pan1), voice1 * wetPan(-pan1),
                    voice2 * wetPan(pan2), voice2 * wetPan(-pan2) };
}

DoubleEngine::Mix DoubleEngine::legacyMix(bool current) const noexcept
{
    const auto gain = [this, current](RampId id) { return current ? ramps_[id].current : targets_[id]; };
    const float mode = gain(kMode);
    const float dry = mode * gain(kDry);
    return { 1.0f - mode, dry, dry, mode * gain(kAL), mode * gain(kAR), mode * gain(kBL), mode * gain(kBR) };
}

void DoubleEngine::beginMixChunk(int64_t span) noexcept
{
    source_.cents = pending_.tracks ? trackCents(pending_.voice1Cents) : 0.0f;
    source2_.cents = pending_.tracks ? trackCents(pending_.voice2Cents) : 0.0f;
    const float dryCents = pending_.tracks ? trackCents(pending_.dryCents) : 0.0f;
    // Keep the previous pitch during the return fade so it fades to literal delayed dry.
    if (dryCents != 0.0f)
        drySource_.cents = dryCents;
    dryPitchStep_ = dryCents != 0.0f ? 1 : -1;

    if (pending_.tracks && !matrixActive_)
    {
        // Seed the matrix with the actual legacy mix, even if legacy mode or pan was mid-ramp.
        const auto previous = legacyMix(true);
        for (int r = 0; r < kMixRamps; ++r)
            mixRamps_[r].latch(previous[r]);
        matrixActive_ = true;
    }
    else if (!pending_.tracks && matrixActive_)
    {
        // Resume the exact legacy mix once both paths have reached the same routing.
        bool settled = dryPitchLevel_ == 0;
        for (int r = kMode; r < kRamps; ++r)
            settled &= ramps_[r].current == targets_[r];
        for (int r = 0; r < kMixRamps; ++r)
            settled &= mixRamps_[r].current == mixTargets_[r];
        matrixActive_ = !settled;
    }

    for (int r = 0; r < kRamps; ++r)
        ramps_[r].begin(targets_[r], gainRampSamples_, span);
    if (matrixActive_)
        for (int r = 0; r < kMixRamps; ++r)
            mixRamps_[r].begin(mixTargets_[r], gainRampSamples_, span);
}

// n samples, all inside one kChunk grid cell. Analysis, planning and commit run only when a cell completes, so the
// planner state seen by the grain engine changes at absolute positions regardless of the host block size.
void DoubleEngine::processSpan(float* const* channels, int hostChannels, int offset, int n) noexcept
{
    if (nextPos_ >= chunkEnd_)
    {
        chunkStart_ = nextPos_;
        chunkEnd_ = (floorDiv(nextPos_, kChunk) + 1) * kChunk;
        beginMixChunk(chunkEnd_ - chunkStart_);
    }

    for (int c = 0; c < numChannels_; ++c)
    {
        const float* src = channels[std::min(c, hostChannels - 1)] + offset;
        float* in = in_[static_cast<size_t>(c)].data();
        for (int i = 0; i < n; ++i)
            in[i] = std::isfinite(src[i]) ? src[i] : 0.0f;
        inPtrs_[static_cast<size_t>(c)] = in;
        outPtrs_[static_cast<size_t>(c)] = out_[static_cast<size_t>(c)].data();
        out2Ptrs_[static_cast<size_t>(c)] = out2_[static_cast<size_t>(c)].data();
    }
    ring_.push(inPtrs_.data(), n);
    grain_.render(ring_, nextPos_, n, outPtrs_.data(), source_);
    grain2_.render(ring_, nextPos_, n, out2Ptrs_.data(), source2_); // always running, so Dual can start at any time
    if (dryPitchLevel_ != 0 || dryPitchStep_ > 0)
        dryGrain_.render(ring_, nextPos_, n, pitchedDryPtrs_.data(), drySource_);

    // Read the sources at their output position before applying mix controls.
    // Legacy Single remains stereo wet-only; the matrix also allows dry plus a panned voice 1 in Tracks Single.
    const float span = static_cast<float>(chunkEnd_ - chunkStart_);
    const auto done = static_cast<float>(nextPos_ - chunkStart_);
    const int outCh = std::min(hostChannels, numChannels_);
    const bool fold = outCh == 1;
    const bool dualOn = ramps_[kMode].from != 0.0f || ramps_[kMode].to != 0.0f;
    const float invChannels = 1.0f / static_cast<float>(numChannels_);
    const int64_t dryBase = nextPos_ - latency_;
    const int rightChannel = std::min(1, numChannels_ - 1);
    for (int c = outCh; c < hostChannels; ++c)
        std::fill(channels[c] + offset, channels[c] + offset + n, 0.0f);
    for (int i = 0; i < n; ++i)
    {
        const float f = (done + static_cast<float>(i + 1)) / span;
        const float g = ramps_[kOut].at(f);
        const auto pos = dryBase + i;
        // Advance one sample at a time so the fade can end exactly inside a mixer chunk.
        dryPitchLevel_ = std::clamp(dryPitchLevel_ + dryPitchStep_, 0, gainRampSamples_);
        const auto readDry = [&](int c) {
            const float clean = ring_.sample(c, pos);
            if (dryPitchLevel_ == 0)
                return clean;
            const float pitched = pitchedDry_[static_cast<size_t>(c)][static_cast<size_t>(i)];
            const float dryBlend = static_cast<float>(dryPitchLevel_) / static_cast<float>(gainRampSamples_);
            return std::lerp(clean, pitched, dryBlend);
        };
        const float dryLeft = readDry(0), dryRight = readDry(rightChannel);
        float dryMono = numChannels_ == 1 ? dryLeft : dryLeft + dryRight;
        for (int c = 2; c < numChannels_; ++c)
            dryMono += readDry(c);
        float wetA = 0.0f, wetB = 0.0f;
        for (int c = 0; c < numChannels_; ++c)
        {
            wetA += out_[static_cast<size_t>(c)][static_cast<size_t>(i)];
            wetB += out2_[static_cast<size_t>(c)][static_cast<size_t>(i)];
        }
        wetA *= invChannels;
        wetB *= invChannels;
        const std::array sources { dryMono * invChannels, wetA, wetB };
        for (size_t s = 0; s < sources.size(); ++s)
        {
            sourceMin_[s] = std::min(sourceMin_[s], sources[s]);
            sourceMax_[s] = std::max(sourceMax_[s], sources[s]);
        }

        if (matrixActive_)
        {
            const float stereoVoice1 = mixRamps_[kStereoVoice1].at(f);
            const float dryL = mixRamps_[kDryLeft].at(f), dryR = mixRamps_[kDryRight].at(f);
            const float panLeft = wetA * mixRamps_[kVoice1Left].at(f) + wetB * mixRamps_[kVoice2Left].at(f);
            const float panRight = wetA * mixRamps_[kVoice1Right].at(f) + wetB * mixRamps_[kVoice2Right].at(f);
            const float left = dryL * dryLeft + panLeft, right = dryR * dryRight + panRight;
            for (int c = 0; c < outCh; ++c)
            {
                float mix = left;
                if (fold)
                    mix = 0.5f * (left + right);
                else if (c == 1)
                    mix = right;
                else if (c > 1)
                    mix = 0.5f * (dryL + dryR) * readDry(c) + 0.5f * (panLeft + panRight);
                const float v = g * (stereoVoice1 * out_[static_cast<size_t>(c)][static_cast<size_t>(i)] + mix);
                channels[c][offset + i] = std::isfinite(v) ? v : 0.0f;
            }
            continue;
        }

        float mode = 0.0f, dry = 0.0f, panLeft = 0.0f, panRight = 0.0f, dualL = 0.0f, dualR = 0.0f;
        if (dualOn)
        {
            mode = ramps_[kMode].at(f);
            dry = ramps_[kDry].at(f);
            panLeft = wetA * ramps_[kAL].at(f) + wetB * ramps_[kBL].at(f);
            panRight = wetA * ramps_[kAR].at(f) + wetB * ramps_[kBR].at(f);
            dualL = dry * dryLeft + panLeft;
            dualR = dry * dryRight + panRight;
        }
        for (int c = 0; c < outCh; ++c)
        {
            const float single = out_[static_cast<size_t>(c)][static_cast<size_t>(i)];
            float v = single;
            if (dualOn)
            {
                float dual = 0.5f * (dualL + dualR);
                if (!fold)
                    dual = c == 0 ? dualL : c == 1 ? dualR : dry * ring_.sample(c, dryBase + i) + 0.5f * (panLeft + panRight);
                v = (1.0f - mode) * single + mode * dual;
            }
            v *= g;
            channels[c][offset + i] = std::isfinite(v) ? v : 0.0f;
        }
    }

    // telemetry: mono (channel mean) of what the host passed in and gets back
    const int monoChannels = std::min(hostChannels, numChannels_);
    const auto monoCount = static_cast<float>(monoChannels);
    for (int i = 0; i < n; ++i)
    {
        float x = 0.0f, y = 0.0f;
        for (int c = 0; c < monoChannels; ++c)
        {
            x += in_[static_cast<size_t>(c)][static_cast<size_t>(i)];
            y += channels[c][offset + i];
        }
        x /= monoCount;
        y /= monoCount;
        colInMin_ = std::min(colInMin_, x);
        colInMax_ = std::max(colInMax_, x);
        colOutMin_ = std::min(colOutMin_, y);
        colOutMax_ = std::max(colOutMax_, y);
    }

    nextPos_ += n;
    if (nextPos_ < chunkEnd_)
        return;

    for (Ramp& r : ramps_)
        r.end();
    if (matrixActive_)
        for (Ramp& r : mixRamps_)
            r.end();
    const int64_t read1 = grain_.maxInputPosRead(), read2 = grain2_.maxInputPosRead();
    if (pending_.dual)
    {
        const int64_t both = std::max(read1, read2) + 1;
        planner_.setCommitted(both);
        planner2_.setCommitted(both);
    }
    else
    {
        planner_.setCommitted(read1 + 1); // Single never waits for the secondary voice
        planner2_.setCommitted(read2 + 1);
    }
    analyze();
    if (floorDiv(nextPos_, kTelemetryColumn) * kTelemetryColumn == nextPos_)
        completeColumn();

    if (nextPos_ % kDiscardInterval == 0)
    {
        const int64_t before = nextPos_ - 2 * static_cast<int64_t>(latency_);
        if (read1 != std::numeric_limits<int64_t>::min())
            planner_.discardBefore(std::min(before, read1 - grain_.grainSize()));
        if (read2 != std::numeric_limits<int64_t>::min())
            planner2_.discardBefore(std::min(before, read2 - grain2_.grainSize()));
    }
}
void DoubleEngine::analyze() noexcept
{
    frames_.clear();
    analyzer_.process(ring_, frames_);
    for (const FrameFeatures& f : frames_)
    {
        events_.clear();
        segmenter_.push(f, events_);
        for (const SegEvent& e : events_)
        {
            if (e.type != EventType::SilenceStart)
                ++boundaries_;
            // Dual: a secondary that must keep its sign after a short gap pulls the primary to the other side
            // (the primary's own lock still wins); Single never looks at the secondary
            const bool pull = pending_.dual && e.type == EventType::SilenceEnd;
            planner_.onEvent(e, pull ? -planner2_.lockedSignAt(static_cast<double>(e.pos)) : 0.0);
            planner2_.onEvent(e, -planner_.phraseSign());
            segments_.push({ e.pos, e.type });
        }
    }
}

int64_t DoubleEngine::nextPos() const noexcept
{
    return nextPos_;
}

uint32_t DoubleEngine::boundaryCount() const noexcept
{
    return boundaries_;
}

int DoubleEngine::plannerCommitClampCount() const noexcept
{
    return planner_.commitClampCount();
}

int DoubleEngine::drainColumns(TelemetryColumn* out, int max) noexcept
{
    return columns_.drain(out, max);
}

int DoubleEngine::drainSegments(TelemetrySegment* out, int max) noexcept
{
    return segments_.drain(out, max);
}

template <class T>
void DoubleEngine::Pending<T>::push(const T& v) noexcept
{
    items[static_cast<size_t>((first + count) % kTelemetryPending)] = v;
    if (count < kTelemetryPending)
        ++count;
    else
        first = (first + 1) % kTelemetryPending;
}

template <class T>
int DoubleEngine::Pending<T>::drain(T* out, int max) noexcept
{
    const int n = out != nullptr ? std::clamp(max, 0, count) : 0;
    for (int i = 0; i < n; ++i)
        out[i] = items[static_cast<size_t>((first + i) % kTelemetryPending)];
    first = (first + n) % kTelemetryPending;
    count -= n;
    return n;
}

void DoubleEngine::resetColumn() noexcept
{
    colInMin_ = colOutMin_ = std::numeric_limits<float>::infinity();
    colInMax_ = colOutMax_ = -std::numeric_limits<float>::infinity();
    sourceMin_.fill(colInMin_);
    sourceMax_.fill(colInMax_);
}

// Runs at the chunk end that closes column c, after this chunk's planner update.
void DoubleEngine::completeColumn() noexcept
{
    const int64_t c = floorDiv(nextPos_, kTelemetryColumn) - 1;
    const auto start = static_cast<double>(c * kTelemetryColumn);
    const double centre = start + kTelemetryColumn / 2;
    const double u = inputPosAt(centre, planner_);
    const double rate = (inputPosAt(start + kTelemetryColumn, planner_) - inputPosAt(start, planner_)) / kTelemetryColumn;

    TelemetryColumn col {};
    col.index = c;
    col.inMin = colInMin_;
    col.inMax = colInMax_;
    col.outMin = colOutMin_;
    col.outMax = colOutMax_;
    col.shiftMs = static_cast<float>(planner_.shiftAt(u) * 1000.0 / sampleRate_);
    col.rate = static_cast<float>(rate);
    col.cents = planner_.centsAt(u) + source_.cents;
    col.gainDb = planner_.gainDbAt(u);
    col.dryMin = sourceMin_[0];
    col.dryMax = sourceMax_[0];
    col.voice1Min = sourceMin_[1];
    col.voice1Max = sourceMax_[1];
    col.voice2Min = sourceMin_[2];
    col.voice2Max = sourceMax_[2];
    col.shift2Ms = static_cast<float>(planner2_.shiftAt(inputPosAt(centre, planner2_)) * 1000.0 / sampleRate_);
    columns_.push(col);
    resetColumn();
}

double DoubleEngine::inputPosAt(double t, const Planner& planner) const noexcept
{
    const double base = t - static_cast<double>(latency_);
    double u = base;
    for (int i = 0; i < kShiftIterations; ++i)
        u = base - planner.shiftAt(u);
    return u;
}

GrainRequest DoubleEngine::Source::grainFor(int64_t k)
{
    const DoubleEngine& e = *engine;
    const auto center = static_cast<double>(k * e.grain_.hopSize() + e.grain_.grainSize() / 2);
    if (planner == nullptr)
        return { center - e.latency_, static_cast<float>(std::exp2(static_cast<double>(cents) / 1200.0)), 1.0f };

    const Planner& plan = *planner;
    const double u = e.inputPosAt(center, plan);
    const auto p = static_cast<float>(std::exp2((static_cast<double>(plan.centsAt(u)) + cents) / 1200.0));
    const auto g = static_cast<float>(std::pow(10.0, static_cast<double>(plan.gainDbAt(u)) / 20.0));
    return { u, p, g };
}
} // namespace dbl
