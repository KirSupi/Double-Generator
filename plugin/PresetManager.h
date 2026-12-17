#pragma once

#include "Strings.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <map>
#include <optional>
#include <vector>

class DoubleGeneratorProcessor;

namespace dbl::plugin
{
struct PresetInfo
{
    juce::String name; // factory: the English table name; user: the file name without extension
    bool factory = false;
    juce::File file; // empty for factory presets
};

// Factory and v2 user presets include Tracks; older files only set generation parameters. Seed and Solo are independent.
// UI thread only, except setCurrentName/currentName/isModified, which may also run on a host thread.
class PresetManager
{
public:
    explicit PresetManager(DoubleGeneratorProcessor&, juce::File userDir = defaultUserDir());

    std::vector<PresetInfo> list() const; // factory (table order), then user (case-insensitive name order)
    bool load(const PresetInfo&);         // false if the preset is unknown or its file is invalid
    bool saveUser(const juce::String& name); // writes or overwrites <name>.dgpreset with the current values
    bool deleteUser(const PresetInfo&);      // factory presets: false

    juce::String currentName() const; // empty: no preset
    bool isModified() const;          // a parameter covered by the current preset differs
    void setCurrentName(const juce::String&);

    const juce::File& userDirectory() const noexcept { return userDir; }

    static bool isValidUserName(const juce::String&); // usable as a file name and not a factory preset name
    static juce::String displayName(const PresetInfo&, Lang);

    static juce::File defaultUserDir(); // <Documents>/Double Generator/Presets
    // Uses `dir` as the default user folder (an empty File restores it). Returns the previous override.
    static juce::File setDefaultUserDirForTesting(const juce::File& dir);

private:
    struct Values
    {
        bool includesMixer;
        std::map<juce::String, float> plain; // parameter id -> plain value
    };

    std::optional<Values> valuesOf(const PresetInfo&) const;
    std::vector<float> normalise(const Values&) const; // clamp known values, default missing values
    std::vector<float> currentValues(size_t count) const;
    juce::File userFile(const juce::String& name) const;
    void setCurrent(const juce::String& name, std::vector<float> reference);

    DoubleGeneratorProcessor& processor;
    std::vector<juce::RangedAudioParameter*> params; // generation parameters first, then Tracks mixer
    juce::File userDir;

    juce::CriticalSection lock; // guards currentName_ and reference
    juce::String currentName_;
    std::vector<float> reference; // normalised values of the current preset

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetManager)
};
} // namespace dbl::plugin
