#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "double/DoubleEngine.h"

#include <atomic>

namespace dbl::plugin
{
namespace ids
{
inline constexpr const char* seed = "seed", *timing = "timing", *minOffset = "minOffset",
                             *variation = "variation", *stretchLimit = "stretchLimit",
                             *sensitivity = "sensitivity", *minSegment = "minSegment",
                             *silenceThreshold = "silenceThreshold", *pitchVar = "pitchVar",
                             *volumeVar = "volumeVar", *outputGain = "outputGain";
// Routing and mixer controls are saved with the project.
inline constexpr const char* dual = "dual", *panL = "panL", *panR = "panR", *panLink = "panLink",
                             *dryGain = "dryGain";
inline constexpr const char* dryPan = "dryPan", *pan1 = "pan1", *pan2 = "pan2", *gain1 = "gain1", *gain2 = "gain2",
                             *muteDry = "muteDry", *mute1 = "mute1", *mute2 = "mute2";
inline constexpr const char* dryPitch = "dryPitch", *dryFine = "dryFine", *pitch1 = "pitch1", *fine1 = "fine1",
                             *pitch2 = "pitch2", *fine2 = "fine2";
inline constexpr const char* soloDry = "soloDry", *solo1 = "solo1", *solo2 = "solo2";
} // namespace ids

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

// Raw parameter value pointers, looked up once so the audio thread avoids string lookups.
struct ParamRefs
{
    explicit ParamRefs(const juce::AudioProcessorValueTreeState&);

    std::atomic<float> *seed, *timing, *minOffset, *variation, *stretchLimit, *sensitivity, *minSegment,
        *silenceThreshold, *pitchVar, *volumeVar, *outputGain, *dual, *panL, *panR, *panLink, *dryGain;
    std::atomic<float> *dryPan, *pan1, *pan2, *gain1, *gain2, *muteDry, *mute1, *mute2;
    std::atomic<float> *dryPitch, *dryFine, *pitch1, *fine1, *pitch2, *fine2;
    std::atomic<float> *soloDry, *solo1, *solo2;
};

dbl::EngineParams readParams(const ParamRefs&) noexcept;
dbl::EngineParams readParams(const juce::AudioProcessorValueTreeState&);
} // namespace dbl::plugin
