#include "PluginProcessor.h"

#include "PluginEditor.h"

#include <algorithm>
#include <cstdlib>

namespace
{
namespace ids = dbl::plugin::ids;

constexpr const char* kPresetNameId = "presetName"; // property of the saved state
constexpr const char* kLegacyRoutingId = "legacyRouting";

void seedTracksMixer(const dbl::EngineParams& legacy, auto&& set)
{
    set(ids::dryPan, 0.f);
    set(ids::muteDry, legacy.dual ? 0.f : 1.f);
    set(ids::mute1, 0.f);
    set(ids::pan1, legacy.dual ? -legacy.panL : 0.f);
    set(ids::gain1, legacy.dual ? -6.f : 0.f);
    if (legacy.dual)
    {
        set(ids::pan2, legacy.panLink ? legacy.panL : legacy.panR);
        set(ids::gain2, -6.f);
        set(ids::mute2, 0.f);
    }
}
} // namespace

DoubleGeneratorProcessor::DoubleGeneratorProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "PARAMETERS", dbl::plugin::createParameterLayout()),
      presets(*this),
      params(apvts)
{
}

dbl::EngineParams DoubleGeneratorProcessor::readEngineParams() const noexcept
{
    // Acquire the mode before reading the parameters seeded by enableTracksMixer().
    const bool legacy = usesLegacyRouting();
    auto engineParams = dbl::plugin::readParams(params);
    engineParams.tracks = !legacy;
    return engineParams;
}

void DoubleGeneratorProcessor::enableTracksMixer()
{
    if (!usesLegacyRouting())
        return;

    seedTracksMixer(dbl::plugin::readParams(params), [this](const char* id, float value)
    {
        auto* param = apvts.getParameter(id);
        const auto normalised = param->convertTo0to1(value);
        if (param->getValue() != normalised)
            param->setValueNotifyingHost(normalised);
    });
    legacyRouting.store(false, std::memory_order_release);
}

void DoubleGeneratorProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    numEngineChannels = juce::jlimit(1, kMaxChannels, getMainBusNumOutputChannels());
    const auto engineParams = readEngineParams();
    for (auto& e : engines)
    {
        e.prepare(sampleRate, numEngineChannels, samplesPerBlock);
        e.setParams(engineParams);
        e.reset(0);
    }
    active = 0;
    tailRemaining = 0;

    const int latency = engines[active].latencySamples();
    setLatencySamples(latency);

    fadeLength = std::max(1, static_cast<int>(std::lround(kFadeMs * sampleRate / 1000.0)));
    const auto maxShift =
        static_cast<int>(std::ceil(static_cast<double>(dbl::Planner::kMaxTimingMs) * sampleRate / 1000.0));
    jumpTailLength = latency + maxShift + engines[active].grainSize() + fadeLength;
    tailScratch.setSize(numEngineChannels, std::max(samplesPerBlock, dbl::DoubleEngine::kChunk));
    tailScratch.clear();
    fade.setSize(numEngineChannels, fadeLength);
    fade.clear();
    fadePos = fadeEnd = 0;

    dryDelay.setSize(std::max({ 1, getTotalNumInputChannels(), getTotalNumOutputChannels() }), std::max(1, latency));
    dryDelay.clear();
    dryPos = 0;
    resumeDry.setSize(dryDelay.getNumChannels(), fadeLength);
    resumeDry.clear();
    resumeFadePos = fadeLength;
    wasBypassed = false;

    wasPlaying = false;
    stale = false;
    lastOffset = 0;
    offsetRepeats = 0;
    hostOffset = 0;

    uiSr.store(sampleRate, std::memory_order_relaxed);
    uiLat.store(latency, std::memory_order_relaxed);
    pushUiReset();
}

void DoubleGeneratorProcessor::releaseResources() {}

bool DoubleGeneratorProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();

    if (in == juce::AudioChannelSet::mono() && out == juce::AudioChannelSet::stereo())
        return true; // the mono source is duplicated

    if (in != out)
        return false;

    return out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo();
}

// A mono input to a stereo output: the source is duplicated before anything else, so the engine, the dry delay and
// bypass all see the same signal in both channels.
void DoubleGeneratorProcessor::fillMissingInputs(juce::AudioBuffer<float>& buffer) noexcept
{
    const int numIn = getTotalNumInputChannels();
    const int numOut = juce::jmin(getTotalNumOutputChannels(), buffer.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    for (auto ch = numIn; ch < numOut; ++ch)
    {
        if (numIn > 0)
            buffer.copyFrom(ch, 0, buffer, 0, 0, numSamples);
        else
            buffer.clear(ch, 0, numSamples);
    }
}

void DoubleGeneratorProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numOut = getTotalNumOutputChannels();
    const int numSamples = buffer.getNumSamples();

    fillMissingInputs(buffer);

    const int numChannels = juce::jmin(numOut, buffer.getNumChannels());
    if (wasBypassed)
    {
        wasBypassed = false;
        resumeFadePos = 0;
    }
    const int fadeSamples = std::max(0, std::min({ numSamples, fadeLength - resumeFadePos, dryDelay.getNumSamples() }));
    if (fadeSamples > 0)
        captureResumeDry(numChannels, fadeSamples);
    pushDry(buffer, numChannels, false);

    const auto engineParams = readEngineParams();
    for (auto& e : engines)
        e.setParams(engineParams);

    followTransport(numSamples, false);

    processActive(buffer, numChannels);
    renderTail(buffer, numChannels);
    addFade(buffer, numChannels);
    if (fadeSamples > 0)
        applyResumeFade(buffer, numChannels, fadeSamples);
}

void DoubleGeneratorProcessor::captureResumeDry(int numChannels, int count) noexcept
{
    const int len = dryDelay.getNumSamples();
    for (int ch = 0; ch < juce::jmin(numChannels, dryDelay.getNumChannels(), resumeDry.getNumChannels()); ++ch)
    {
        const float* d = dryDelay.getReadPointer(ch);
        float* c = resumeDry.getWritePointer(ch);
        for (int i = 0, pos = dryPos; i < count; ++i)
        {
            c[i] = d[pos];
            if (++pos == len)
                pos = 0;
        }
    }
}

void DoubleGeneratorProcessor::applyResumeFade(juce::AudioBuffer<float>& buffer, int numChannels, int count) noexcept
{
    const auto len = static_cast<float>(fadeLength);
    for (int ch = 0; ch < juce::jmin(numChannels, resumeDry.getNumChannels()); ++ch)
    {
        float* x = buffer.getWritePointer(ch);
        const float* dry = resumeDry.getReadPointer(ch);
        for (int i = 0; i < count; ++i)
        {
            const float g = static_cast<float>(resumeFadePos + i) / len;
            x[i] = dry[i] * (1.0f - g) + x[i] * g;
        }
    }
    resumeFadePos += count;
}

// Output does not depend on how the block is split, so long blocks are processed in pieces whose telemetry the
// engine can hold until it is drained.
void DoubleGeneratorProcessor::processActive(juce::AudioBuffer<float>& buffer, int numChannels) noexcept
{
    const int numSamples = buffer.getNumSamples();
    const int channels = std::min(numChannels, kMaxChannels);
    for (int done = 0, n = 0; done < numSamples; done += n)
    {
        n = std::min(numSamples - done, kTelemetrySpan);
        std::array<float*, kMaxChannels> ptrs{};
        for (int ch = 0; ch < channels; ++ch)
            ptrs[static_cast<size_t>(ch)] = buffer.getWritePointer(ch, done);
        engines[active].process(ptrs.data(), channels, n);
        pushUiTelemetry();
    }
}

void DoubleGeneratorProcessor::pushUiTelemetry() noexcept
{
    auto& e = engines[active];
    if (uiResetPending)
        pushUiReset();
    if (uiResetPending || ! transportPlaying.load(std::memory_order_relaxed))
    {
        discardTelemetry(e);
        return;
    }
    UiRecord r;
    r.kind = UiRecord::Column;
    for (int n; (n = e.drainColumns(columnScratch.data(), static_cast<int>(columnScratch.size()))) > 0;)
        for (int i = 0; i < n; ++i)
        {
            r.column = columnScratch[static_cast<size_t>(i)];
            uiRing->push(r); // dropped when the editor is not reading
        }
    r = {};
    r.kind = UiRecord::Segment;
    for (int n; (n = e.drainSegments(segmentScratch.data(), static_cast<int>(segmentScratch.size()))) > 0;)
        for (int i = 0; i < n; ++i)
        {
            r.segment = segmentScratch[static_cast<size_t>(i)];
            uiRing->push(r);
        }
}

void DoubleGeneratorProcessor::pushUiReset() noexcept
{
    UiRecord r;
    r.kind = UiRecord::Reset;
    uiResetPending = ! uiRing->push(r);
}

void DoubleGeneratorProcessor::discardTelemetry(dbl::DoubleEngine& e) noexcept
{
    std::array<dbl::TelemetryColumn, 8> columns;
    std::array<dbl::TelemetrySegment, 8> segments;
    while (e.drainColumns(columns.data(), static_cast<int>(columns.size())) > 0) {}
    while (e.drainSegments(segments.data(), static_cast<int>(segments.size())) > 0) {}
}

void DoubleGeneratorProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    fillMissingInputs(buffer);
    const int numChannels = juce::jmin(getTotalNumOutputChannels(), buffer.getNumChannels());

    // Bypass stays on the same delayed timeline: the engine keeps hearing the input (its output is discarded) and
    // follows the transport, so the wet is in place when processing resumes. A tail still playing is not wanted
    // back after the bypass.
    wasBypassed = true;
    tailRemaining = 0;
    fadePos = fadeEnd;
    const auto engineParams = readEngineParams();
    engines[active].setParams(engineParams);
    followTransport(buffer.getNumSamples(), true);
    feedBypassed(buffer, numChannels);

    pushDry(buffer, numChannels, true);
}

void DoubleGeneratorProcessor::feedBypassed(const juce::AudioBuffer<float>& buffer, int numChannels) noexcept
{
    const int channels = juce::jmin(numChannels, kMaxChannels, tailScratch.getNumChannels());
    const int numSamples = buffer.getNumSamples();
    if (channels <= 0)
        return;
    for (int done = 0, n = 0; done < numSamples; done += n)
    {
        n = std::min(numSamples - done, tailScratch.getNumSamples()); // the tail engine is idle in bypass
        for (int ch = 0; ch < channels; ++ch)
            tailScratch.copyFrom(ch, 0, buffer, ch, done, n);
        engines[active].process(tailScratch.getArrayOfWritePointers(), channels, n);
        discardTelemetry(engines[active]);
    }
}

void DoubleGeneratorProcessor::reset()
{
    markStale();
    dryDelay.clear(); // also drops any resume fade, in progress or pending
    dryPos = 0;
    resumeDry.clear();
    resumeFadePos = fadeLength;
    wasBypassed = false;
}

void DoubleGeneratorProcessor::markStale() noexcept
{
    stale = true;
    tailRemaining = 0;
    fadePos = fadeEnd;
}

juce::Optional<juce::AudioPlayHead::PositionInfo> DoubleGeneratorProcessor::updateTransportPlaying()
{
    juce::Optional<juce::AudioPlayHead::PositionInfo> position;
    if (auto* hostPlayHead = getPlayHead())
        position = hostPlayHead->getPosition();
    // without transport info (e.g. standalone) the display runs live
    transportPlaying.store(! position || position->getIsPlaying(), std::memory_order_relaxed);
    return position;
}

// Follows the host transport on start and on real jumps (loops, seeks); small position jitter is ignored and the
// internal sample counter continues, unless the same small offset persists for kResyncBlocks blocks. After a host
// reset the active engine restarts without a tail, since its buffered audio is out of place.
//
// A backwards jump beyond the jitter tolerance but shorter than the latency is a loop wrap: restarting would never
// let a short loop be heard (the engine needs a whole latency of input), so the engine plays on and the host
// position is tracked as hostOffset. Bypassed, a seek restarts the engine without a tail, so nothing stale is
// returned when the plugin is switched back on.
void DoubleGeneratorProcessor::followTransport(int numSamples, bool bypassed)
{
    bool playing = false;
    bool hasTime = false;
    const auto position = updateTransportPlaying();
    if (position && position->getIsPlaying())
    {
        playing = true;
        if (const auto time = position->getTimeInSamples(); time && stale)
        {
            hasTime = true;
            engines[active].reset(*time);
            pushUiReset();
            offsetRepeats = 0;
            hostOffset = 0;
            stale = false;
        }
        else if (time)
        {
            hasTime = true;
            const int64_t offset = *time - (engines[active].nextPos() + hostOffset);
            const int64_t tolerance = std::max<int64_t>(kMinJumpTolerance, 2 * static_cast<int64_t>(numSamples));
            const bool wrap = wasPlaying && offset < -tolerance && -offset < engines[active].latencySamples();
            if (wrap)
            {
                hostOffset += offset;
                offsetRepeats = 0;
                pushUiReset();
            }
            else
            {
                bool jump = std::abs(offset) > tolerance || (! wasPlaying && offset != 0);
                if (offset == 0 || jump)
                    offsetRepeats = 0;
                else
                {
                    offsetRepeats = (offsetRepeats > 0 && offset == lastOffset) ? offsetRepeats + 1 : 1;
                    jump = offsetRepeats >= kResyncBlocks;
                }
                if (jump)
                {
                    if (bypassed)
                        restartAt(*time);
                    else
                        jumpTo(*time);
                    offsetRepeats = 0;
                }
            }
            lastOffset = offset;
        }
    }
    if (! hasTime)
        offsetRepeats = 0;
    if (stale)
    {
        engines[active].reset(engines[active].nextPos());
        pushUiReset();
        offsetRepeats = 0;
        hostOffset = 0;
        stale = false;
    }
    wasPlaying = playing;
}

// A seek while bypassed: the old dry in the delay line is as stale as the engine's wet, so it goes too (this runs
// before the block's input is pushed, and the 5 ms resume fade must not read it either).
void DoubleGeneratorProcessor::restartAt(int64_t pos)
{
    engines[active].reset(pos);
    tailRemaining = 0;
    fadePos = fadeEnd;
    hostOffset = 0;
    dryDelay.clear();
    dryPos = 0;
    resumeDry.clear();
    resumeFadePos = fadeLength;
    pushUiReset();
}

// The active engine becomes the tail and keeps playing out its buffered double (which the host's delay
// compensation still expects); the other engine restarts at pos. A tail still running is faded out.
void DoubleGeneratorProcessor::jumpTo(int64_t pos)
{
    const size_t next = 1 - active;
    if (tailRemaining > 0)
    {
        const int keep = fadeEnd - fadePos;
        for (int ch = 0; ch < fade.getNumChannels(); ++ch)
        {
            float* f = fade.getWritePointer(ch);
            std::copy(f + fadePos, f + fadeEnd, f);
            std::fill(f + keep, f + fadeLength, 0.0f);
        }

        const auto len = static_cast<float>(fadeLength);
        for (int done = 0; done < fadeLength;)
        {
            const int m = std::min(fadeLength - done, tailScratch.getNumSamples());
            tailScratch.clear(0, m);
            engines[next].process(tailScratch.getArrayOfWritePointers(), numEngineChannels, m);
            discardTelemetry(engines[next]);
            for (int ch = 0; ch < fade.getNumChannels(); ++ch)
            {
                float* f = fade.getWritePointer(ch, done);
                const float* src = tailScratch.getReadPointer(ch);
                for (int i = 0; i < m; ++i)
                {
                    const int j = done + i;
                    const auto left = static_cast<float>(std::max<int64_t>(0, tailRemaining - j));
                    const float g = std::min({ 1.0f, left / len, static_cast<float>(fadeLength - j) / len });
                    f[i] += src[i] * g;
                }
            }
            done += m;
        }
        fadePos = 0;
        fadeEnd = fadeLength;
    }

    engines[next].reset(pos);
    active = next;
    tailRemaining = jumpTailLength;
    hostOffset = 0;
    pushUiReset();
}

// Adds the tail engine's output (zero input), fading out over its last kFadeMs.
void DoubleGeneratorProcessor::renderTail(juce::AudioBuffer<float>& buffer, int numChannels)
{
    auto& tail = engines[1 - active];
    const int numSamples = buffer.getNumSamples();
    const int channels = juce::jmin(numChannels, numEngineChannels);
    const auto len = static_cast<float>(fadeLength);
    for (int done = 0; done < numSamples && tailRemaining > 0;)
    {
        const int m = static_cast<int>(std::min<int64_t>({ numSamples - done, tailScratch.getNumSamples(), tailRemaining }));
        tailScratch.clear(0, m);
        tail.process(tailScratch.getArrayOfWritePointers(), numEngineChannels, m);
        discardTelemetry(tail);
        for (int ch = 0; ch < channels; ++ch)
        {
            float* dst = buffer.getWritePointer(ch, done);
            const float* src = tailScratch.getReadPointer(ch);
            for (int i = 0; i < m; ++i)
                dst[i] += src[i] * std::min(1.0f, static_cast<float>(tailRemaining - i) / len);
        }
        tailRemaining -= m;
        done += m;
    }
}

void DoubleGeneratorProcessor::addFade(juce::AudioBuffer<float>& buffer, int numChannels)
{
    const int m = std::min(buffer.getNumSamples(), fadeEnd - fadePos);
    if (m <= 0)
        return;
    for (int ch = 0; ch < juce::jmin(numChannels, fade.getNumChannels()); ++ch)
        buffer.addFrom(ch, 0, fade, ch, fadePos, m);
    fadePos += m;
}

// Feeds the dry delay line (always, so bypass is aligned immediately); with outputDelayed the buffer is replaced
// by the input delayed by the latency.
void DoubleGeneratorProcessor::pushDry(juce::AudioBuffer<float>& buffer, int numChannels, bool outputDelayed)
{
    const int len = dryDelay.getNumSamples();
    const int numSamples = buffer.getNumSamples();
    if (len == 0 || numSamples == 0)
        return;
    const int channels = juce::jmin(numChannels, dryDelay.getNumChannels());
    for (int ch = 0; ch < channels; ++ch)
    {
        float* d = dryDelay.getWritePointer(ch);
        float* x = buffer.getWritePointer(ch);
        int pos = dryPos;
        for (int i = 0; i < numSamples; ++i)
        {
            const float in = x[i];
            if (outputDelayed)
                x[i] = d[pos];
            d[pos] = in;
            if (++pos == len)
                pos = 0;
        }
    }
    if (outputDelayed)
        for (int ch = channels; ch < numChannels; ++ch)
            buffer.clear(ch, 0, numSamples);
    dryPos = static_cast<int>((static_cast<int64_t>(dryPos) + numSamples) % len);
}

juce::AudioProcessorEditor* DoubleGeneratorProcessor::createEditor()
{
    return new DoubleGeneratorEditor(*this);
}

void DoubleGeneratorProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    const bool legacy = usesLegacyRouting();
    auto state = apvts.copyState();
    state.setProperty(kLegacyRoutingId, legacy, nullptr);
    state.setProperty(kPresetNameId, presets.currentName(), nullptr);
    if (auto xml = state.createXml())
        copyXmlToBinary(*xml, destData);
}

void DoubleGeneratorProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary(data, sizeInBytes))
        if (xml->hasTagName(apvts.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml(*xml);
            const auto paramState = [&tree](const char* id) { return tree.getChildWithProperty("id", id); };
            const bool legacy = !paramState(ids::pan1).isValid()
                                || static_cast<bool>(tree.getProperty(kLegacyRoutingId, false));
            const bool predatesDual = legacy && !paramState(ids::dual).isValid();

            // Missing parameters use their saved format's defaults, independent of this instance's current values.
            for (auto* param : getParameters())
                if (auto* p = dynamic_cast<juce::RangedAudioParameter*>(param);
                    p != nullptr && ! tree.getChildWithProperty("id", p->getParameterID()).isValid())
                {
                    juce::ValueTree child("PARAM");
                    child.setProperty("id", p->getParameterID(), nullptr);
                    auto value = p->convertFrom0to1(p->getDefaultValue());
                    if (legacy && p->getParameterID() == ids::dual)
                        value = 0.f;
                    else if (legacy && p->getParameterID() == ids::panLink)
                        value = 1.f;
                    child.setProperty("value", value, nullptr);
                    tree.appendChild(child, nullptr);
                }
            if (legacy)
            {
                if (predatesDual)
                    paramState(ids::panLink).setProperty("value", 1.f, nullptr);
                dbl::EngineParams routing;
                routing.dual = static_cast<float>(paramState(ids::dual).getProperty("value")) >= 0.5f;
                routing.panL = static_cast<float>(paramState(ids::panL).getProperty("value"));
                routing.panR = static_cast<float>(paramState(ids::panR).getProperty("value"));
                routing.panLink = static_cast<float>(paramState(ids::panLink).getProperty("value")) >= 0.5f;
                seedTracksMixer(routing, [&paramState](const char* id, float value)
                {
                    paramState(id).setProperty("value", value, nullptr);
                });
            }
            apvts.replaceState(tree);
            legacyRouting.store(legacy, std::memory_order_release);
            presets.setCurrentName(apvts.state.getProperty(kPresetNameId).toString());
        }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new DoubleGeneratorProcessor();
}
