#include "Parameters.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "PresetManager.h"
#include "Settings.h"

#include "double/dev/TestSignals.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace ids = dbl::plugin::ids;
using Catch::Matchers::WithinAbs;

namespace
{
// JUCE is initialised once for the whole run and shut down before main() returns (a static would be destroyed
// after JUCE's own singletons). User settings and presets go to temp locations, never the user's real ones.
class JuceInitListener : public Catch::EventListenerBase
{
public:
    using EventListenerBase::EventListenerBase;

    void testRunStarting(const Catch::TestRunInfo&) override
    {
        juce = std::make_unique<juce::ScopedJuceInitialiser_GUI>();
        const auto temp = juce::File::getSpecialLocation(juce::File::tempDirectory);
        testDir = temp.getChildFile("DoubleGeneratorTests-" + juce::Uuid().toString());
        dbl::plugin::Settings::setFileForTesting(testDir.getChildFile("plugin.settings"));
        dbl::plugin::PresetManager::setDefaultUserDirForTesting(testDir.getChildFile("Presets"));
    }
    void testRunEnded(const Catch::TestRunStats&) override
    {
        testDir.deleteRecursively();
        juce.reset();
    }

private:
    std::unique_ptr<juce::ScopedJuceInitialiser_GUI> juce;
    juce::File testDir;
};
CATCH_REGISTER_LISTENER(JuceInitListener)

float valueOf(const DoubleGeneratorProcessor& p, const char* id)
{
    return p.apvts.getRawParameterValue(id)->load();
}

constexpr const char* pitchIds[] = { "dryPitch", "dryFine", "pitch1", "fine1", "pitch2", "fine2" };
constexpr float pitchValues[] = { -24.f, -100.f, 24.f, 100.f, -7.f, 83.f };

void setValue(DoubleGeneratorProcessor& p, const char* id, float v)
{
    auto* param = p.apvts.getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1(v));
}

void loadLegacyState(DoubleGeneratorProcessor& p, const char* xmlText = "<PARAMETERS/>")
{
    const auto xml = juce::XmlDocument::parse(xmlText);
    REQUIRE(xml != nullptr);
    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary(*xml, state);
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
}

struct TestPlayHead : juce::AudioPlayHead
{
    int64_t time = 0;
    bool playing = true;

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setIsPlaying(playing);
        info.setTimeInSamples(time);
        return info;
    }
};

std::vector<float> syllableSignal(double sr, int64_t length)
{
    std::vector<double> onsets;
    for (double t = 0.05; t < 3.0; t += 0.23)
        onsets.push_back(t);
    std::vector<float> signal = dbl::dev::syllables(sr, onsets, 0.17, 220.f, 0.5f, 7);
    signal.resize(static_cast<size_t>(length), 0.0f);
    return signal;
}

// Runs `p` over input samples [start, end) of `signal` (absolute positions), host transport playing.
// `head` may be null (no host playhead); `jitter(blockIndex)` is added to the reported position.
std::vector<float> runPlaying(DoubleGeneratorProcessor& p, TestPlayHead* head, const std::vector<float>& signal,
                              int64_t start, int64_t end, int block,
                              const std::function<int64_t(int64_t)>& jitter = nullptr)
{
    std::vector<float> out;
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    p.setPlayHead(head);
    int64_t blockIndex = 0;
    for (int64_t pos = start; pos < end; pos += block, ++blockIndex)
    {
        const int n = static_cast<int>(std::min<int64_t>(block, end - pos));
        buffer.setSize(2, n, false, false, true);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
                buffer.setSample(ch, i, signal[static_cast<size_t>(pos + i)]);
        if (head != nullptr)
            head->time = pos + (jitter ? jitter(blockIndex) : 0);
        p.processBlock(buffer, midi);
        for (int i = 0; i < n; ++i)
            out.push_back(buffer.getSample(0, i));
        for (int i = 0; i < n; ++i)
            out.push_back(buffer.getSample(1, i));
    }
    return out;
}

// Channel `ch` of a runPlaying result over `total` samples in blocks of `block`.
std::vector<float> channelOf(const std::vector<float>& v, int block, int64_t total, int ch)
{
    std::vector<float> c;
    size_t idx = 0;
    for (int64_t pos = 0; pos < total; pos += block)
    {
        const auto n = static_cast<size_t>(std::min<int64_t>(block, total - pos));
        const auto first = v.begin() + static_cast<std::ptrdiff_t>(idx + static_cast<size_t>(ch) * n);
        c.insert(c.end(), first, first + static_cast<std::ptrdiff_t>(n));
        idx += 2 * n;
    }
    return c;
}
} // namespace

TEST_CASE("Plugin: parameter layout matches spec")
{
    DoubleGeneratorProcessor p;

    struct Spec
    {
        const char* id;
        float min, max, def;
    };
    const Spec specs[] = {
        { ids::seed, 0.f, 999999.f, 1.f },         { ids::timing, 0.f, 60.f, 30.f },
        { ids::minOffset, 0.f, 40.f, 12.f },
        { ids::variation, 0.f, 100.f, 60.f },      { ids::stretchLimit, 2.f, 30.f, 12.f },
        { ids::sensitivity, 0.f, 100.f, 50.f },    { ids::minSegment, 40.f, 400.f, 90.f },
        { ids::silenceThreshold, -80.f, -20.f, -50.f }, { ids::pitchVar, 0.f, 50.f, 12.f },
        { ids::volumeVar, 0.f, 6.f, 1.f },         { ids::outputGain, -24.f, 12.f, 0.f },
        { ids::dual, 0.f, 1.f, 1.f },              { ids::panL, 0.f, 100.f, 100.f },
        { ids::panR, 0.f, 100.f, 100.f },          { ids::panLink, 0.f, 1.f, 0.f },
        { ids::dryGain, -60.f, 6.f, 0.f },
        { "dryPan", -100.f, 100.f, 0.f },           { "pan1", -100.f, 100.f, -75.f },
        { "pan2", -100.f, 100.f, 75.f },
        { "gain1", -60.f, 6.f, 20.f * std::log10(0.5f) },
        { "gain2", -60.f, 6.f, 20.f * std::log10(0.5f) },
        { "muteDry", 0.f, 1.f, 0.f },              { "mute1", 0.f, 1.f, 0.f },
        { "mute2", 0.f, 1.f, 0.f },
        { "dryPitch", -24.f, 24.f, 0.f },           { "dryFine", -100.f, 100.f, 0.f },
        { "pitch1", -24.f, 24.f, 0.f },             { "fine1", -100.f, 100.f, 0.f },
        { "pitch2", -24.f, 24.f, 0.f },             { "fine2", -100.f, 100.f, 0.f },
        { "soloDry", 0.f, 1.f, 0.f },              { "solo1", 0.f, 1.f, 0.f },
        { "solo2", 0.f, 1.f, 0.f },
    };

    REQUIRE(p.getParameters().size() == static_cast<int>(std::size(specs)));
    for (size_t i = 0; i < std::size(specs); ++i)
    {
        const auto& s = specs[i];
        INFO(s.id);
        auto* param = p.apvts.getParameter(s.id);
        REQUIRE(param != nullptr);
        CHECK(p.getParameters()[static_cast<int>(i)] == param);
        const auto range = param->getNormalisableRange();
        CHECK(range.start == s.min);
        CHECK(range.end == s.max);
        CHECK_THAT(param->convertFrom0to1(param->getDefaultValue()), WithinAbs(s.def, 1e-4));
        CHECK_THAT(valueOf(p, s.id), WithinAbs(s.def, 1e-4));
    }

    CHECK(dynamic_cast<juce::AudioParameterBool*>(p.apvts.getParameter(ids::dual)) != nullptr);
    CHECK(dynamic_cast<juce::AudioParameterBool*>(p.apvts.getParameter(ids::panLink)) != nullptr);
    CHECK(dynamic_cast<juce::AudioParameterFloat*>(p.apvts.getParameter(ids::panL)) != nullptr);
    CHECK(dynamic_cast<juce::AudioParameterFloat*>(p.apvts.getParameter(ids::dryGain)) != nullptr);
    CHECK(p.apvts.getParameter(ids::panL)->getNormalisableRange().interval == 1.0f);
    CHECK(p.apvts.getParameter(ids::panR)->getNormalisableRange().interval == 1.0f);
    for (const char* id : { "dryPan", "pan1", "pan2" })
        CHECK(p.apvts.getParameter(id)->getNormalisableRange().interval == 1.f);
    for (const char* id : { ids::dryGain, "gain1", "gain2" })
        CHECK(p.apvts.getParameter(id)->getNormalisableRange().interval == 0.f);
    for (const char* id : { "muteDry", "mute1", "mute2", "soloDry", "solo1", "solo2" })
        CHECK(dynamic_cast<juce::AudioParameterBool*>(p.apvts.getParameter(id)) != nullptr);
    for (const auto* id : pitchIds)
    {
        const auto* param = p.apvts.getParameter(id);
        CHECK(param->getNormalisableRange().interval == 1.f);
        CHECK(param->isDiscrete());
        CHECK(param->isAutomatable());
    }
}

TEST_CASE("Plugin: fixed pitch combines coarse and fine independently of spread")
{
    DoubleGeneratorProcessor p;
    for (size_t i = 0; i < std::size(pitchIds); ++i)
    {
        REQUIRE(p.apvts.getParameter(pitchIds[i]) != nullptr);
        setValue(p, pitchIds[i], pitchValues[i]);
    }
    setValue(p, ids::pitchVar, 47.f);
    setValue(p, ids::panLink, 1.f);
    const auto params = dbl::plugin::readParams(p.apvts);
    CHECK(params.dryCents == -2500.f);
    CHECK(params.voice1Cents == 2500.f);
    CHECK(params.voice2Cents == -617.f);
    CHECK(params.plan.pitchVarCents == 47.f);
}

TEST_CASE("Plugin: fixed pitch round-trips and missing pitch resets to zero")
{
    DoubleGeneratorProcessor source;
    for (size_t i = 0; i < std::size(pitchIds); ++i)
    {
        REQUIRE(source.apvts.getParameter(pitchIds[i]) != nullptr);
        setValue(source, pitchIds[i], pitchValues[i]);
    }
    juce::MemoryBlock state;
    source.getStateInformation(state);

    DoubleGeneratorProcessor restored;
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    for (size_t i = 0; i < std::size(pitchIds); ++i)
        CHECK(valueOf(restored, pitchIds[i]) == pitchValues[i]);

    const auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(xml != nullptr);
    for (const auto* id : pitchIds)
    {
        auto* node = xml->getChildByAttribute("id", id);
        REQUIRE(node != nullptr);
        xml->removeChildElement(node, true);
    }
    juce::AudioProcessor::copyXmlToBinary(*xml, state);
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK_FALSE(restored.usesLegacyRouting());
    for (const auto* id : pitchIds)
        CHECK(valueOf(restored, id) == 0.f);
}

TEST_CASE("Plugin: full presets capture and restore fixed pitch")
{
    DoubleGeneratorProcessor p;
    dbl::plugin::PresetManager manager(p, p.presets.userDirectory().getSiblingFile("PitchPresets"));
    for (size_t i = 0; i < std::size(pitchIds); ++i)
    {
        REQUIRE(p.apvts.getParameter(pitchIds[i]) != nullptr);
        setValue(p, pitchIds[i], pitchValues[i]);
    }
    CHECK(manager.isModified());
    REQUIRE(manager.saveUser("Pitch settings"));
    CHECK_FALSE(manager.isModified());

    const auto presets = manager.list();
    const auto user = std::find_if(presets.begin(), presets.end(), [](const auto& preset)
    {
        return !preset.factory && preset.name == "Pitch settings";
    });
    REQUIRE(user != presets.end());
    REQUIRE(manager.load(presets.front()));
    for (size_t i = 0; i < std::size(pitchIds); ++i)
        CHECK(valueOf(p, pitchIds[i]) == 0.f);
    REQUIRE(manager.load(*user));
    for (size_t i = 0; i < std::size(pitchIds); ++i)
        CHECK(valueOf(p, pitchIds[i]) == pitchValues[i]);
}

TEST_CASE("Plugin: readParams converts units")
{
    DoubleGeneratorProcessor p;
    setValue(p, ids::seed, 4242.f);
    setValue(p, ids::timing, 33.f);
    setValue(p, ids::minOffset, 7.f);
    setValue(p, ids::variation, 40.f);
    setValue(p, ids::stretchLimit, 20.f);
    setValue(p, ids::sensitivity, 70.f);
    setValue(p, ids::minSegment, 120.f);
    setValue(p, ids::silenceThreshold, -40.f);
    setValue(p, ids::pitchVar, 10.f);
    setValue(p, ids::volumeVar, 2.f);
    setValue(p, ids::outputGain, -6.f);

    const dbl::EngineParams e = dbl::plugin::readParams(p.apvts);
    CHECK(e.plan.seed == 4242u);
    CHECK(e.plan.timingMs == 33.f);
    CHECK(e.plan.minOffsetMs == 7.f);
    CHECK(std::abs(e.plan.variation - 0.4f) < 1e-6f);
    CHECK(std::abs(e.plan.stretchLimit - 0.2f) < 1e-6f);
    CHECK(e.plan.pitchVarCents == 10.f);
    CHECK(e.plan.volumeVarDb == 2.f);
    CHECK(std::abs(e.seg.sensitivity - 0.7f) < 1e-6f);
    CHECK(e.seg.minSegmentMs == 120.f);
    CHECK(e.seg.silenceThresholdDb == -40.f);
    CHECK(e.outputGainDb == -6.f);

    CHECK(e.tracks);
    CHECK(e.dual);
    CHECK(e.panL == 100.f);
    CHECK(e.panR == 100.f);
    CHECK_FALSE(e.panLink);
    CHECK(e.dryGainDb == 0.f);
    CHECK(e.dryPan == 0.f);
    CHECK(e.pan1 == -75.f);
    CHECK(e.pan2 == 75.f);
    CHECK_THAT(e.gain1Db, WithinAbs(20.f * std::log10(0.5f), 1e-5));
    CHECK_THAT(e.gain2Db, WithinAbs(20.f * std::log10(0.5f), 1e-5));
    CHECK_FALSE(e.muteDry);
    CHECK_FALSE(e.mute1);
    CHECK_FALSE(e.mute2);

    REQUIRE(p.apvts.getParameter("dryPan") != nullptr);
    setValue(p, ids::dual, 0.f);
    setValue(p, ids::panL, 40.f);
    setValue(p, ids::panR, 75.f);
    setValue(p, ids::panLink, 1.f);
    setValue(p, ids::dryGain, -12.543f);
    setValue(p, "dryPan", -24.f);
    setValue(p, "pan1", 36.f);
    setValue(p, "pan2", -19.f);
    setValue(p, "gain1", -7.123f);
    setValue(p, "gain2", -8.567f);
    setValue(p, "muteDry", 1.f);
    setValue(p, "mute1", 1.f);
    setValue(p, "mute2", 1.f);
    const dbl::EngineParams d = dbl::plugin::readParams(p.apvts);
    CHECK_FALSE(d.dual);
    CHECK(d.panL == 40.f); // percentages reach the engine as the same 0...100 numbers
    CHECK(d.panR == 75.f);
    CHECK(d.panLink);
    CHECK_THAT(d.dryGainDb, WithinAbs(-12.543, 1e-4));
    CHECK(d.dryPan == -24.f);
    CHECK(d.pan1 == 36.f);
    CHECK(d.pan2 == -19.f);
    CHECK_THAT(d.gain1Db, WithinAbs(-7.123, 1e-5));
    CHECK_THAT(d.gain2Db, WithinAbs(-8.567, 1e-5));
    CHECK(d.muteDry);
    CHECK(d.mute1);
    CHECK(d.mute2);
}

TEST_CASE("Plugin: latency reported")
{
    DoubleGeneratorProcessor p;
    p.prepareToPlay(48000.0, 512);
    CHECK(p.getLatencySamples() == 19200);
    CHECK(p.getTailLengthSeconds() == 0.1);
}

TEST_CASE("Plugin: bypass is latency compensated")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t switchAt = 30000, end = 70000;
    const auto left = dbl::dev::noise(sr, static_cast<double>(end) / sr, 0.5f, 11);
    const auto right = dbl::dev::noise(sr, static_cast<double>(end) / sr, 0.5f, 12);
    REQUIRE(left.size() == static_cast<size_t>(end));

    auto run = [&](DoubleGeneratorProcessor& p, int64_t bypassFrom)
    {
        std::vector<std::vector<float>> out(2);
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        for (int64_t pos = 0; pos < end; pos += block)
        {
            const int n = static_cast<int>(std::min<int64_t>(block, end - pos));
            buffer.setSize(2, n, false, false, true);
            for (int i = 0; i < n; ++i)
            {
                buffer.setSample(0, i, left[static_cast<size_t>(pos + i)]);
                buffer.setSample(1, i, right[static_cast<size_t>(pos + i)]);
            }
            if (pos >= bypassFrom)
                p.processBlockBypassed(buffer, midi);
            else
                p.processBlock(buffer, midi);
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                    out[static_cast<size_t>(ch)].push_back(buffer.getSample(ch, i));
        }
        return out;
    };

    DoubleGeneratorProcessor always, later;
    always.prepareToPlay(sr, block);
    later.prepareToPlay(sr, block);
    const int64_t L = always.getLatencySamples();
    REQUIRE(L == 19200);
    const auto outAlways = run(always, 0);
    const auto outLater = run(later, switchAt / block * block);

    auto delayedMatches = [&](const std::vector<std::vector<float>>& out, int64_t from)
    {
        for (int64_t n = from; n < end; ++n)
        {
            const float l = n >= L ? left[static_cast<size_t>(n - L)] : 0.0f;
            const float r = n >= L ? right[static_cast<size_t>(n - L)] : 0.0f;
            if (out[0][static_cast<size_t>(n)] != l || out[1][static_cast<size_t>(n)] != r)
                return false;
        }
        return true;
    };
    CHECK(delayedMatches(outAlways, 0));
    CHECK(delayedMatches(outLater, switchAt / block * block));
}

TEST_CASE("Plugin: state round trip")
{
    DoubleGeneratorProcessor a;
    setValue(a, ids::timing, 33.f);
    setValue(a, ids::seed, 1234.f);

    juce::MemoryBlock state;
    a.getStateInformation(state);

    DoubleGeneratorProcessor b;
    REQUIRE(valueOf(b, ids::timing) == 30.f);
    b.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK(valueOf(b, ids::timing) == 33.f);
    CHECK(valueOf(b, ids::seed) == 1234.f);
}

TEST_CASE("Plugin: parameters missing from a loaded state get their defaults")
{
    DoubleGeneratorProcessor a;
    setValue(a, ids::timing, 33.f);
    juce::MemoryBlock state;
    a.getStateInformation(state);
    // an older project without minOffset
    auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(xml != nullptr);
    for (auto* child = xml->getFirstChildElement(); child != nullptr; child = child->getNextElement())
        if (child->getStringAttribute("id") == ids::minOffset)
        {
            xml->removeChildElement(child, true);
            break;
        }
    REQUIRE(xml->toString().contains(ids::timing));
    REQUIRE_FALSE(xml->toString().contains(ids::minOffset));
    juce::MemoryBlock old;
    juce::AudioProcessor::copyXmlToBinary(*xml, old);

    DoubleGeneratorProcessor b;
    setValue(b, ids::minOffset, 30.f);
    REQUIRE(valueOf(b, ids::minOffset) == 30.f);
    b.setStateInformation(old.getData(), static_cast<int>(old.getSize()));
    CHECK(valueOf(b, ids::timing) == 33.f);
    CHECK(valueOf(b, ids::minOffset) == 12.f);
}

TEST_CASE("Plugin: routing is saved with the project")
{
    DoubleGeneratorProcessor a;
    REQUIRE(a.apvts.getParameter("dryPan") != nullptr);
    setValue(a, ids::dual, 1.f);
    setValue(a, ids::panL, 35.f);
    setValue(a, ids::panR, 80.f);
    setValue(a, ids::panLink, 0.f);
    setValue(a, ids::dryGain, -60.f);
    setValue(a, "dryPan", 20.f);
    setValue(a, "pan1", 70.f);
    setValue(a, "pan2", -40.f);
    setValue(a, "gain1", -1.234f);
    setValue(a, "gain2", 3.456f);
    setValue(a, "muteDry", 1.f);
    setValue(a, "mute1", 1.f);
    setValue(a, "mute2", 1.f);
    juce::MemoryBlock state;
    a.getStateInformation(state);

    DoubleGeneratorProcessor b;
    b.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK_FALSE(b.usesLegacyRouting());
    CHECK(valueOf(b, ids::dual) == 1.f);
    CHECK(valueOf(b, ids::panL) == 35.f);
    CHECK(valueOf(b, ids::panR) == 80.f); // unlinked values are restored independently
    CHECK(valueOf(b, ids::panLink) == 0.f);
    CHECK_THAT(valueOf(b, ids::dryGain), WithinAbs(-60.0, 1e-4));
    const auto e = dbl::plugin::readParams(b.apvts);
    CHECK(e.dual);
    CHECK_FALSE(e.panLink);
    CHECK(e.dryPan == 20.f);
    CHECK(e.pan1 == 70.f);
    CHECK(e.pan2 == -40.f);
    CHECK_THAT(e.gain1Db, WithinAbs(-1.234, 1e-5));
    CHECK_THAT(e.gain2Db, WithinAbs(3.456, 1e-5));
    CHECK(e.muteDry);
    CHECK(e.mute1);
    CHECK(e.mute2);
}

TEST_CASE("Plugin: a project saved before routing loads as Single whatever the instance had")
{
    DoubleGeneratorProcessor b;
    setValue(b, ids::dual, 1.f);
    setValue(b, ids::panL, 20.f);
    setValue(b, ids::panR, 30.f);
    setValue(b, ids::panLink, 0.f);
    setValue(b, ids::dryGain, -30.f);
    loadLegacyState(b, "<PARAMETERS><PARAM id=\"timing\" value=\"33\"/></PARAMETERS>");
    CHECK(b.usesLegacyRouting());
    CHECK(valueOf(b, ids::timing) == 33.f);
    CHECK(valueOf(b, ids::dual) == 0.f);
    CHECK(valueOf(b, ids::panL) == 100.f);
    CHECK(valueOf(b, ids::panR) == 100.f);
    CHECK(valueOf(b, ids::panLink) == 1.f);
    CHECK_THAT(valueOf(b, ids::dryGain), WithinAbs(0.0, 1e-4));
    CHECK_FALSE(dbl::plugin::readParams(b.apvts).dual);
    CHECK(dbl::plugin::readParams(b.apvts).muteDry);
    CHECK(dbl::plugin::readParams(b.apvts).pan1 == 0.f);
    CHECK(dbl::plugin::readParams(b.apvts).gain1Db == 0.f);

    b.enableTracksMixer();
    CHECK_FALSE(b.usesLegacyRouting());
    const auto single = dbl::plugin::readParams(b.apvts);
    CHECK_FALSE(single.dual);
    CHECK(single.muteDry);
    CHECK(single.pan1 == 0.f);
    CHECK(single.gain1Db == 0.f);
}

TEST_CASE("Plugin: Solo survives recall and a pre-Solo Tracks mix keeps its saved 40 percent")
{
    DoubleGeneratorProcessor p;
    for (const auto* id : { "soloDry", "solo1", "solo2" })
        REQUIRE(p.apvts.getParameter(id) != nullptr);
    setValue(p, ids::dual, 0.f);
    setValue(p, "soloDry", 1.f);
    setValue(p, "solo1", 1.f);
    setValue(p, "solo2", 1.f);
    setValue(p, "mute1", 1.f);
    setValue(p, "gain2", -7.9588002f);
    juce::MemoryBlock state;
    p.getStateInformation(state);

    DoubleGeneratorProcessor recalled;
    recalled.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK(valueOf(recalled, ids::dual) == 0.f);
    for (const auto* id : { "soloDry", "solo1", "solo2", "mute1" })
        CHECK(valueOf(recalled, id) == 1.f);
    CHECK_THAT(valueOf(recalled, "gain2"), WithinAbs(-7.9588002, 1e-5));

    loadLegacyState(recalled, "<PARAMETERS><PARAM id=\"pan1\" value=\"-43\"/>"
                              "<PARAM id=\"gain2\" value=\"-7.9588002\"/></PARAMETERS>");
    CHECK_FALSE(recalled.usesLegacyRouting());
    CHECK(valueOf(recalled, "pan1") == -43.f);
    CHECK_THAT(valueOf(recalled, "gain2"), WithinAbs(-7.9588002, 1e-5));
    for (const auto* id : { "soloDry", "solo1", "solo2" })
        CHECK(valueOf(recalled, id) == 0.f);
}

TEST_CASE("Plugin: recalled Dual responds to legacy routing automation after a project round trip")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t end = 80 * block;
    const auto signal = syllableSignal(sr, end);
    DoubleGeneratorProcessor original, reopened;
    loadLegacyState(original, "<PARAMETERS>"
                              "<PARAM id=\"dual\" value=\"1\"/><PARAM id=\"panLink\" value=\"1\"/>"
                              "<PARAM id=\"panL\" value=\"65\"/><PARAM id=\"panR\" value=\"30\"/>"
                              "<PARAM id=\"dryGain\" value=\"-60\"/></PARAMETERS>");
    const auto seeded = dbl::plugin::readParams(original.apvts);
    CHECK(seeded.pan1 == -65.f);
    CHECK(seeded.pan2 == 65.f);
    CHECK_THAT(seeded.gain1Db, WithinAbs(-6., 1e-5));
    CHECK_THAT(seeded.gain2Db, WithinAbs(-6., 1e-5));
    CHECK_FALSE(seeded.muteDry);

    juce::MemoryBlock state;
    original.getStateInformation(state);
    reopened.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(reopened.usesLegacyRouting());

    for (auto* p : { &original, &reopened })
    {
        p->prepareToPlay(sr, block);
        // Centre both voices via the legacy linked pan, despite the saved signed pans.
        setValue(*p, ids::panL, 0.f);
        const auto centred = runPlaying(*p, nullptr, signal, 0, end, block);
        const auto left = channelOf(centred, block, end, 0);
        const auto right = channelOf(centred, block, end, 1);
        CHECK(left == right);
        CHECK(std::any_of(left.begin(), left.end(), [](float x) { return x != 0.f; }));

        setValue(*p, ids::panLink, 0.f);
        setValue(*p, ids::panR, 100.f);
        const auto split = runPlaying(*p, nullptr, signal, 0, end, block);
        CHECK(channelOf(split, block, end, 0) != channelOf(split, block, end, 1));
    }
}

TEST_CASE("Plugin: recalled Single preserves wet stereo after a project round trip")
{
    constexpr int block = 512;
    constexpr int64_t end = 80 * block;
    const auto signal = syllableSignal(48000., end);
    DoubleGeneratorProcessor original, reopened;
    loadLegacyState(original);
    juce::MemoryBlock state;
    original.getStateInformation(state);
    reopened.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

    for (auto* p : { &original, &reopened })
    {
        REQUIRE(p->usesLegacyRouting());
        // The inactive Tracks controls must not mute or pan the legacy stereo double.
        setValue(*p, ids::mute1, 1.f);
        setValue(*p, ids::pan1, 100.f);
        p->prepareToPlay(48000., block);
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        float leftPeak = 0.f, rightPeak = 0.f;
        for (int64_t pos = 0; pos < end; pos += block)
        {
            buffer.copyFrom(0, 0, signal.data() + pos, block);
            buffer.clear(1, 0, block);
            p->processBlock(buffer, midi);
            leftPeak = std::max(leftPeak, buffer.getMagnitude(0, 0, block));
            rightPeak = std::max(rightPeak, buffer.getMagnitude(1, 0, block));
        }
        CHECK(leftPeak > 0.1f);
        CHECK(rightPeak == 0.f);
    }
}

TEST_CASE("Plugin: enabling Tracks uses the current legacy routing and survives reopening")
{
    DoubleGeneratorProcessor p;
    loadLegacyState(p);
    CHECK(p.usesLegacyRouting());
    setValue(p, ids::dual, 1.f);
    setValue(p, ids::panLink, 0.f);
    setValue(p, ids::panL, 41.f);
    setValue(p, ids::panR, 58.f);
    setValue(p, ids::dryGain, -11.57f);
    p.enableTracksMixer();
    CHECK_FALSE(p.usesLegacyRouting());
    auto mix = dbl::plugin::readParams(p.apvts);
    CHECK(mix.pan1 == -41.f);
    CHECK(mix.pan2 == 58.f);
    CHECK_THAT(mix.gain1Db, WithinAbs(-6., 1e-5));
    CHECK_THAT(mix.gain2Db, WithinAbs(-6., 1e-5));
    CHECK_THAT(mix.dryGainDb, WithinAbs(-11.57, 1e-5));
    CHECK_FALSE(mix.muteDry);

    setValue(p, "pan1", 23.f);
    setValue(p, ids::panL, 70.f);
    p.enableTracksMixer();
    CHECK(dbl::plugin::readParams(p.apvts).pan1 == 23.f);
    juce::MemoryBlock state;
    p.getStateInformation(state);
    DoubleGeneratorProcessor reopened;
    loadLegacyState(reopened);
    reopened.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK_FALSE(reopened.usesLegacyRouting());
    CHECK(dbl::plugin::readParams(reopened.apvts).pan1 == 23.f);
}

TEST_CASE("Plugin: fresh Tracks applies host level, pan and mute automation")
{
    constexpr int block = 512;
    DoubleGeneratorProcessor p;
    REQUIRE(p.apvts.getParameter("mute1") != nullptr);
    setValue(p, "mute1", 1.f);
    setValue(p, "mute2", 1.f);
    p.prepareToPlay(48000., block);

    const auto render = [&]
    {
        constexpr int64_t end = 50 * block;
        const std::vector<float> input(static_cast<size_t>(end), 0.25f);
        const auto out = runPlaying(p, nullptr, input, 0, end, block);
        return std::pair{ channelOf(out, block, end, 0).back(), channelOf(out, block, end, 1).back() };
    };
    const auto [defaultL, defaultR] = render();
    CHECK(defaultL == 0.25f);
    CHECK(defaultR == 0.25f);
    setValue(p, "dryPan", -100.f);
    setValue(p, ids::dryGain, 20.f * std::log10(0.43f));
    const auto [changedL, changedR] = render();
    CHECK_THAT(changedL, WithinAbs(0.1075, 1e-5));
    CHECK_THAT(changedR, WithinAbs(0., 1e-6));
    setValue(p, "muteDry", 1.f);
    const auto [mutedL, mutedR] = render();
    CHECK(mutedL == 0.f);
    CHECK(mutedR == 0.f);
}

TEST_CASE("Plugin: Solo automation uses the existing Tracks Mute ramp")
{
    constexpr int block = 512;
    constexpr int64_t change = 50 * block, end = change + 3 * block;
    const std::vector<float> input(static_cast<size_t>(end), 0.25f);
    const auto render = [&](const char* automation)
    {
        DoubleGeneratorProcessor p;
        REQUIRE(p.apvts.getParameter(automation) != nullptr);
        setValue(p, "mute1", 1.f);
        setValue(p, "mute2", 1.f);
        p.prepareToPlay(48000., block);
        runPlaying(p, nullptr, input, 0, change, block);
        setValue(p, automation, 1.f);
        return runPlaying(p, nullptr, input, change, end, block);
    };
    const auto solo = render("solo1");
    CHECK(solo == render("muteDry"));
    CHECK(solo[2 * 479] > 0.f);
    CHECK(solo[2 * 479] < 0.25f);
    CHECK(solo.back() == 0.f);
}

TEST_CASE("Plugin: playhead jump")
{
    constexpr double sr = 48000.0;
    constexpr int64_t jump = 96000, end = 144000;

    const std::vector<float> signal = syllableSignal(sr, end);


    // a: plays from 0, then the transport jumps to 96000. b: starts at 96000 with a different block size.
    DoubleGeneratorProcessor a, b;
    a.prepareToPlay(sr, 512);
    b.prepareToPlay(sr, 512);
    TestPlayHead headA, headB;

    const auto beforeJump = runPlaying(a, &headA, signal, 0, 20 * 512, 512);
    const auto outA = runPlaying(a, &headA, signal, jump, end, 512);
    const auto outB = runPlaying(b, &headB, signal, jump, end, 256);

    // Compare per absolute position (blocks interleave channels differently, so de-interleave first).
    auto deinterleave = [](const std::vector<float>& v, int block, int64_t total)
    {
        std::vector<float> l, r;
        size_t idx = 0;
        for (int64_t pos = 0; pos < total; pos += block)
        {
            const auto n = static_cast<size_t>(std::min<int64_t>(block, total - pos));
            l.insert(l.end(), v.begin() + static_cast<std::ptrdiff_t>(idx), v.begin() + static_cast<std::ptrdiff_t>(idx + n));
            r.insert(r.end(), v.begin() + static_cast<std::ptrdiff_t>(idx + n), v.begin() + static_cast<std::ptrdiff_t>(idx + 2 * n));
            idx += 2 * n;
        }
        l.insert(l.end(), r.begin(), r.end());
        return l;
    };
    const auto chA = deinterleave(outA, 512, end - jump);
    const auto chB = deinterleave(outB, 256, end - jump);
    REQUIRE(chA.size() == chB.size());

    // a still plays out the pre-jump audio for jumpTailSamples(), then matches b exactly.
    const auto perChannel = static_cast<size_t>(end - jump);
    const auto tailEnd = static_cast<size_t>(a.jumpTailSamples());
    REQUIRE(tailEnd < perChannel);
    bool allFinite = true, equal = true;
    double energy = 0.0;
    for (size_t i = 0; i < chA.size(); ++i)
    {
        allFinite = allFinite && std::isfinite(chA[i]) && std::isfinite(chB[i]);
        if (i % perChannel >= tailEnd)
            equal = equal && chA[i] == chB[i];
        energy += static_cast<double>(chA[i]) * chA[i];
    }
    for (float v : beforeJump)
        allFinite = allFinite && std::isfinite(v);

    CHECK(allFinite);
    CHECK(equal);
    CHECK(energy > 1.0);
    // Output is delayed by the latency: right after the jump the engine has no history yet.
    bool silentStart = true;
    for (size_t i = 0; i < 1000; ++i)
        silentStart = silentStart && chA[i] == 0.0f;
    CHECK(silentStart);
}

TEST_CASE("Plugin: playhead jitter does not reset")
{
    constexpr double sr = 48000.0;
    constexpr int64_t end = 96000;
    constexpr int block = 512;
    const std::vector<float> signal = syllableSignal(sr, end);

    DoubleGeneratorProcessor jittered, reference;
    jittered.prepareToPlay(sr, block);
    reference.prepareToPlay(sr, block);
    TestPlayHead head;

    // ±10 samples per block; the first block reports the exact start so transport start does not reset.
    const auto jitter = [](int64_t blockIndex)
    { return blockIndex == 0 ? int64_t{ 0 } : static_cast<int64_t>(std::lround(10.0f * dbl::randSigned(3, blockIndex, 0))); };

    const auto outJittered = runPlaying(jittered, &head, signal, 0, end, block, jitter);
    const auto outFree = runPlaying(reference, nullptr, signal, 0, end, block);

    REQUIRE(outJittered.size() == outFree.size());
    bool equal = true;
    double energy = 0.0;
    for (size_t i = 0; i < outFree.size(); ++i)
    {
        equal = equal && outJittered[i] == outFree[i];
        energy += static_cast<double>(outFree[i]) * outFree[i];
    }
    CHECK(equal);
    CHECK(energy > 1.0);
}

TEST_CASE("Plugin: loop jump keeps pre-jump audio without clicks")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t loopEnd = 150 * block, after = 30000;

    // The loop start is silent for 0.25 s, as is typical for a cycle region.
    std::vector<float> signal(12000, 0.0f);
    const auto syl = syllableSignal(sr, loopEnd + after);
    signal.insert(signal.end(), syl.begin(), syl.end());
    signal.resize(static_cast<size_t>(loopEnd + after));
    std::vector<float> silentAfterEnd = signal;
    std::fill(silentAfterEnd.begin() + loopEnd, silentAfterEnd.end(), 0.0f);

    // Channel `ch` of a runPlaying result over `total` samples in blocks of `b`.
    auto channel = [](const std::vector<float>& v, int b, int64_t total, int ch)
    {
        std::vector<float> c;
        size_t idx = 0;
        for (int64_t pos = 0; pos < total; pos += b)
        {
            const auto n = static_cast<size_t>(std::min<int64_t>(b, total - pos));
            const auto first = v.begin() + static_cast<std::ptrdiff_t>(idx + static_cast<size_t>(ch) * n);
            c.insert(c.end(), first, first + static_cast<std::ptrdiff_t>(n));
            idx += 2 * n;
        }
        return c;
    };

    DoubleGeneratorProcessor looped, refZero, refReal, twice;
    for (auto* p : { &looped, &refZero, &refReal, &twice })
        p->prepareToPlay(sr, block);
    const auto L = static_cast<size_t>(looped.getLatencySamples());
    TestPlayHead h1, h2, h3, h4;

    const auto pre = runPlaying(looped, &h1, signal, 0, loopEnd, block);
    const auto post = runPlaying(looped, &h1, signal, 0, after, block);
    const auto outZero = runPlaying(refZero, &h2, silentAfterEnd, 0, loopEnd + after, block);
    const auto outReal = runPlaying(refReal, &h3, signal, 0, loopEnd + after, block);
    // jump again while the first tail is still playing
    runPlaying(twice, &h4, signal, 0, loopEnd, block);
    const auto between = runPlaying(twice, &h4, signal, 0, 4 * block, block);
    const auto postTwice = runPlaying(twice, &h4, signal, 0, after, block);

    double refStep = 0.0, energyBeforeTail = 0.0;
    size_t firstRealMismatch = L;
    bool equalZero = true, finite = true;
    double worstStep = 0.0, worstStepTwice = 0.0;
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto a = channel(pre, block, loopEnd, ch);
        const auto b = channel(post, block, after, ch);
        const auto c = channel(postTwice, block, after, ch);
        const auto z = channel(outZero, block, loopEnd + after, ch);
        const auto r = channel(outReal, block, loopEnd + after, ch);

        for (size_t i = 1; i < r.size(); ++i)
            refStep = std::max(refStep, static_cast<double>(std::abs(r[i] - r[i - 1])));
        float prevB = a.back(), prevC = channel(between, block, 4 * block, ch).back();
        for (size_t i = 0; i < b.size(); ++i)
        {
            finite = finite && std::isfinite(b[i]) && std::isfinite(c[i]);
            worstStep = std::max(worstStep, static_cast<double>(std::abs(b[i] - prevB)));
            worstStepTwice = std::max(worstStepTwice, static_cast<double>(std::abs(c[i] - prevC)));
            prevB = b[i];
            prevC = c[i];
        }
        for (size_t i = 0; i < L; ++i)
        {
            const auto abs = static_cast<size_t>(loopEnd) + i;
            equalZero = equalZero && b[i] == z[abs];
            if (b[i] != r[abs])
                firstRealMismatch = std::min(firstRealMismatch, i);
            energyBeforeTail += static_cast<double>(b[i]) * b[i];
        }
    }

    INFO("first mismatch vs uninterrupted render " << firstRealMismatch << ", max step " << worstStep << " / "
                                                   << worstStepTwice << ", reference max step " << refStep);
    CHECK(finite);
    CHECK(energyBeforeTail > 1.0);
    CHECK(equalZero);                  // the pre-jump double plays out exactly
    CHECK(firstRealMismatch >= L / 4); // and matches an uninterrupted render until post-jump input matters
    CHECK(worstStep <= refStep * 1.5 + 1e-3);
    CHECK(worstStepTwice <= refStep * 1.5 + 1e-3);
}

TEST_CASE("Plugin: jump tail covers worst-case shift")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t loopEnd = 150 * block, after = 30000;
    const std::vector<float> signal = syllableSignal(sr, loopEnd + after);
    std::vector<float> silentAfterEnd = signal;
    std::fill(silentAfterEnd.begin() + loopEnd, silentAfterEnd.end(), 0.0f);

    // Variation 0: the shift follows the per-phrase target, so some seeds sit close to the +60 ms limit.
    size_t beyondShortTail = 0; // samples of pre-jump double the former latency + 2048 tail would have cut
    size_t lastContent = 0;
    for (int seed = 1; seed <= 24; ++seed)
    {
        DoubleGeneratorProcessor looped, refZero;
        for (auto* p : { &looped, &refZero })
        {
            loadLegacyState(*p); // legacy Single alone allows the full 60 ms shift
            setValue(*p, ids::timing, 60.f);
            setValue(*p, ids::variation, 0.f);
            setValue(*p, ids::stretchLimit, 30.f);
            setValue(*p, ids::seed, static_cast<float>(seed));
            p->prepareToPlay(sr, block);
        }
        const auto L = static_cast<size_t>(looped.getLatencySamples());
        const auto tail = static_cast<size_t>(looped.jumpTailSamples());
        const auto fadeLen = static_cast<size_t>(std::lround(0.005 * sr));
        REQUIRE(tail == L + 2880 + 1440 + fadeLen);

        TestPlayHead h1, h2;
        runPlaying(looped, &h1, signal, 0, loopEnd, block);
        // loop back to 0 with silent input, so the output after the jump is the tail alone
        const auto post = runPlaying(looped, &h1, silentAfterEnd, loopEnd, loopEnd + after, block,
                                     [](int64_t) { return -loopEnd; });
        const auto outZero = runPlaying(refZero, &h2, silentAfterEnd, 0, loopEnd + after, block);

        bool equal = true;
        float residual = 0.0f;
        for (int64_t pos = 0, idx = 0; pos < after; pos += block)
        {
            const auto n = static_cast<size_t>(std::min<int64_t>(block, after - pos));
            for (size_t ch = 0; ch < 2; ++ch)
                for (size_t i = 0; i < n; ++i)
                {
                    const auto rel = static_cast<size_t>(pos) + i;
                    const float b = post[static_cast<size_t>(idx) + ch * n + i];
                    const float z = outZero[2 * static_cast<size_t>(loopEnd) + static_cast<size_t>(idx) + ch * n + i];
                    if (rel + fadeLen < tail)
                        equal = equal && b == z;
                    if (rel >= tail)
                        residual = std::max(residual, std::abs(z));
                    if (z != 0.0f)
                        lastContent = std::max(lastContent, rel);
                    if (rel >= L + 2048 && rel + fadeLen < tail && z != 0.0f)
                        ++beyondShortTail;
                }
            idx += 2 * static_cast<int64_t>(n);
        }
        INFO("seed " << seed << ": residual after tail " << residual);
        CHECK(equal);           // the whole pre-jump double plays out unchanged until the final fade
        CHECK(residual == 0.0f); // and nothing of it is left after the tail
    }
    INFO("samples beyond the former latency + 2048 tail: " << beyondShortTail << ", last content at L + "
                                                            << static_cast<int64_t>(lastContent) - 19200);
    CHECK(beyondShortTail > 0);
}

TEST_CASE("Plugin: no stale double after bypass or reset")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t pause = 60 * block, resume = pause + 8 * block, end = resume + 24000;
    // Input is silent from `pause` on, so any output after resuming can only be stale pre-pause audio.
    std::vector<float> signal = syllableSignal(sr, end);
    std::fill(signal.begin() + pause, signal.end(), 0.0f);

    auto allZero = [](const std::vector<float>& v, size_t count)
    {
        for (size_t i = 0; i < count; ++i)
            if (v[i] != 0.0f)
                return false;
        return true;
    };

    SECTION("bypass while the transport keeps playing")
    {
        DoubleGeneratorProcessor p;
        loadLegacyState(p);
        p.prepareToPlay(sr, block);
        const auto L = static_cast<size_t>(p.getLatencySamples());
        TestPlayHead head;
        const auto before = runPlaying(p, &head, signal, 0, pause, block);
        REQUIRE(! allZero(before, before.size()));

        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        for (int64_t pos = pause; pos < resume; pos += block)
        {
            buffer.clear();
            head.time = pos;
            p.processBlockBypassed(buffer, midi);
        }

        // Bypass is part of the same delayed timeline: the engine kept hearing the input, so after the 5 ms
        // fade from the delayed dry the output is exactly the uninterrupted wet, and it drains to silence
        // once the silent input has passed through the latency and the tail.
        const auto after = runPlaying(p, &head, signal, resume, end, block);
        DoubleGeneratorProcessor reference;
        loadLegacyState(reference);
        reference.prepareToPlay(sr, block);
        TestPlayHead refHead;
        const auto wet = runPlaying(reference, &refHead, signal, 0, end, block);
        const auto fadeLen = static_cast<size_t>(std::lround(0.005 * sr));
        REQUIRE(after.size() >= 2 * L);
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto got = channelOf(after, block, end - resume, ch);
            const auto ref = channelOf(wet, block, end, ch);
            const auto first = static_cast<size_t>(resume);
            REQUIRE(got.size() == static_cast<size_t>(end - resume));
            CHECK(got.front() == signal[first - L]); // starts on the delayed dry, no jump at the switch
            bool equal = true, silent = true, energy = false;
            for (size_t i = fadeLen; i < got.size(); ++i)
            {
                equal = equal && got[i] == ref[first + i];
                energy = energy || got[i] != 0.0f;
                if (first + i >= static_cast<size_t>(pause) + static_cast<size_t>(p.jumpTailSamples()))
                    silent = silent && got[i] == 0.0f;
            }
            CHECK(equal);
            CHECK(energy);
            CHECK(silent);
        }
    }

    SECTION("host reset, transport continuing")
    {
        DoubleGeneratorProcessor p;
        p.prepareToPlay(sr, block);
        const auto L = static_cast<size_t>(p.getLatencySamples());
        TestPlayHead head;
        runPlaying(p, &head, signal, 0, pause, block);
        p.reset();
        const auto after = runPlaying(p, &head, signal, pause, end, block);
        CHECK(allZero(after, 2 * L));
    }

    SECTION("host reset without a playhead")
    {
        DoubleGeneratorProcessor p;
        p.prepareToPlay(sr, block);
        const auto L = static_cast<size_t>(p.getLatencySamples());
        runPlaying(p, nullptr, signal, 0, pause, block);
        p.reset();
        const auto after = runPlaying(p, nullptr, signal, pause, end, block);
        CHECK(allZero(after, 2 * L));
    }
}

TEST_CASE("Plugin: persistent small playhead offset resyncs")
{
    constexpr double sr = 48000.0;
    constexpr int block = 1024;
    const std::vector<float> signal = syllableSignal(sr, 20 * block);
    const auto seek = [](int64_t blockIndex) { return blockIndex >= 10 ? int64_t{ 500 } : int64_t{ 0 }; };

    DoubleGeneratorProcessor three, four;
    three.prepareToPlay(sr, block);
    four.prepareToPlay(sr, block);
    TestPlayHead h3, h4;
    runPlaying(three, &h3, signal, 0, 13 * block, block, seek); // offset seen in 3 blocks
    runPlaying(four, &h4, signal, 0, 14 * block, block, seek);  // offset seen in 4 blocks
    CHECK(three.enginePosition() == 13 * block);
    CHECK(four.enginePosition() == 14 * block + 500);
}

namespace
{
double rms(const std::vector<float>& v, size_t from, size_t to)
{
    double sum = 0.0;
    for (size_t i = from; i < to; ++i)
        sum += static_cast<double>(v[i]) * v[i];
    return std::sqrt(sum / static_cast<double>(std::max<size_t>(1, to - from)));
}

double maxStep(const std::vector<float>& v, size_t from, size_t to)
{
    double step = 0.0;
    for (size_t i = std::max<size_t>(from, 1); i < to; ++i)
        step = std::max(step, static_cast<double>(std::abs(v[i] - v[i - 1])));
    return step;
}
} // namespace

TEST_CASE("Plugin: loops shorter than the latency keep playing")
{
    constexpr double sr = 48000.0;
    constexpr int64_t lap = 6000; // 125 ms: 25 cycles of 200 Hz, so the looped input is one continuous tone
    constexpr int64_t laps = 14, end = lap * laps;

    std::vector<float> signal(static_cast<size_t>(end));
    for (size_t i = 0; i < signal.size(); ++i)
        signal[i] = 0.4f * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 200.0 * static_cast<double>(i) / sr));

    for (const bool dual : { false, true })
        for (const int block : { 250, 500, 1000 })
        {
            INFO("dual " << dual << ", block " << block);
            DoubleGeneratorProcessor looped, reference;
            for (auto* p : { &looped, &reference })
            {
                setValue(*p, ids::dual, dual ? 1.f : 0.f);
                p->prepareToPlay(sr, block);
            }
            TestPlayHead head;
            const auto wrap = [&](int64_t blockIndex) { return -(blockIndex * block / lap) * lap; };
            const auto out = runPlaying(looped, &head, signal, 0, end, block, wrap);
            const auto free = runPlaying(reference, nullptr, signal, 0, end, block);

            const auto L = static_cast<size_t>(looped.getLatencySamples());
            REQUIRE(out.size() == free.size());
            CHECK(looped.enginePosition() == end); // the engine clock never followed the loop back
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto got = channelOf(out, block, end, ch);
                const auto ref = channelOf(free, block, end, ch);
                CHECK(std::equal(got.begin(), got.end(), ref.begin(), ref.end())); // looping a continuous tone is playing on
                const size_t warm = L + 4 * static_cast<size_t>(lap);
                for (size_t from = warm; from + lap <= got.size(); from += static_cast<size_t>(lap))
                {
                    INFO("lap starting at " << from);
                    const double r = rms(ref, from, from + lap);
                    REQUIRE(r > 0.05);
                    CHECK(rms(got, from, from + lap) > 0.5 * r);
                    CHECK(maxStep(got, from, from + lap) <= maxStep(ref, from, from + lap) * 1.5 + 1e-3);
                }
            }
        }
}

TEST_CASE("Plugin: only a backwards jump shorter than the latency is a loop wrap")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    const std::vector<float> signal = syllableSignal(sr, 80000);

    auto engineAfterJump = [&](int64_t back, int64_t jitterAfter)
    {
        DoubleGeneratorProcessor p;
        p.prepareToPlay(sr, block);
        TestPlayHead head;
        runPlaying(p, &head, signal, 0, 40 * block, block);
        const int64_t next = 40 * block; // where the engine clock stands
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        buffer.clear();
        head.time = next - back + jitterAfter;
        p.processBlock(buffer, midi);
        return std::pair{ p.enginePosition(), head.time };
    };

    const auto L = int64_t{ 19200 };
    // wrap: the engine clock continues
    CHECK(engineAfterJump(6000, 0).first == 41 * block);
    CHECK(engineAfterJump(L - 1, 0).first == 41 * block);
    // a jump of the latency or more is a seek: the engine restarts at the host position
    auto seek = engineAfterJump(L, 0);
    CHECK(seek.first == seek.second + block);
    seek = engineAfterJump(30000, 0);
    CHECK(seek.first == seek.second + block);
    // forward jumps and small differences are not wraps
    seek = engineAfterJump(-30000, 0);
    CHECK(seek.first == seek.second + block);
    CHECK(engineAfterJump(0, 10).first == 41 * block);
    CHECK(engineAfterJump(-500, 0).first == 41 * block); // positive jitter inside the tolerance
}

TEST_CASE("Plugin: bypass keeps the engine warm and fades back to the wet")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t bypassFrom = 60 * block, resume = 66 * block, end = 150 * block;
    const std::vector<float> signal = syllableSignal(sr, end);

    for (const bool dual : { false, true })
    {
        INFO("dual " << dual);
        DoubleGeneratorProcessor p, reference;
        for (auto* q : { &p, &reference })
        {
            loadLegacyState(*q);
            setValue(*q, ids::dual, dual ? 1.f : 0.f);
            q->prepareToPlay(sr, block);
        }
        TestPlayHead head, refHead;
        const auto L = static_cast<size_t>(p.getLatencySamples());
        const auto wet = runPlaying(reference, &refHead, signal, 0, end, block);

        auto out = runPlaying(p, &head, signal, 0, bypassFrom, block);
        juce::AudioBuffer<float> buffer(2, block);
        juce::MidiBuffer midi;
        std::vector<float> bypassed;
        for (int64_t pos = bypassFrom; pos < resume; pos += block)
        {
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < block; ++i)
                    buffer.setSample(ch, i, signal[static_cast<size_t>(pos + i)]);
            head.time = pos;
            p.processBlockBypassed(buffer, midi);
            for (int i = 0; i < block; ++i)
                bypassed.push_back(buffer.getSample(1, i));
        }
        const auto resumed = runPlaying(p, &head, signal, resume, end, block);

        // bypassed: the input delayed by the latency, bit for bit
        for (size_t i = 0; i < bypassed.size(); ++i)
            REQUIRE(bypassed[i] == signal[static_cast<size_t>(bypassFrom) + i - L]);

        const auto fadeLen = static_cast<size_t>(std::lround(0.005 * sr));
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto got = channelOf(resumed, block, end - resume, ch);
            const auto ref = channelOf(wet, block, end, ch);
            const auto first = static_cast<size_t>(resume);
            CHECK(got.front() == signal[first - L]);
            // no step bigger than the wet itself has anywhere in the fade
            CHECK(maxStep(got, 0, fadeLen + 1) <= maxStep(ref, 0, ref.size()) * 1.5 + 1e-3);
            bool equal = true;
            for (size_t i = fadeLen; i < got.size(); ++i)
                equal = equal && got[i] == ref[first + i];
            CHECK(equal);
        }
    }
}

TEST_CASE("Plugin: a seek while bypassed returns no stale audio")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t pause = 60 * block, seekTo = 120 * block, end = seekTo + 40 * block;
    // a steady tone up to the pause, silence after: everything audible after the seek can only be stale
    std::vector<float> signal(static_cast<size_t>(end), 0.0f);
    for (size_t i = 0; i < static_cast<size_t>(pause); ++i)
        signal[i] = 0.3f * static_cast<float>(std::sin(2.0 * 3.14159265358979323846 * 200.0 * static_cast<double>(i) / sr));

    DoubleGeneratorProcessor p;
    p.prepareToPlay(sr, block);
    const auto L = static_cast<size_t>(p.getLatencySamples());
    TestPlayHead head;
    runPlaying(p, &head, signal, 0, pause, block);

    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    double oldDry = 0.0; // the delay line holds the tone until the transport jumps
    for (int i = 0; i < 4; ++i)
    {
        buffer.clear();
        head.time = pause + i * block;
        p.processBlockBypassed(buffer, midi);
        for (int ch = 0; ch < 2; ++ch)
            oldDry += static_cast<double>(buffer.getMagnitude(ch, 0, block));
    }
    REQUIRE(oldDry > 1.0);
    head.time = seekTo; // transport jumps while bypassed
    buffer.clear();
    p.processBlockBypassed(buffer, midi);
    CHECK(p.enginePosition() == seekTo + block);
    CHECK(buffer.getMagnitude(0, 0, block) == 0.0f); // the seek block returns none of the old dry
    CHECK(buffer.getMagnitude(1, 0, block) == 0.0f);

    // silent input from here on: every resumed sample, the first 5 ms fade included, is silent
    const auto after = runPlaying(p, &head, signal, seekTo + block, end, block);
    for (int ch = 0; ch < 2; ++ch)
    {
        const auto got = channelOf(after, block, end - seekTo - block, ch);
        REQUIRE(got.size() > L);
        CHECK(std::all_of(got.begin(), got.end(), [](float v) { return v == 0.0f; }));
    }

    // a host reset cancels a pending resume fade: no dry leaks into the next block
    DoubleGeneratorProcessor q;
    q.prepareToPlay(sr, block);
    TestPlayHead qHead;
    runPlaying(q, &qHead, signal, 0, pause, block);
    buffer.clear();
    qHead.time = pause;
    q.processBlockBypassed(buffer, midi); // a bypassed block, then the host resets and the plugin resumes
    q.reset();
    const auto resumed = runPlaying(q, &qHead, signal, pause + block, pause + 12 * block, block);
    CHECK(std::all_of(resumed.begin(), resumed.end(), [](float v) { return v == 0.0f; }));
}

TEST_CASE("Plugin: mono input to a stereo output duplicates the source")
{
    constexpr double sr = 48000.0;
    constexpr int block = 512;
    constexpr int64_t end = 60 * block;
    const std::vector<float> signal = syllableSignal(sr, end);

    for (const bool dual : { false, true })
        for (const bool bypass : { false, true })
        {
            INFO("dual " << dual << ", bypass " << bypass);
            DoubleGeneratorProcessor mono, stereo;
            juce::AudioProcessor::BusesLayout layout;
            layout.inputBuses.add(juce::AudioChannelSet::mono());
            layout.outputBuses.add(juce::AudioChannelSet::stereo());
            REQUIRE(mono.setBusesLayout(layout));
            REQUIRE(mono.getTotalNumInputChannels() == 1);
            REQUIRE(mono.getTotalNumOutputChannels() == 2);
            for (auto* p : { &mono, &stereo })
            {
                loadLegacyState(*p);
                setValue(*p, ids::dual, dual ? 1.f : 0.f);
                p->prepareToPlay(sr, block);
            }

            juce::AudioBuffer<float> a(2, block), b(2, block);
            juce::MidiBuffer midi;
            bool equal = true, same = true, energy = false;
            for (int64_t pos = 0; pos < end; pos += block)
            {
                for (int i = 0; i < block; ++i)
                {
                    const float x = signal[static_cast<size_t>(pos + i)];
                    a.setSample(0, i, x);
                    a.setSample(1, i, 0.75f); // whatever the host leaves in the missing input channel
                    b.setSample(0, i, x);
                    b.setSample(1, i, x);
                }
                if (bypass)
                {
                    mono.processBlockBypassed(a, midi);
                    stereo.processBlockBypassed(b, midi);
                }
                else
                {
                    mono.processBlock(a, midi);
                    stereo.processBlock(b, midi);
                }
                for (int i = 0; i < block; ++i)
                {
                    equal = equal && a.getSample(0, i) == b.getSample(0, i) && a.getSample(1, i) == b.getSample(1, i);
                    energy = energy || a.getSample(1, i) != 0.0f;
                    if (! dual)
                        same = same && a.getSample(0, i) == a.getSample(1, i);
                }
            }
            CHECK(equal);
            CHECK(energy);
            CHECK(same);
        }
}

TEST_CASE("Plugin: stopped transport does not queue waveform data for playback to resume")
{
    DoubleGeneratorProcessor p;
    p.prepareToPlay(48000, 512);
    TestPlayHead head;
    head.playing = false;
    p.setPlayHead(&head);
    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    buffer.clear();
    p.processBlock(buffer, midi);
    UiRecord record;
    REQUIRE(p.popUiRecord(record));
    CHECK(record.kind == UiRecord::Reset);
    CHECK_FALSE(p.popUiRecord(record));

    head.playing = true;
    p.processBlockBypassed(buffer, midi);
    CHECK(p.transportPlaying.load());
    head.playing = false;
    p.processBlockBypassed(buffer, midi);
    CHECK_FALSE(p.transportPlaying.load());
}

TEST_CASE("Plugin: a full telemetry queue preserves the reset before new history")
{
    DoubleGeneratorProcessor p;
    constexpr int block = 8192;
    p.prepareToPlay(48000, block);
    TestPlayHead head;
    p.setPlayHead(&head);
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    for (int i = 0; i < 256; ++i) // 8192 columns plus the initial reset fill the queue
    {
        buffer.clear();
        p.processBlock(buffer, midi);
        head.time += block;
    }
    head.time = 0;
    buffer.clear();
    p.processBlock(buffer, midi); // loop while the UI is still not reading
    p.clearUiRecords();
    head.time += block;
    buffer.clear();
    p.processBlock(buffer, midi);
    UiRecord record;
    REQUIRE(p.popUiRecord(record));
    CHECK(record.kind == UiRecord::Reset);
    REQUIRE(p.popUiRecord(record));
    CHECK(record.kind == UiRecord::Column);
}

TEST_CASE("Plugin: editor constructs")
{
    DoubleGeneratorProcessor p;
    std::unique_ptr<juce::AudioProcessorEditor> editor(p.createEditor());
    REQUIRE(editor != nullptr);
    CHECK(editor->getWidth() == 1000);
    CHECK(editor->getHeight() == 686);
    editor.reset();
}

TEST_CASE("Plugin: editor shows automated legacy routing until a mixer edit or full preset load")
{
    DoubleGeneratorProcessor p;
    loadLegacyState(p, "<PARAMETERS><PARAM id=\"dual\" value=\"1\"/>"
                       "<PARAM id=\"panL\" value=\"65\"/><PARAM id=\"panR\" value=\"31\"/>"
                       "<PARAM id=\"panLink\" value=\"0\"/></PARAMETERS>");
    DoubleGeneratorEditor editor(p);
    const auto slider = [&](const char* id) -> juce::Slider&
    {
        auto* control = dynamic_cast<juce::Slider*>(editor.findChildWithID(id));
        REQUIRE(control != nullptr);
        return *control;
    };
    CHECK(p.usesLegacyRouting());
    CHECK(slider(ids::pan1).getValue() == -65.f);
    CHECK(slider(ids::pan2).getValue() == 31.f);
    setValue(p, ids::panL, 45.f);
    setValue(p, ids::panR, 58.f);
    setValue(p, ids::dryGain, -17.f);
    CHECK(slider(ids::pan1).getValue() == -45.f);
    CHECK(slider(ids::pan2).getValue() == 58.f);
    CHECK_THAT(slider(ids::dryGain).getValue(), WithinAbs(-17., 1e-5));
    SECTION("Mixer edit retains the automated mix")
    {
        editor.knobSlider(ids::timing).setValue(22.f, juce::sendNotificationSync);
        CHECK(p.usesLegacyRouting());
        slider(ids::gain1).setValue(-10.f, juce::sendNotificationSync);
        CHECK_FALSE(p.usesLegacyRouting());
        CHECK(valueOf(p, ids::pan1) == -45.f);
        CHECK(valueOf(p, ids::pan2) == 58.f);
        CHECK_THAT(valueOf(p, ids::dryGain), WithinAbs(-17., 1e-5));
        CHECK_THAT(valueOf(p, ids::gain1), WithinAbs(-10., 1e-5));
        CHECK_THAT(valueOf(p, ids::gain2), WithinAbs(-6., 1e-5));
    }
    SECTION("Factory preset selection recalls the preset's mix")
    {
        editor.stepPreset(1);
        CHECK_FALSE(p.usesLegacyRouting());
        CHECK(slider(ids::pan1).getValue() == -75.f);
        CHECK(slider(ids::pan2).getValue() == 75.f);
        CHECK(slider(ids::dryGain).getValue() == 0.f);
    }
}
