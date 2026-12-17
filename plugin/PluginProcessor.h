#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "AnalysisHistory.h"
#include "Parameters.h"
#include "PresetManager.h"
#include "double/DoubleEngine.h"
#include "double/SpscRing.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

class DoubleGeneratorProcessor : public juce::AudioProcessor
{
public:
    DoubleGeneratorProcessor();
    ~DoubleGeneratorProcessor() override = default;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override; // host discontinuity: drop buffered audio

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    using AudioProcessor::processBlockBypassed;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }

    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.1; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    bool usesLegacyRouting() const noexcept { return legacyRouting.load(std::memory_order_acquire); }
    void enableTracksMixer(); // message thread, on mixer edits or full preset loads

    int64_t enginePosition() const noexcept { return engines[active].nextPos(); } // next input position

    // Samples the previous engine keeps playing out its buffered double after a transport jump: latency + max
    // timing shift + one grain + the fade, so even the most shifted pre-jump content is not cut.
    int jumpTailSamples() const noexcept { return jumpTailLength; }

    // Analysis display (UI thread): telemetry of the active engine, a Reset record whenever its history restarts.
    bool popUiRecord(UiRecord& r) noexcept { return uiRing->pop(r); }
    void clearUiRecords() noexcept { uiRing->clear(); }
    double uiSampleRate() const noexcept { return uiSr.load(std::memory_order_relaxed); }
    int uiLatency() const noexcept { return uiLat.load(std::memory_order_relaxed); }

    juce::AudioProcessorValueTreeState apvts;
    dbl::plugin::PresetManager presets; // its current name is saved with the project
    std::atomic<bool> transportPlaying{ false }; // host transport playing, or no host transport info

private:
    static constexpr int64_t kMinJumpTolerance = 64; // jump tolerance = max(this, 2 * block size)
    static constexpr int kResyncBlocks = 4;          // blocks with the same small offset before resyncing
    static constexpr double kFadeMs = 5.0;
    static constexpr int kMaxChannels = 2;

    dbl::EngineParams readEngineParams() const noexcept;
    void markStale() noexcept;
    juce::Optional<juce::AudioPlayHead::PositionInfo> updateTransportPlaying();
    void followTransport(int numSamples, bool bypassed);
    void jumpTo(int64_t pos);
    void restartAt(int64_t pos);
    void fillMissingInputs(juce::AudioBuffer<float>& buffer) noexcept;
    void feedBypassed(const juce::AudioBuffer<float>& buffer, int numChannels) noexcept;
    void captureResumeDry(int numChannels, int count) noexcept;
    void applyResumeFade(juce::AudioBuffer<float>& buffer, int numChannels, int count) noexcept;
    void renderTail(juce::AudioBuffer<float>& buffer, int numChannels);
    void addFade(juce::AudioBuffer<float>& buffer, int numChannels);
    void pushDry(juce::AudioBuffer<float>& buffer, int numChannels, bool outputDelayed);
    void processActive(juce::AudioBuffer<float>& buffer, int numChannels) noexcept;
    void pushUiTelemetry() noexcept;
    void pushUiReset() noexcept;
    static void discardTelemetry(dbl::DoubleEngine& e) noexcept;

    // the engine keeps kTelemetryPending columns: process in pieces it can hold between drains
    static constexpr int kTelemetrySpan = dbl::DoubleEngine::kTelemetryPending / 2 * dbl::DoubleEngine::kTelemetryColumn;
    static constexpr int kUiRingSize = 8192;

    dbl::plugin::ParamRefs params;
    std::atomic<bool> legacyRouting{ false };
    std::array<dbl::DoubleEngine, 2> engines;
    size_t active = 0;
    int64_t tailRemaining = 0; // samples the inactive engine still plays out
    int numEngineChannels = 0;
    int fadeLength = 1;
    int jumpTailLength = 0;

    juce::AudioBuffer<float> tailScratch; // tail engine render, processed in pieces of this size
    juce::AudioBuffer<float> fade;        // faded-out remainder of a tail replaced by a new jump
    int fadePos = 0, fadeEnd = 0;

    juce::AudioBuffer<float> dryDelay; // dry input delayed by the latency, for bypass
    int dryPos = 0;

    // After a bypass the output fades from the delayed dry to the wet over fadeLength samples. The dry for the
    // first fadeLength samples is read from the delay line before the block overwrites it.
    juce::AudioBuffer<float> resumeDry;
    int resumeFadePos = 0; // == fadeLength when no fade is running
    bool wasBypassed = false;

    bool wasPlaying = false;
    bool stale = false; // engine history is out of place (after a host reset): restart without a tail
    int64_t lastOffset = 0;
    int offsetRepeats = 0;
    // host time minus the engine's sample clock. A loop wrap shorter than the latency leaves the engine playing
    // on, so the host position runs behind it by this much; seeks, resyncs and resets zero it.
    int64_t hostOffset = 0;

    // heap: the ring is ~0.5 MB, too large for processors created on the stack
    std::unique_ptr<dbl::SpscRing<UiRecord, kUiRingSize>> uiRing = std::make_unique<dbl::SpscRing<UiRecord, kUiRingSize>>();
    std::array<dbl::TelemetryColumn, dbl::DoubleEngine::kTelemetryPending> columnScratch{};
    std::array<dbl::TelemetrySegment, dbl::DoubleEngine::kTelemetryPending> segmentScratch{};
    bool uiResetPending = false; // producer only: publish the reset before any records from the new history
    std::atomic<double> uiSr{ 48000.0 };
    std::atomic<int> uiLat{ 19200 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DoubleGeneratorProcessor)
};
