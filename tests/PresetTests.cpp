#include "Parameters.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "PresetManager.h"
#include "Strings.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#if JUCE_WINDOWS && ! JUCE_MODAL_LOOPS_PERMITTED
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

namespace ids = dbl::plugin::ids;
using Catch::Matchers::WithinAbs;
using dbl::plugin::Lang;
using dbl::plugin::PresetInfo;
using dbl::plugin::PresetManager;
using dbl::plugin::tr;

namespace
{
constexpr size_t factoryCount = 16;

// a fresh directory under the system temp folder, removed afterwards
struct TempDir
{
    TempDir()
        : dir(PresetManager::defaultUserDir().getSiblingFile(juce::Uuid().toString()))
    {
        dir.createDirectory();
    }
    ~TempDir() { dir.deleteRecursively(); }

    juce::File dir;
};

// Runs the message loop for `ms` milliseconds (JUCE's own dispatch loop needs modal loops, which are off here).
void pumpMessages(int ms)
{
#if JUCE_MODAL_LOOPS_PERMITTED
    juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);
#elif JUCE_WINDOWS
    const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32>(ms);
    while (juce::Time::getMillisecondCounter() < end)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        juce::Thread::sleep(1);
    }
#else
    #error "no message pump for this platform"
#endif
}

float valueOf(const DoubleGeneratorProcessor& p, const char* id)
{
    return p.apvts.getRawParameterValue(id)->load();
}

void setValue(DoubleGeneratorProcessor& p, const char* id, float v)
{
    auto* param = p.apvts.getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1(v));
}

struct Expected
{
    const char* name;
    std::map<std::string, double> values;
};

// the Global Constraints table
const std::vector<Expected>& factoryTable()
{
    static const std::vector<Expected> table = {
        { "Natural", { { ids::timing, 30 }, { ids::minOffset, 12 }, { ids::variation, 60 }, { ids::stretchLimit, 12 },
                       { ids::sensitivity, 50 }, { ids::minSegment, 90 }, { ids::silenceThreshold, -50 },
                       { ids::pitchVar, 12 }, { ids::volumeVar, 1.0f }, { ids::outputGain, 0 } } },
        { "Tight", { { ids::timing, 18 }, { ids::minOffset, 8 }, { ids::variation, 40 }, { ids::stretchLimit, 8 },
                     { ids::sensitivity, 50 }, { ids::minSegment, 90 }, { ids::silenceThreshold, -50 },
                     { ids::pitchVar, 8 }, { ids::volumeVar, 0.5f }, { ids::outputGain, 0 } } },
        { "Subtle", { { ids::timing, 15 }, { ids::minOffset, 10 }, { ids::variation, 30 }, { ids::stretchLimit, 6 },
                      { ids::sensitivity, 50 }, { ids::minSegment, 90 }, { ids::silenceThreshold, -50 },
                      { ids::pitchVar, 5 }, { ids::volumeVar, 0.5f }, { ids::outputGain, 0 } } },
        { "Loose", { { ids::timing, 50 }, { ids::minOffset, 20 }, { ids::variation, 80 }, { ids::stretchLimit, 20 },
                     { ids::sensitivity, 50 }, { ids::minSegment, 90 }, { ids::silenceThreshold, -50 },
                     { ids::pitchVar, 18 }, { ids::volumeVar, 2.0f }, { ids::outputGain, 0 } } },
        { "Fast rap", { { ids::timing, 20 }, { ids::minOffset, 10 }, { ids::variation, 50 }, { ids::stretchLimit, 15 },
                        { ids::sensitivity, 70 }, { ids::minSegment, 60 }, { ids::silenceThreshold, -50 },
                        { ids::pitchVar, 8 }, { ids::volumeVar, 1.0f }, { ids::outputGain, 0 } } },
        { "Wide chorus", { { ids::timing, 40 }, { ids::minOffset, 25 }, { ids::variation, 70 }, { ids::stretchLimit, 12 },
                           { ids::sensitivity, 50 }, { ids::minSegment, 90 }, { ids::silenceThreshold, -50 },
                           { ids::pitchVar, 25 }, { ids::volumeVar, 1.5f }, { ids::outputGain, 0 } } },
        { "factory:PopLead", { { ids::timing, 22 }, { ids::minOffset, 9 }, { ids::variation, 45 }, { ids::stretchLimit, 9 },
                               { ids::sensitivity, 58 }, { ids::minSegment, 80 }, { ids::silenceThreshold, -52 },
                               { ids::pitchVar, 9 }, { ids::volumeVar, 0.75 }, { ids::outputGain, 0 } } },
        { "factory:AiryBacks", { { ids::timing, 38 }, { ids::minOffset, 16 }, { ids::variation, 75 }, { ids::stretchLimit, 14 },
                                { ids::sensitivity, 42 }, { ids::minSegment, 135 }, { ids::silenceThreshold, -58 },
                                { ids::pitchVar, 21 }, { ids::volumeVar, 1.75 }, { ids::outputGain, 0 } } },
        { "factory:LongNotes", { { ids::timing, 26 }, { ids::minOffset, 14 }, { ids::variation, 35 }, { ids::stretchLimit, 6 },
                                { ids::sensitivity, 30 }, { ids::minSegment, 230 }, { ids::silenceThreshold, -54 },
                                { ids::pitchVar, 14 }, { ids::volumeVar, 0.65 }, { ids::outputGain, 0 } } },
        { "factory:SpokenWord", { { ids::timing, 16 }, { ids::minOffset, 6 }, { ids::variation, 35 }, { ids::stretchLimit, 7 },
                                 { ids::sensitivity, 65 }, { ids::minSegment, 70 }, { ids::silenceThreshold, -46 },
                                 { ids::pitchVar, 3 }, { ids::volumeVar, 0.4 }, { ids::outputGain, 0 } } },
        { "factory:QuietVoice", { { ids::timing, 24 }, { ids::minOffset, 10 }, { ids::variation, 55 }, { ids::stretchLimit, 10 },
                                 { ids::sensitivity, 62 }, { ids::minSegment, 105 }, { ids::silenceThreshold, -65 },
                                 { ids::pitchVar, 7 }, { ids::volumeVar, 1.25 }, { ids::outputGain, 0 } } },
        { "factory:TimingOnly", { { ids::timing, 28 }, { ids::minOffset, 12 }, { ids::variation, 65 }, { ids::stretchLimit, 12 },
                                 { ids::sensitivity, 55 }, { ids::minSegment, 85 }, { ids::silenceThreshold, -50 },
                                 { ids::pitchVar, 0 }, { ids::volumeVar, 0 }, { ids::outputGain, 0 } } },
    };
    return table;
}

void checkValues(const DoubleGeneratorProcessor& p, const std::map<std::string, double>& values)
{
    REQUIRE(values.size() == 10);
    for (const auto& [id, v] : values)
    {
        INFO(id);
        CHECK_THAT(valueOf(p, id.c_str()), WithinAbs(v, 1.0e-3));
    }
}

const PresetInfo* find(const std::vector<PresetInfo>& list, const juce::String& name)
{
    const auto it = std::find_if(list.begin(), list.end(), [&](const PresetInfo& i) { return i.name == name; });
    return it != list.end() ? &*it : nullptr;
}

void restoreLegacy(DoubleGeneratorProcessor& p)
{
    juce::MemoryBlock state;
    p.getStateInformation(state);
    auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(xml != nullptr);
    xml->setAttribute("legacyRouting", true);
    juce::AudioProcessor::copyXmlToBinary(*xml, state);
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(p.usesLegacyRouting());
}

std::vector<juce::String> userNames(const std::vector<PresetInfo>& list)
{
    std::vector<juce::String> names;
    for (const auto& i : list)
        if (! i.factory)
            names.push_back(i.name);
    return names;
}
} // namespace

TEST_CASE("Presets: factory list and values")
{
    TempDir temp;
    DoubleGeneratorProcessor p;
    PresetManager pm(p, temp.dir);

    // the defaults are the Natural preset
    CHECK(pm.currentName() == "Natural");
    CHECK_FALSE(pm.isModified());

    const auto list = pm.list();
    const auto& table = factoryTable();
    REQUIRE(list.size() == factoryCount);
    for (size_t i = 0; i < table.size(); ++i)
    {
        INFO(table[i].name);
        CHECK(list[i].name == table[i].name);
        CHECK(list[i].factory);
        CHECK(list[i].file == juce::File());
    }

    setValue(p, ids::seed, 1234.0f);
    REQUIRE(pm.load(list[3]));
    CHECK(pm.currentName() == "Loose");
    checkValues(p, table[3].values);
    CHECK(valueOf(p, ids::seed) == 1234.0f);
    CHECK_FALSE(pm.isModified());

    for (size_t i = 0; i < table.size(); ++i)
    {
        INFO(table[i].name);
        setValue(p, ids::dual, 0.f);
        setValue(p, ids::panLink, 1.f);
        for (const auto* id : { ids::muteDry, ids::mute1, ids::mute2, ids::soloDry, ids::solo1, ids::solo2 })
            setValue(p, id, 1.f);
        REQUIRE(pm.load(list[i]));
        checkValues(p, table[i].values);
        CHECK(valueOf(p, ids::dual) == 1.f);
        CHECK(valueOf(p, ids::panLink) == 0.f);
        CHECK(valueOf(p, ids::dryPan) == 0.f);
        CHECK(valueOf(p, ids::dryGain) == 0.f);
        CHECK(valueOf(p, ids::pan1) == -75.f);
        CHECK(valueOf(p, ids::pan2) == 75.f);
        CHECK_THAT(valueOf(p, ids::gain1), WithinAbs(-6.0206, 1e-4));
        CHECK_THAT(valueOf(p, ids::gain2), WithinAbs(-6.0206, 1e-4));
        for (const auto* id : { ids::muteDry, ids::mute1, ids::mute2 })
            CHECK(valueOf(p, id) == 0.f);
        for (const auto* id : { ids::soloDry, ids::solo1, ids::solo2 })
            CHECK(valueOf(p, id) == 1.f);
        CHECK(valueOf(p, ids::seed) == 1234.0f);
        CHECK_FALSE(pm.isModified());
    }

    const char* keys[] = { "Natural", "Tight", "Subtle", "Loose", "FastRap", "WideChorus" };
    for (size_t i = 0; i < std::size(keys); ++i)
        for (const Lang lang : { Lang::EN, Lang::RU, Lang::ES })
            CHECK(PresetManager::displayName(list[i], lang) == tr(lang, std::string("preset.name.") + keys[i]));

    const char* names[][3] = {
        { "Pop lead", "Поп-вокал", "Voz pop" },
        { "Airy backing vocals", "Воздушный бэк-вокал", "Coros aéreos" },
        { "Long notes", "Длинные ноты", "Notas largas" },
        { "Spoken word", "Разговорная речь", "Voz hablada" },
        { "Quiet vocal", "Тихий вокал", "Voz suave" },
        { "Timing only", "Только тайминг", "Solo tiempo" },
    };
    const Lang languages[] = { Lang::EN, Lang::RU, Lang::ES };
    for (size_t i = 0; i < std::size(names); ++i)
        for (size_t j = 0; j < std::size(languages); ++j)
            CHECK(PresetManager::displayName(list[i + std::size(keys)], languages[j])
                  == juce::String::fromUTF8(names[i][j]));

    // changing the seed is not a modification
    setValue(p, ids::seed, 77.0f);
    CHECK_FALSE(pm.isModified());
    CHECK(temp.dir.getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 0);
}

TEST_CASE("Presets: new factory mixes activate Tracks and reuse generation settings")
{
    DoubleGeneratorProcessor p;
    struct ExpectedMix
    {
        const char* id;
        const char* names[3];
        size_t generation;
        float level, pan, pitch, fine;
    };
    const ExpectedMix mixes[] = {
        { "factory:QuietDoubles", { "Quiet doubles", "Тихие даблы", "Dobles suaves" },
          0, -13.9794f, 60.f, 0.f, 0.f },
        { "factory:MonoDoubles", { "Two doubles in mono", "Два дабла в моно", "Dos dobles en mono" },
          1, -10.4576f, 0.f, 0.f, 0.f },
        { "factory:OctaveBacks", { "Octave backing vocals", "Октавные бэки", "Coros en octavas" },
          2, -13.9794f, 55.f, 12.f, 0.f },
        { "factory:MicroPitch", { "Micro pitch", "Микропитч", "Microafinación" },
          11, -9.11864f, 100.f, 0.f, 7.f },
    };
    const Lang languages[] = { Lang::EN, Lang::RU, Lang::ES };
    const auto list = p.presets.list();
    for (size_t i = 0; i < std::size(mixes); ++i)
    {
        const auto& mix = mixes[i];
        INFO(mix.id);
        REQUIRE(list.size() > factoryTable().size() + i);
        const auto& info = list[factoryTable().size() + i];
        REQUIRE(info.name == mix.id);
        for (size_t j = 0; j < std::size(languages); ++j)
            CHECK(PresetManager::displayName(info, languages[j]) == juce::String::fromUTF8(mix.names[j]));

        restoreLegacy(p);
        REQUIRE(p.presets.load(info));
        CHECK_FALSE(p.usesLegacyRouting());
        CHECK_FALSE(p.presets.isModified());
        checkValues(p, factoryTable()[mix.generation].values);
        CHECK(valueOf(p, ids::dual) == 1.f);
        CHECK(valueOf(p, ids::panLink) == 0.f);
        for (const auto* id : { ids::dryGain, ids::dryPan, ids::dryPitch, ids::dryFine, ids::muteDry,
                                ids::mute1, ids::mute2 })
            CHECK(valueOf(p, id) == 0.f);
        CHECK_THAT(valueOf(p, ids::gain1), WithinAbs(mix.level, 1e-4));
        CHECK_THAT(valueOf(p, ids::gain2), WithinAbs(mix.level, 1e-4));
        CHECK(valueOf(p, ids::pan1) == -mix.pan);
        CHECK(valueOf(p, ids::pan2) == mix.pan);
        CHECK(valueOf(p, ids::pitch1) == -mix.pitch);
        CHECK(valueOf(p, ids::pitch2) == mix.pitch);
        CHECK(valueOf(p, ids::fine1) == -mix.fine);
        CHECK(valueOf(p, ids::fine2) == mix.fine);
    }
}

TEST_CASE("Presets: save load round trip")
{
    TempDir temp;
    DoubleGeneratorProcessor p;
    PresetManager pm(p, temp.dir);
    const juce::String name = juce::String::fromUTF8("Мой дабл");

    setValue(p, ids::timing, 41.0f);
    setValue(p, ids::pitchVar, 33.0f);
    setValue(p, ids::volumeVar, 2.5f);
    setValue(p, ids::outputGain, -6.0f);
    CHECK(pm.isModified());
    REQUIRE(pm.saveUser(name));
    CHECK(pm.currentName() == name);
    CHECK_FALSE(pm.isModified());

    const auto file = temp.dir.getChildFile(name + ".dgpreset");
    REQUIRE(file.existsAsFile());
    {
        const auto xml = juce::XmlDocument::parse(file);
        REQUIRE(xml != nullptr);
        CHECK(xml->hasTagName("DoubleGeneratorPreset"));
        CHECK(xml->getStringAttribute("name") == name);
        CHECK(xml->getStringAttribute("version") == "2");
        int count = 0;
        for (auto* e : xml->getChildWithTagNameIterator("PARAM"))
        {
            ++count;
            CHECK(e->getStringAttribute("id") != ids::seed);
            CHECK(e->getStringAttribute("id") != ids::soloDry);
            CHECK(e->getStringAttribute("id") != ids::solo1);
            CHECK(e->getStringAttribute("id") != ids::solo2);
            CHECK(e->hasAttribute("value"));
        }
        CHECK(count == 27);
        CHECK(xml->getNumChildElements() == 27);
    }

    auto list = pm.list();
    REQUIRE(list.size() == factoryCount + 1);
    const PresetInfo* mine = find(list, name);
    REQUIRE(mine != nullptr);
    CHECK(mine->name == name); // the Cyrillic name survives the file system round trip
    CHECK_FALSE(mine->factory);
    CHECK(mine->file == file);

    setValue(p, ids::timing, 10.0f);
    setValue(p, ids::pitchVar, 3.0f);
    setValue(p, ids::seed, 99.0f);
    CHECK(pm.isModified());
    REQUIRE(pm.load(list.front()));
    REQUIRE(pm.load(*mine));
    CHECK(pm.currentName() == name);
    CHECK_THAT(valueOf(p, ids::timing), WithinAbs(41.0, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::pitchVar), WithinAbs(33.0, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::volumeVar), WithinAbs(2.5, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::outputGain), WithinAbs(-6.0, 1.0e-3));
    CHECK(valueOf(p, ids::seed) == 99.0f);
    CHECK_FALSE(pm.isModified());
    setValue(p, ids::timing, 20.0f);
    CHECK(pm.isModified());

    // overwrite keeps a single file with the new values
    REQUIRE(pm.saveUser(name));
    list = pm.list();
    CHECK(userNames(list).size() == 1);
    setValue(p, ids::timing, 5.0f);
    REQUIRE(pm.load(*find(list, name)));
    CHECK_THAT(valueOf(p, ids::timing), WithinAbs(20.0, 1.0e-3));

    // user presets follow the factory ones, sorted ignoring case
    REQUIRE(pm.saveUser("beta"));
    REQUIRE(pm.saveUser("  Alpha  ")); // trimmed
    REQUIRE(pm.saveUser("gamma"));
    list = pm.list();
    REQUIRE(list.size() == factoryCount + 4);
    for (size_t i = 0; i < factoryCount; ++i)
        CHECK(list[i].factory);
    CHECK(userNames(list) == std::vector<juce::String>{ "Alpha", "beta", "gamma", name });

    // overwriting with different letter case keeps the existing name and file
    setValue(p, ids::timing, 44.0f);
    REQUIRE(pm.saveUser("ALPHA"));
    CHECK(pm.currentName() == "Alpha");
    CHECK_FALSE(pm.isModified());
    list = pm.list();
    CHECK(userNames(list) == std::vector<juce::String>{ "Alpha", "beta", "gamma", name });
    CHECK(find(list, "Alpha")->file.getFileName() == "Alpha.dgpreset");
    setValue(p, ids::timing, 5.0f);
    REQUIRE(pm.load(*find(list, "Alpha")));
    CHECK_THAT(valueOf(p, ids::timing), WithinAbs(44.0, 1.0e-3));

    // invalid names are rejected and write nothing
    for (const char* bad : { "", "   ", "a/b", "a\\b", "a:b", "a?b", "a*b", "a\"b", "a<b", "a|b", "dot.", "Natural",
                             "fast RAP", "CON", "CON.txt", "nul.preset", "com1.x", "Lpt9", "Aux .a" })
    {
        INFO(bad);
        CHECK_FALSE(PresetManager::isValidUserName(bad));
        CHECK_FALSE(pm.saveUser(bad));
    }
    CHECK(pm.list().size() == factoryCount + 4);
    CHECK(PresetManager::isValidUserName(juce::String::fromUTF8("Дабл #2, тихий")));
    for (const char* good : { "CONCERT", "Console.1", "com10", "My.CON" })
    {
        INFO(good);
        CHECK(PresetManager::isValidUserName(good));
    }
}

TEST_CASE("Presets: new user files recall the complete mixer and leave Seed and Solo alone")
{
    DoubleGeneratorProcessor p;
    auto& pm = p.presets;
    const std::pair<const char*, float> mixer[] = {
        { ids::dual, 0.f }, { ids::panLink, 1.f }, { ids::dryGain, -9.f }, { ids::dryPan, 11.f },
        { ids::pan1, 38.f }, { ids::pan2, -70.f }, { ids::gain1, -18.567f }, { ids::gain2, 2.456f },
        { ids::muteDry, 1.f }, { ids::mute1, 1.f }, { ids::mute2, 1.f },
        { ids::dryPitch, 2.f }, { ids::dryFine, 25.f }, { ids::pitch1, -5.f }, { ids::fine1, -7.f },
        { ids::pitch2, 12.f }, { ids::fine2, 10.f }
    };
    for (const auto& [id, value] : mixer)
    {
        setValue(p, id, value);
        CHECK(pm.isModified());
    }
    REQUIRE(pm.saveUser("Full mixer"));
    setValue(p, ids::seed, 4242.f);
    setValue(p, ids::solo1, 1.f);
    setValue(p, ids::solo2, 1.f);
    CHECK_FALSE(pm.isModified());
    setValue(p, ids::dryFine, 26.f);
    CHECK(pm.isModified());
    restoreLegacy(p);
    CHECK(pm.currentName() == "Full mixer");
    const auto list = pm.list();
    const auto* saved = find(list, "Full mixer");
    REQUIRE(saved != nullptr);
    REQUIRE(pm.load(*saved));
    CHECK_FALSE(p.usesLegacyRouting());
    for (const auto& [id, value] : mixer)
    {
        INFO(id);
        CHECK_THAT(valueOf(p, id), WithinAbs(value, 1e-5));
    }
    CHECK(valueOf(p, ids::seed) == 4242.f);
    CHECK(valueOf(p, ids::solo1) == 1.f);
    CHECK(valueOf(p, ids::solo2) == 1.f);
    CHECK_FALSE(pm.isModified());
    REQUIRE(pm.deleteUser(*saved));
}

TEST_CASE("Presets: saving legacy routing captures the effective Tracks display without migration")
{
    DoubleGeneratorProcessor p;
    auto& pm = p.presets;
    const bool dual = GENERATE(false, true);
    setValue(p, ids::dual, dual ? 1.f : 0.f);
    restoreLegacy(p);
    setValue(p, ids::panLink, 1.f);
    setValue(p, ids::panL, 35.f);
    setValue(p, ids::panR, 60.f);
    setValue(p, ids::dryGain, -9.f);
    setValue(p, ids::dryPan, 21.f);
    setValue(p, ids::gain1, -23.f);
    setValue(p, ids::pitch1, -12.f);
    REQUIRE(pm.saveUser("Effective legacy mix"));
    CHECK(p.usesLegacyRouting());
    CHECK(valueOf(p, ids::dryPan) == 21.f);
    CHECK(valueOf(p, ids::pitch1) == -12.f);
    CHECK_FALSE(pm.isModified());
    setValue(p, ids::gain1, -37.f);
    CHECK_FALSE(pm.isModified());
    if (dual)
    {
        setValue(p, ids::panL, 40.f);
        CHECK(pm.isModified());
    }
    const auto list = pm.list();
    const auto* saved = find(list, "Effective legacy mix");
    REQUIRE(saved != nullptr);
    REQUIRE(pm.load(*saved));
    CHECK_FALSE(p.usesLegacyRouting());
    CHECK(valueOf(p, ids::dual) == (dual ? 1.f : 0.f));
    CHECK(valueOf(p, ids::panLink) == (dual ? 1.f : 0.f));
    CHECK(valueOf(p, ids::dryGain) == -9.f);
    CHECK(valueOf(p, ids::dryPan) == 0.f);
    CHECK(valueOf(p, ids::pan1) == (dual ? -35.f : 0.f));
    CHECK(valueOf(p, ids::pan2) == (dual ? 35.f : 60.f));
    CHECK(valueOf(p, ids::gain1) == (dual ? -6.f : 0.f));
    CHECK(valueOf(p, ids::gain2) == -6.f);
    CHECK(valueOf(p, ids::muteDry) == (dual ? 0.f : 1.f));
    CHECK(valueOf(p, ids::mute1) == 0.f);
    CHECK(valueOf(p, ids::mute2) == (dual ? 0.f : 1.f));
    CHECK(valueOf(p, ids::pitch1) == 0.f);
    CHECK_FALSE(pm.isModified());
    REQUIRE(pm.deleteUser(*saved));
}

TEST_CASE("Presets: old files leave routing alone even when they contain mixer IDs")
{
    TempDir temp;
    DoubleGeneratorProcessor p;
    const bool legacy = GENERATE(false, true);
    if (legacy)
        restoreLegacy(p);
    PresetManager pm(p, temp.dir);
    setValue(p, ids::dual, 1.f);
    setValue(p, ids::panL, 35.f);
    setValue(p, ids::dryGain, -9.f);
    setValue(p, ids::pan2, 38.f);
    setValue(p, ids::dryPitch, -4.f);
    setValue(p, ids::soloDry, 1.f);
    REQUIRE(temp.dir.getChildFile("odd.dgpreset")
                .replaceWithText("<DoubleGeneratorPreset name=\"odd\" version=\"1\">"
                                 "<PARAM id=\"timing\" value=\"44\"/>"
                                 "<PARAM id=\"dual\" value=\"0\"/>"
                                 "<PARAM id=\"panL\" value=\"5\"/>"
                                 "<PARAM id=\"panR\" value=\"5\"/>"
                                 "<PARAM id=\"panLink\" value=\"0\"/>"
                                 "<PARAM id=\"dryGain\" value=\"-60\"/>"
                                 "<PARAM id=\"dryPan\" value=\"-100\"/>"
                                 "<PARAM id=\"pan1\" value=\"-100\"/><PARAM id=\"pan2\" value=\"100\"/>"
                                 "<PARAM id=\"gain1\" value=\"-60\"/><PARAM id=\"gain2\" value=\"-60\"/>"
                                 "<PARAM id=\"muteDry\" value=\"0\"/><PARAM id=\"mute1\" value=\"0\"/>"
                                 "<PARAM id=\"mute2\" value=\"0\"/>"
                                 "<PARAM id=\"dryPitch\" value=\"12\"/><PARAM id=\"soloDry\" value=\"0\"/>"
                                 "</DoubleGeneratorPreset>"));
    REQUIRE(pm.load(*find(pm.list(), "odd")));
    CHECK(valueOf(p, ids::timing) == 44.0f);
    CHECK(p.usesLegacyRouting() == legacy);
    CHECK(valueOf(p, ids::dual) == 1.f);
    CHECK(valueOf(p, ids::panL) == 35.f);
    CHECK(valueOf(p, ids::dryGain) == -9.f);
    CHECK(valueOf(p, ids::pan2) == 38.f);
    CHECK(valueOf(p, ids::dryPitch) == -4.f);
    CHECK(valueOf(p, ids::soloDry) == 1.f);
    setValue(p, ids::dual, 0.f);
    setValue(p, ids::dryPitch, 7.f);
    setValue(p, ids::dryGain, 3.f);
    CHECK_FALSE(pm.isModified());
    setValue(p, ids::timing, 41.f);
    CHECK(pm.isModified());
}

TEST_CASE("Presets: cyrillic preset name round trip")
{
    TempDir temp;
    DoubleGeneratorProcessor p;
    const juce::String name = juce::String::fromUTF8("Шёпот — ёлка");
    {
        PresetManager pm(p, temp.dir);
        setValue(p, ids::variation, 12.0f);
        REQUIRE(pm.saveUser(name));
    }
    PresetManager pm(p, temp.dir);
    const auto names = userNames(pm.list());
    REQUIRE(names.size() == 1);
    CHECK(names.front() == name);
    setValue(p, ids::variation, 90.0f);
    REQUIRE(pm.load(pm.list().back()));
    CHECK_THAT(valueOf(p, ids::variation), WithinAbs(12.0, 1.0e-3));
}

TEST_CASE("Presets: malformed preset ignored")
{
    TempDir temp;
    DoubleGeneratorProcessor p;
    restoreLegacy(p);
    PresetManager pm(p, temp.dir);

    REQUIRE(temp.dir.getChildFile("garbage.dgpreset").replaceWithText("not xml at all <<< \x01"));
    REQUIRE(temp.dir.getChildFile("empty.dgpreset").create());
    REQUIRE(temp.dir.getChildFile("wrongroot.dgpreset")
                .replaceWithText("<Other name=\"wrongroot\" version=\"1\"><PARAM id=\"timing\" value=\"5\"/></Other>"));
    REQUIRE(temp.dir.getChildFile("other.xml")
                .replaceWithText("<DoubleGeneratorPreset name=\"other\" version=\"1\"/>"));
    REQUIRE(temp.dir.getChildFile("odd.dgpreset")
                .replaceWithText("<DoubleGeneratorPreset name=\"odd\" version=\"1\">"
                                 "<PARAM id=\"timing\" value=\"1e40\"/>"
                                 "<PARAM id=\"pitchVar\" value=\"-5\"/>"
                                 "<PARAM id=\"bogus\" value=\"3\"/>"
                                 "<PARAM id=\"seed\" value=\"77\"/>"
                                 "<PARAM id=\"volumeVar\" value=\"abc\"/>"
                                 "<PARAM id=\"stretchLimit\" value=\"4.5.6\"/>"
                                 "<PARAM id=\"minSegment\" value=\"100e\"/>"
                                 "<PARAM id=\"sensitivity\" value=\"+-20\"/>"
                                 "<PARAM id=\"outputGain\" value=\" +1.25e+1 \"/>"
                                 "<PARAM id=\"variation\"/>"
                                 "<PARAM value=\"4\"/>"
                                 "<Junk/>"
                                 "</DoubleGeneratorPreset>"));

    const auto list = pm.list();
    CHECK(list.size() == factoryCount + 1);
    CHECK(userNames(list) == std::vector<juce::String>{ "odd" });

    setValue(p, ids::seed, 5.0f);
    setValue(p, ids::variation, 10.0f);
    REQUIRE(pm.load(*find(list, "odd")));
    CHECK(valueOf(p, ids::timing) == 60.0f);  // clamped to the range
    CHECK(valueOf(p, ids::pitchVar) == 0.0f); // clamped to the range
    CHECK(valueOf(p, ids::seed) == 5.0f);     // never taken from a preset
    CHECK_THAT(valueOf(p, ids::volumeVar), WithinAbs(1.0, 1.0e-3));  // unparsable or missing values: defaults
    CHECK_THAT(valueOf(p, ids::variation), WithinAbs(60.0, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::minOffset), WithinAbs(12.0, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::stretchLimit), WithinAbs(12.0, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::minSegment), WithinAbs(90.0, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::sensitivity), WithinAbs(50.0, 1.0e-3));
    CHECK_THAT(valueOf(p, ids::outputGain), WithinAbs(12.0, 1.0e-3));
    CHECK_FALSE(pm.isModified());

    // invalid or missing files do not load and change nothing
    setValue(p, ids::timing, 33.0f);
    for (const char* bad : { "garbage.dgpreset", "empty.dgpreset", "wrongroot.dgpreset", "missing.dgpreset" })
    {
        INFO(bad);
        const auto file = temp.dir.getChildFile(bad);
        CHECK_FALSE(pm.load({ file.getFileNameWithoutExtension(), false, file }));
        CHECK(valueOf(p, ids::timing) == 33.0f);
        CHECK(pm.currentName() == "odd");
    }
    CHECK_FALSE(pm.load({ "No such factory preset", true, {} }));
    CHECK(p.usesLegacyRouting());
}

TEST_CASE("Presets: partial version 2 files default missing or malformed mixer values")
{
    DoubleGeneratorProcessor p;
    TempDir temp;
    const auto file = temp.dir.getChildFile("Partial.dgpreset");
    REQUIRE(file.replaceWithText("<DoubleGeneratorPreset version=\"2\">"
                                 "<PARAM id=\"pan1\" value=\"-200\"/>"
                                 "<PARAM id=\"gain1\" value=\"invalid\"/>"
                                 "<PARAM id=\"mute2\" value=\"1\"/>"
                                 "<PARAM id=\"seed\" value=\"10\"/>"
                                 "<PARAM id=\"solo1\" value=\"0\"/>"
                                 "<PARAM id=\"unknown\" value=\"20\"/>"
                                 "</DoubleGeneratorPreset>"));
    restoreLegacy(p);
    setValue(p, ids::dual, 0.f);
    setValue(p, ids::gain1, -20.f);
    setValue(p, ids::dryPitch, 3.f);
    setValue(p, ids::solo1, 1.f);
    REQUIRE(p.presets.load({ "Partial", false, file }));
    CHECK_FALSE(p.usesLegacyRouting());
    CHECK(valueOf(p, ids::dual) == 1.f);
    CHECK(valueOf(p, ids::pan1) == -100.f);
    CHECK_THAT(valueOf(p, ids::gain1), WithinAbs(-6.0206, 1e-4));
    CHECK(valueOf(p, ids::dryPitch) == 0.f);
    CHECK(valueOf(p, ids::mute2) == 1.f);
    CHECK(valueOf(p, ids::seed) == 1.f);
    CHECK(valueOf(p, ids::solo1) == 1.f);
    CHECK_FALSE(p.presets.isModified());
}

TEST_CASE("Presets: delete user preset, factory not deletable")
{
    TempDir temp;
    DoubleGeneratorProcessor p;
    PresetManager pm(p, temp.dir);

    REQUIRE(pm.saveUser("Keep"));
    REQUIRE(pm.saveUser("ToDelete"));
    auto list = pm.list();
    REQUIRE(list.size() == factoryCount + 2);
    const PresetInfo doomed = *find(list, "ToDelete");
    REQUIRE(doomed.file.existsAsFile());

    CHECK(pm.currentName() == "ToDelete");
    REQUIRE(pm.deleteUser(doomed));
    CHECK_FALSE(doomed.file.existsAsFile());
    CHECK(pm.currentName().isEmpty()); // the deleted preset is no longer current
    CHECK_FALSE(pm.isModified());
    list = pm.list();
    CHECK(userNames(list) == std::vector<juce::String>{ "Keep" });
    CHECK_FALSE(pm.deleteUser(doomed)); // already gone

    for (size_t i = 0; i < factoryCount; ++i)
        CHECK_FALSE(pm.deleteUser(list[i]));
    CHECK(pm.list().size() == factoryCount + 1);
    REQUIRE(pm.load(list[0]));
    CHECK_FALSE(pm.deleteUser({ "Natural", true, {} }));
    CHECK(pm.currentName() == "Natural");
}

TEST_CASE("Presets: preset name persists in project state")
{
    const auto stateOf = [](DoubleGeneratorProcessor& p)
    {
        juce::MemoryBlock block;
        p.getStateInformation(block);
        return block;
    };

    DoubleGeneratorProcessor a;
    REQUIRE(a.presets.load(a.presets.list()[3]));
    setValue(a, ids::seed, 4321.0f);
    {
        const auto state = stateOf(a);
        const auto xml = juce::AudioProcessor::getXmlFromBinary(state.getData(), static_cast<int>(state.getSize()));
        REQUIRE(xml != nullptr);
        CHECK(xml->getStringAttribute("presetName") == "Loose");

        DoubleGeneratorProcessor b;
        b.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        CHECK(b.presets.currentName() == "Loose");
        CHECK_FALSE(b.presets.isModified());
        CHECK(valueOf(b, ids::timing) == 50.0f);
        CHECK(valueOf(b, ids::seed) == 4321.0f);
    }

    // a modified preset stays modified after reopening the project
    setValue(a, ids::timing, 33.0f);
    {
        const auto state = stateOf(a);
        DoubleGeneratorProcessor b;
        b.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        CHECK(b.presets.currentName() == "Loose");
        CHECK(b.presets.isModified());
    }

    // user preset (the processor's preset folder is redirected to a temp folder by the test listener)
    const juce::String name = juce::String::fromUTF8("Проект");
    REQUIRE(a.presets.saveUser(name));
    {
        const auto state = stateOf(a);
        DoubleGeneratorProcessor b;
        b.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        CHECK(b.presets.currentName() == name);
        CHECK_FALSE(b.presets.isModified());
    }
    REQUIRE(a.presets.deleteUser(*find(a.presets.list(), name)));

    // projects saved before presets existed have no preset name
    {
        auto xml = a.apvts.copyState().createXml();
        xml->removeAttribute("presetName");
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary(*xml, block);
        DoubleGeneratorProcessor b;
        b.setStateInformation(block.getData(), static_cast<int>(block.getSize()));
        CHECK(b.presets.currentName().isEmpty());
        CHECK_FALSE(b.presets.isModified());
    }
}

TEST_CASE("Editor: preset controls")
{
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);
    editor.setLanguage(Lang::EN);

    auto& box = editor.presetSelector();
    CHECK(box.getText() == tr(Lang::EN, "preset.name.Natural"));
    CHECK_FALSE(editor.deletePresetButton().isEnabled());
    CHECK(editor.savePresetButton().getButtonText() == tr(Lang::EN, "preset.save"));
    CHECK(box.getTooltip() == tr(Lang::EN, "help.preset"));

    editor.setLanguage(Lang::RU);
    CHECK(box.getText() == tr(Lang::RU, "preset.name.Natural"));
    CHECK(editor.savePresetButton().getButtonText() == tr(Lang::RU, "preset.save"));
    CHECK(editor.deletePresetButton().getButtonText() == tr(Lang::RU, "preset.delete"));
    CHECK(editor.deletePresetButton().getTooltip() == tr(Lang::RU, "help.preset.delete"));

    // the selector loads presets
    box.setSelectedId(4, juce::sendNotificationSync); // ids follow the list order
    CHECK(p.presets.currentName() == "Loose");
    CHECK(valueOf(p, ids::timing) == 50.0f);
    CHECK(box.getText() == tr(Lang::RU, "preset.name.Loose"));

    // modified: star suffix
    setValue(p, ids::timing, 31.0f);
    editor.syncPresetControls();
    CHECK(box.getText() == tr(Lang::RU, "preset.name.Loose") + " *");
    editor.setLanguage(Lang::ES);
    CHECK(box.getText() == tr(Lang::ES, "preset.name.Loose") + " *");

    // picking the current preset again in the popup reverts the changes
    REQUIRE(box.getSelectedId() == 4);
    box.choose(4);
    CHECK(p.presets.currentName() == "Loose");
    CHECK(valueOf(p, ids::timing) == 50.0f);
    CHECK_FALSE(p.presets.isModified());
    CHECK(box.getText() == tr(Lang::ES, "preset.name.Loose"));
    CHECK(box.getSelectedId() == 4);
    setValue(p, ids::timing, 31.0f);

    // next / previous step through the list and wrap around
    editor.stepPreset(1);
    CHECK(p.presets.currentName() == "Fast rap");
    CHECK(box.getText() == tr(Lang::ES, "preset.name.FastRap"));
    editor.stepPreset(1);
    CHECK(p.presets.currentName() == "Wide chorus");
    editor.stepPreset(1);
    CHECK(p.presets.currentName() == "factory:PopLead");
    for (size_t i = 7; i < factoryCount; ++i)
        editor.stepPreset(1);
    CHECK(p.presets.currentName() == "factory:MicroPitch");
    editor.stepPreset(1);
    CHECK(p.presets.currentName() == "Natural");
    editor.stepPreset(-1);
    CHECK(p.presets.currentName() == "factory:MicroPitch");
}

TEST_CASE("Editor: recalled factory preset is localized alongside a same-named user preset")
{
    DoubleGeneratorProcessor original;
    const auto list = original.presets.list();
    const auto* factory = find(list, "factory:PopLead");
    REQUIRE(factory != nullptr);
    REQUIRE(original.presets.load(*factory));
    REQUIRE(original.presets.saveUser("Pop lead"));
    REQUIRE(original.presets.load(*factory));
    juce::MemoryBlock state;
    original.getStateInformation(state);

    DoubleGeneratorProcessor recalled;
    recalled.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    CHECK(recalled.presets.currentName() == "factory:PopLead");
    CHECK_FALSE(recalled.presets.isModified());
    DoubleGeneratorEditor editor(recalled);
    editor.setLanguage(Lang::RU);
    auto& box = editor.presetSelector();
    CHECK(box.getText() == juce::String::fromUTF8("Поп-вокал"));
    CHECK_FALSE(editor.deletePresetButton().isEnabled());
    box.setSelectedId(static_cast<int>(factoryCount) + 1, juce::sendNotificationSync);
    CHECK(box.getText() == "Pop lead");
    CHECK(recalled.presets.currentName() == "Pop lead");
    CHECK(editor.deletePresetButton().isEnabled());
    REQUIRE(recalled.presets.deleteUser(recalled.presets.list().back()));
}

TEST_CASE("Editor: closing with an open preset dialog")
{
    DoubleGeneratorProcessor p;

    SECTION("name dialog")
    {
        auto editor = std::make_unique<DoubleGeneratorEditor>(p);
        editor->savePresetButton().onClick();
        pumpMessages(50);
        CHECK(juce::Component::getNumCurrentlyModalComponents() == 1);
        editor.reset();
        pumpMessages(100);
        CHECK(juce::Component::getNumCurrentlyModalComponents() == 0);
    }
    SECTION("delete confirmation")
    {
        REQUIRE(p.presets.saveUser("Lifetime"));
        auto editor = std::make_unique<DoubleGeneratorEditor>(p);
        editor->syncPresetControls();
        REQUIRE(editor->deletePresetButton().isEnabled());
        editor->deletePresetButton().onClick();
        pumpMessages(50);
        CHECK(juce::Component::getNumCurrentlyModalComponents() == 1);
        editor.reset();
        pumpMessages(100);
        CHECK(juce::Component::getNumCurrentlyModalComponents() == 0);
        // the preset was not deleted
        CHECK(p.presets.list().size() == factoryCount + 1);
        REQUIRE(p.presets.deleteUser(p.presets.list().back()));
    }
}
