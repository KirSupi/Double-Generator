#include "PresetManager.h"

#include "Parameters.h"
#include "PluginProcessor.h"
#include "TracksControls.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <string>
#include <utility>

namespace dbl::plugin
{
namespace
{
constexpr const char* kExtension = ".dgpreset";
constexpr const char* kRootTag = "DoubleGeneratorPreset";
constexpr const char* kParamTag = "PARAM";
constexpr const char* kMixerVersion = "2";
constexpr float kTolerance = 1.0e-4f; // normalised: below a knob's resolution

constexpr const char* kGenerationIds[] = {
    ids::timing, ids::minOffset, ids::variation, ids::stretchLimit, ids::sensitivity,
    ids::minSegment, ids::silenceThreshold, ids::pitchVar, ids::volumeVar, ids::outputGain
};
constexpr const char* kMixerIds[] = {
    ids::dual, ids::panLink, ids::dryPan, ids::pan1, ids::pan2, ids::dryGain, ids::gain1, ids::gain2,
    ids::muteDry, ids::mute1, ids::mute2, ids::dryPitch, ids::dryFine, ids::pitch1, ids::fine1, ids::pitch2, ids::fine2
};

struct Generation
{
    float timing, minOffset, variation, stretch, sensitivity, minSegment, silence, pitch, volume, gain;
};

struct FactoryPreset
{
    const char* name; // internal name; display name is "preset.name.<key>"
    const char* key;
    Generation generation;
    float doubleLevel = 0.5f;
    float outwardPan = 75.f;
    float pitch = 0.f;
    float fine = 0.f;
};

constexpr Generation kNatural{ 30, 12, 60, 12, 50, 90, -50, 12, 1.0f, 0 };
constexpr Generation kTight{ 18, 8, 40, 8, 50, 90, -50, 8, 0.5f, 0 };
constexpr Generation kSubtle{ 15, 10, 30, 6, 50, 90, -50, 5, 0.5f, 0 };
constexpr Generation kTimingOnly{ 28, 12, 65, 12, 55, 85, -50, 0, 0, 0 };

constexpr FactoryPreset kFactory[] = {
    { "Natural", "Natural", kNatural },
    { "Tight", "Tight", kTight },
    { "Subtle", "Subtle", kSubtle },
    { "Loose", "Loose", { 50, 20, 80, 20, 50, 90, -50, 18, 2.0f, 0 } },
    { "Fast rap", "FastRap", { 20, 10, 50, 15, 70, 60, -50, 8, 1.0f, 0 } },
    { "Wide chorus", "WideChorus", { 40, 25, 70, 12, 50, 90, -50, 25, 1.5f, 0 } },
    { "factory:PopLead", "PopLead", { 22, 9, 45, 9, 58, 80, -52, 9, 0.75f, 0 } },
    { "factory:AiryBacks", "AiryBacks", { 38, 16, 75, 14, 42, 135, -58, 21, 1.75f, 0 } },
    { "factory:LongNotes", "LongNotes", { 26, 14, 35, 6, 30, 230, -54, 14, 0.65f, 0 } },
    { "factory:SpokenWord", "SpokenWord", { 16, 6, 35, 7, 65, 70, -46, 3, 0.4f, 0 } },
    { "factory:QuietVoice", "QuietVoice", { 24, 10, 55, 10, 62, 105, -65, 7, 1.25f, 0 } },
    { "factory:TimingOnly", "TimingOnly", kTimingOnly },
    { "factory:QuietDoubles", "QuietDoubles", kNatural, 0.2f, 60.f },
    { "factory:MonoDoubles", "MonoDoubles", kTight, 0.3f, 0.f },
    { "factory:OctaveBacks", "OctaveBacks", kSubtle, 0.2f, 55.f, 12.f },
    { "factory:MicroPitch", "MicroPitch", kTimingOnly, 0.35f, 100.f, 0.f, 7.f },
};

const FactoryPreset* findFactory(const juce::String& name)
{
    for (const auto& f : kFactory)
        if (name == f.name)
            return &f;
    return nullptr;
}

juce::File& dirOverride()
{
    static juce::File dir;
    return dir;
}

// a plain decimal number, so that garbage does not silently read as 0
std::optional<float> parseNumber(const juce::String& text)
{
    const auto number = text.trim().toStdString();
    const auto* first = number.data();
    const auto* end = first + number.size();
    if (first != end && *first == '+')
    {
        ++first; // from_chars accepts a leading minus but not a leading plus
        if (first != end && *first == '-')
            return std::nullopt;
    }
    double value = 0;
    const auto parsed = std::from_chars(first, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || ! std::isfinite(value))
        return std::nullopt;
    constexpr double maxFloat = std::numeric_limits<float>::max();
    return static_cast<float>(std::clamp(value, -maxFloat, maxFloat));
}
} // namespace

PresetManager::PresetManager(DoubleGeneratorProcessor& owner, juce::File dir)
    : processor(owner), userDir(std::move(dir))
{
    for (const auto* id : kGenerationIds)
        params.push_back(processor.apvts.getParameter(id));
    for (const auto* id : kMixerIds)
        params.push_back(processor.apvts.getParameter(id));
    setCurrentName(kFactory[0].name); // the parameter defaults are the first factory preset
}

juce::File PresetManager::defaultUserDir()
{
    if (dirOverride() != juce::File())
        return dirOverride();
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("Double Generator")
        .getChildFile("Presets");
}

juce::File PresetManager::setDefaultUserDirForTesting(const juce::File& dir)
{
    return std::exchange(dirOverride(), dir);
}

bool PresetManager::isValidUserName(const juce::String& rawName)
{
    const auto name = rawName.trim();
    if (name.isEmpty() || name.length() > 100 || name.endsWithChar('.') || name.containsAnyOf("<>:\"/\\|?*"))
        return false;
    for (const auto c : name)
        if (c < 32)
            return false;
    for (const auto& f : kFactory)
        if (name.equalsIgnoreCase(f.name))
            return false;
    // names Windows reserves for devices, also with an extension ("CON.txt")
    const auto upper = name.upToFirstOccurrenceOf(".", false, false).trimEnd().toUpperCase();
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL")
        return false;
    if (upper.length() == 4 && (upper.startsWith("COM") || upper.startsWith("LPT"))
        && juce::CharacterFunctions::isDigit(upper[3]))
        return false;
    return true;
}

juce::String PresetManager::displayName(const PresetInfo& info, Lang lang)
{
    if (info.factory)
        if (const auto* f = findFactory(info.name))
            return tr(lang, std::string("preset.name.") + f->key);
    return info.name;
}

juce::File PresetManager::userFile(const juce::String& name) const
{
    return userDir.getChildFile(name + kExtension);
}

std::vector<PresetInfo> PresetManager::list() const
{
    std::vector<PresetInfo> result;
    for (const auto& f : kFactory)
        result.push_back({ f.name, true, {} });

    std::vector<PresetInfo> user;
    for (const auto& file : userDir.findChildFiles(juce::File::findFiles, false, juce::String("*") + kExtension))
    {
        PresetInfo info{ file.getFileNameWithoutExtension(), false, file };
        if (file.getFileExtension().equalsIgnoreCase(kExtension) && isValidUserName(info.name) && valuesOf(info))
            user.push_back(std::move(info));
    }
    std::sort(user.begin(), user.end(),
              [](const PresetInfo& a, const PresetInfo& b) { return a.name.compareIgnoreCase(b.name) < 0; });
    result.insert(result.end(), user.begin(), user.end());
    return result;
}

std::optional<PresetManager::Values> PresetManager::valuesOf(const PresetInfo& info) const
{
    if (info.factory)
    {
        const auto* f = findFactory(info.name);
        if (f == nullptr)
            return std::nullopt;
        const auto& g = f->generation;
        const float levelDb = 20.f * std::log10(f->doubleLevel);
        return Values{ true, {
            { ids::timing, g.timing }, { ids::minOffset, g.minOffset }, { ids::variation, g.variation },
            { ids::stretchLimit, g.stretch }, { ids::sensitivity, g.sensitivity }, { ids::minSegment, g.minSegment },
            { ids::silenceThreshold, g.silence }, { ids::pitchVar, g.pitch },
            { ids::volumeVar, g.volume }, { ids::outputGain, g.gain },
            { ids::dual, 1.f }, { ids::panLink, 0.f }, { ids::dryPan, 0.f }, { ids::dryGain, 0.f },
            { ids::pan1, -f->outwardPan }, { ids::pan2, f->outwardPan },
            { ids::gain1, levelDb }, { ids::gain2, levelDb },
            { ids::muteDry, 0.f }, { ids::mute1, 0.f }, { ids::mute2, 0.f },
            { ids::dryPitch, 0.f }, { ids::dryFine, 0.f },
            { ids::pitch1, -f->pitch }, { ids::fine1, -f->fine },
            { ids::pitch2, f->pitch }, { ids::fine2, f->fine } } };
    }

    if (! info.file.existsAsFile())
        return std::nullopt;
    const auto xml = juce::XmlDocument::parse(info.file);
    if (xml == nullptr || ! xml->hasTagName(kRootTag))
        return std::nullopt;
    Values values{ xml->getStringAttribute("version") == kMixerVersion, {} };
    for (const auto* e : xml->getChildWithTagNameIterator(kParamTag))
    {
        const auto id = e->getStringAttribute("id");
        if (id.isEmpty())
            continue;
        if (const auto v = parseNumber(e->getStringAttribute("value")))
            values.plain[id] = *v; // only parameters covered by this format are read by normalise()
    }
    return values;
}

std::vector<float> PresetManager::normalise(const Values& values) const
{
    std::vector<float> result;
    const size_t count = values.includesMixer ? params.size() : std::size(kGenerationIds);
    result.reserve(count);
    for (size_t i = 0; i < count; ++i)
    {
        const auto* p = params[i];
        const auto& range = p->getNormalisableRange();
        const auto it = values.plain.find(p->paramID);
        const float plain = it != values.plain.end() ? it->second : range.convertFrom0to1(p->getDefaultValue());
        result.push_back(range.convertTo0to1(range.snapToLegalValue(plain)));
    }
    return result;
}

std::vector<float> PresetManager::currentValues(size_t count) const
{
    const bool useLegacyMixer = count == params.size() && processor.usesLegacyRouting();
    const size_t storedCount = useLegacyMixer ? std::size(kGenerationIds) : count;
    std::vector<float> result;
    result.reserve(count);
    for (size_t i = 0; i < storedCount; ++i)
        result.push_back(params[i]->getValue());

    if (useLegacyMixer)
    {
        // Legacy playback uses the displayed mix, regardless of dormant Tracks values in APVTS.
        const auto mixer = tracks::readMixer(processor);
        // In kMixerIds order.
        const float legacyMixer[] = {
            static_cast<float>(mixer.dual), static_cast<float>(mixer.linked),
            mixer.pan[0], mixer.pan[1], mixer.pan[2], mixer.db[0], mixer.db[1], mixer.db[2],
            static_cast<float>(mixer.muted[0]), static_cast<float>(mixer.muted[1]), static_cast<float>(mixer.muted[2]),
            0.f, 0.f, 0.f, 0.f, 0.f, 0.f // legacy does not use fixed pitch
        };
        static_assert(std::size(legacyMixer) == std::size(kMixerIds));
        for (size_t i = 0; i < std::size(legacyMixer); ++i)
            result.push_back(params[storedCount + i]->convertTo0to1(legacyMixer[i]));
    }
    return result;
}

void PresetManager::setCurrent(const juce::String& name, std::vector<float> ref)
{
    const juce::ScopedLock sl(lock);
    currentName_ = name;
    reference = std::move(ref);
}

bool PresetManager::load(const PresetInfo& info)
{
    const auto values = valuesOf(info);
    if (! values)
        return false;
    auto target = normalise(*values);
    if (values->includesMixer)
        processor.enableTracksMixer();
    for (size_t i = 0; i < target.size(); ++i)
    {
        params[i]->beginChangeGesture();
        params[i]->setValueNotifyingHost(target[i]);
        params[i]->endChangeGesture();
    }
    setCurrent(info.name, std::move(target));
    return true;
}

bool PresetManager::saveUser(const juce::String& rawName)
{
    auto name = rawName.trim();
    if (! isValidUserName(name) || userDir.createDirectory().failed())
        return false;
    // file names ignore case on Windows: overwriting keeps the existing preset's name
    for (const auto& info : list())
        if (! info.factory && info.name.equalsIgnoreCase(name))
            name = info.name;

    juce::XmlElement xml(kRootTag);
    xml.setAttribute("name", name);
    xml.setAttribute("version", kMixerVersion);
    auto values = currentValues(params.size());
    for (size_t i = 0; i < params.size(); ++i)
    {
        auto* e = xml.createNewChildElement(kParamTag);
        e->setAttribute("id", params[i]->paramID);
        e->setAttribute("value", static_cast<double>(params[i]->getNormalisableRange().convertFrom0to1(values[i])));
    }
    if (! xml.writeTo(userFile(name)))
        return false;
    setCurrent(name, std::move(values));
    return true;
}

bool PresetManager::deleteUser(const PresetInfo& info)
{
    if (info.factory || ! info.file.existsAsFile() || ! info.file.deleteFile())
        return false;
    const juce::ScopedLock sl(lock);
    if (currentName_ == info.name)
    {
        currentName_ = {};
        reference.clear();
    }
    return true;
}

juce::String PresetManager::currentName() const
{
    const juce::ScopedLock sl(lock);
    return currentName_;
}

bool PresetManager::isModified() const
{
    const juce::ScopedLock sl(lock);
    if (currentName_.isEmpty())
        return false;
    const auto values = currentValues(reference.size());
    for (size_t i = 0; i < values.size(); ++i)
        if (std::abs(values[i] - reference[i]) > kTolerance)
            return true;
    return false;
}

// Restored from a project: compares against the preset's stored values; a preset that no longer exists is
// compared against the values at the time of the restore.
void PresetManager::setCurrentName(const juce::String& rawName)
{
    const auto name = rawName.trim();
    if (name.isEmpty())
    {
        setCurrent({}, {});
        return;
    }
    auto values = valuesOf({ name, true, {} });
    if (! values && isValidUserName(name))
        values = valuesOf({ name, false, userFile(name) });
    setCurrent(name, values ? normalise(*values) : currentValues(std::size(kGenerationIds)));
}
} // namespace dbl::plugin
