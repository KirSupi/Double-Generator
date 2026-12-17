#pragma once

#include "Strings.h"

#include <juce_data_structures/juce_data_structures.h>

namespace dbl::plugin
{
// Per-user settings (not per project), kept in a juce::PropertiesFile. UI thread only.
class Settings
{
public:
    static Lang language(); // the stored choice, else English
    static void setLanguage(Lang);

    // Uses `file` instead of the user's settings file (an empty File restores it). Returns the previous override.
    static juce::File setFileForTesting(const juce::File& file);
};
} // namespace dbl::plugin
