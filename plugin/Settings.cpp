#include "Settings.h"

#include <memory>
#include <utility>

namespace dbl::plugin
{
namespace
{
constexpr const char* kLanguageKey = "language";

juce::File& testFile()
{
    static juce::File file;
    return file;
}

juce::PropertiesFile::Options options()
{
    juce::PropertiesFile::Options o;
    o.applicationName = "DoubleGenerator";
    o.folderName = "KirSu";
    o.filenameSuffix = "settings";
    o.osxLibrarySubFolder = "Application Support";
    o.millisecondsBeforeSaving = 0; // saved on every change
    return o;
}

// Opened per access: settings change rarely, and no file object outlives the call.
std::unique_ptr<juce::PropertiesFile> open()
{
    const auto o = options();
    const juce::File& file = testFile();
    return std::make_unique<juce::PropertiesFile>(file == juce::File() ? o.getDefaultFile() : file, o);
}
} // namespace

Lang Settings::language()
{
    const juce::String code = open()->getValue(kLanguageKey);
    for (const Lang lang : { Lang::EN, Lang::RU, Lang::ES })
        if (code == languageCode(lang))
            return lang;
    return Lang::EN;
}

void Settings::setLanguage(Lang lang)
{
    open()->setValue(kLanguageKey, languageCode(lang));
}

juce::File Settings::setFileForTesting(const juce::File& file)
{
    return std::exchange(testFile(), file);
}
} // namespace dbl::plugin
