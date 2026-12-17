#include "Parameters.h"

#include <algorithm>
#include <cmath>

namespace dbl::plugin
{
namespace
{
constexpr int versionHint = 1;
static_assert(dbl::Planner::kMaxTimingMs == 60.0f, "timing range is 0...60 ms; the engine ring is sized for it");

class DiscretePitchParameter final : public juce::AudioParameterInt
{
public:
    using juce::AudioParameterInt::AudioParameterInt;

    bool isDiscrete() const override { return true; }
};

std::unique_ptr<juce::AudioParameterFloat> makeFloat(const char* id, const char* name, float min,
                                                     float max, float def, const char* label, int decimals)
{
    return std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ id, versionHint }, name, juce::NormalisableRange<float>{ min, max }, def,
        juce::AudioParameterFloatAttributes{}.withLabel(label).withStringFromValueFunction(
            [decimals](float v, int) { return juce::String(v, decimals); }));
}

std::unique_ptr<juce::AudioParameterFloat> makeStepped(const char* id, const char* name, float min, float max,
                                                       float step, float def, const char* label, int decimals)
{
    return std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{ id, versionHint }, name, juce::NormalisableRange<float>{ min, max, step }, def,
        juce::AudioParameterFloatAttributes{}.withLabel(label).withStringFromValueFunction(
            [decimals](float v, int) { return juce::String(v, decimals); }));
}

std::atomic<float>* raw(const juce::AudioProcessorValueTreeState& apvts, const char* id)
{
    auto* p = apvts.getRawParameterValue(id);
    jassert(p != nullptr);
    return p;
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{ ids::seed, versionHint },
                                                         "Seed", 0, 999999, 1));
    layout.add(makeFloat(ids::timing, "Timing", 0.0f, dbl::Planner::kMaxTimingMs, 30.0f, "ms", 1));
    layout.add(makeFloat(ids::minOffset, "Min Offset", 0.0f, 40.0f, 12.0f, "ms", 1));
    layout.add(makeFloat(ids::variation, "Variation", 0.0f, 100.0f, 60.0f, "%", 0));
    layout.add(makeFloat(ids::stretchLimit, "Stretch Limit", 2.0f, 30.0f, 12.0f, "%", 1));
    layout.add(makeFloat(ids::sensitivity, "Sensitivity", 0.0f, 100.0f, 50.0f, "%", 0));
    layout.add(makeFloat(ids::minSegment, "Min Segment", 40.0f, 400.0f, 90.0f, "ms", 0));
    layout.add(makeFloat(ids::silenceThreshold, "Silence Threshold", -80.0f, -20.0f, -50.0f, "dB", 1));
    layout.add(makeFloat(ids::pitchVar, "Pitch Variation", 0.0f, 50.0f, 12.0f, "cents", 1));
    layout.add(makeFloat(ids::volumeVar, "Volume Variation", 0.0f, 6.0f, 1.0f, "dB", 2));
    layout.add(makeFloat(ids::outputGain, "Output Gain", -24.0f, 12.0f, 0.0f, "dB", 1));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::dual, versionHint }, "Dual", true));
    layout.add(makeStepped(ids::panL, "Pan L", 0.0f, 100.0f, 1.0f, 100.0f, "%", 0));
    layout.add(makeStepped(ids::panR, "Pan R", 0.0f, 100.0f, 1.0f, 100.0f, "%", 0));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::panLink, versionHint }, "Pan Link",
                                                          false));
    layout.add(makeFloat(ids::dryGain, "Original", -60.0f, 6.0f, 0.0f, "dB", 1));

    constexpr dbl::EngineParams defaults{};
    layout.add(makeStepped(ids::dryPan, "Original Pan", -100.f, 100.f, 1.f, defaults.dryPan, "%", 0));
    layout.add(makeStepped(ids::pan1, "Double 1 Pan", -100.f, 100.f, 1.f, defaults.pan1, "%", 0));
    layout.add(makeStepped(ids::pan2, "Double 2 Pan", -100.f, 100.f, 1.f, defaults.pan2, "%", 0));
    layout.add(makeFloat(ids::gain1, "Double 1 Level", -60.f, 6.f, defaults.gain1Db, "dB", 1));
    layout.add(makeFloat(ids::gain2, "Double 2 Level", -60.f, 6.f, defaults.gain2Db, "dB", 1));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::muteDry, versionHint },
                                                          "Original Mute", defaults.muteDry));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::mute1, versionHint },
                                                          "Double 1 Mute", defaults.mute1));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::mute2, versionHint },
                                                          "Double 2 Mute", defaults.mute2));

    const auto addPitch = [&layout](const char* coarse, const char* fine, const juce::String& track)
    {
        layout.add(std::make_unique<DiscretePitchParameter>(juce::ParameterID{ coarse, versionHint },
                                                            track + " Pitch", -24, 24, 0));
        layout.add(std::make_unique<DiscretePitchParameter>(juce::ParameterID{ fine, versionHint },
                                                            track + " Fine", -100, 100, 0));
    };
    addPitch(ids::dryPitch, ids::dryFine, "Original");
    addPitch(ids::pitch1, ids::fine1, "Double 1");
    addPitch(ids::pitch2, ids::fine2, "Double 2");

    constexpr int soloVersionHint = 2;
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::soloDry, soloVersionHint },
                                                          "Original Solo", defaults.soloDry));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::solo1, soloVersionHint },
                                                          "Double 1 Solo", defaults.solo1));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{ ids::solo2, soloVersionHint },
                                                          "Double 2 Solo", defaults.solo2));

    return layout;
}

ParamRefs::ParamRefs(const juce::AudioProcessorValueTreeState& apvts)
    : seed(raw(apvts, ids::seed)), timing(raw(apvts, ids::timing)), minOffset(raw(apvts, ids::minOffset)),
      variation(raw(apvts, ids::variation)), stretchLimit(raw(apvts, ids::stretchLimit)),
      sensitivity(raw(apvts, ids::sensitivity)), minSegment(raw(apvts, ids::minSegment)),
      silenceThreshold(raw(apvts, ids::silenceThreshold)),
      pitchVar(raw(apvts, ids::pitchVar)), volumeVar(raw(apvts, ids::volumeVar)), outputGain(raw(apvts, ids::outputGain)),
      dual(raw(apvts, ids::dual)), panL(raw(apvts, ids::panL)), panR(raw(apvts, ids::panR)),
      panLink(raw(apvts, ids::panLink)), dryGain(raw(apvts, ids::dryGain)),
      dryPan(raw(apvts, ids::dryPan)), pan1(raw(apvts, ids::pan1)), pan2(raw(apvts, ids::pan2)),
      gain1(raw(apvts, ids::gain1)), gain2(raw(apvts, ids::gain2)),
      muteDry(raw(apvts, ids::muteDry)), mute1(raw(apvts, ids::mute1)), mute2(raw(apvts, ids::mute2)),
      dryPitch(raw(apvts, ids::dryPitch)), dryFine(raw(apvts, ids::dryFine)),
      pitch1(raw(apvts, ids::pitch1)), fine1(raw(apvts, ids::fine1)),
      pitch2(raw(apvts, ids::pitch2)), fine2(raw(apvts, ids::fine2)),
      soloDry(raw(apvts, ids::soloDry)), solo1(raw(apvts, ids::solo1)), solo2(raw(apvts, ids::solo2))
{
}

dbl::EngineParams readParams(const ParamRefs& r) noexcept
{
    dbl::EngineParams e;
    e.seg.sensitivity = r.sensitivity->load() / 100.0f;
    e.seg.minSegmentMs = r.minSegment->load();
    e.seg.silenceThresholdDb = r.silenceThreshold->load();
    e.plan.seed = static_cast<uint64_t>(std::lround(std::max(0.0f, r.seed->load())));
    e.plan.timingMs = r.timing->load();
    e.plan.minOffsetMs = r.minOffset->load();
    e.plan.variation = r.variation->load() / 100.0f;
    e.plan.stretchLimit = r.stretchLimit->load() / 100.0f;
    e.plan.pitchVarCents = r.pitchVar->load();
    e.plan.volumeVarDb = r.volumeVar->load();
    e.outputGainDb = r.outputGain->load();
    e.dual = r.dual->load() >= 0.5f;
    e.panL = r.panL->load();
    e.panR = r.panR->load();
    e.panLink = r.panLink->load() >= 0.5f;
    e.dryGainDb = r.dryGain->load();
    e.tracks = true;
    e.dryPan = r.dryPan->load();
    e.pan1 = r.pan1->load();
    e.pan2 = r.pan2->load();
    e.gain1Db = r.gain1->load();
    e.gain2Db = r.gain2->load();
    e.muteDry = r.muteDry->load() >= 0.5f;
    e.mute1 = r.mute1->load() >= 0.5f;
    e.mute2 = r.mute2->load() >= 0.5f;
    e.dryCents = 100.f * r.dryPitch->load() + r.dryFine->load();
    e.voice1Cents = 100.f * r.pitch1->load() + r.fine1->load();
    e.voice2Cents = 100.f * r.pitch2->load() + r.fine2->load();
    e.soloDry = r.soloDry->load() >= 0.5f;
    e.solo1 = r.solo1->load() >= 0.5f;
    e.solo2 = r.solo2->load() >= 0.5f;
    return e;
}

dbl::EngineParams readParams(const juce::AudioProcessorValueTreeState& apvts)
{
    return readParams(ParamRefs(apvts));
}
} // namespace dbl::plugin
