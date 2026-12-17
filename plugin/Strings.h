#pragma once

#include <juce_core/juce_core.h>

#include <string_view>
#include <vector>

namespace dbl::plugin
{
enum class Lang { EN, RU, ES };

// Interface text for `key` in `lang`. Unknown keys return the key itself (and assert in debug builds).
juce::String tr(Lang, std::string_view key);
std::vector<std::string_view> allStringKeys();

const char* languageCode(Lang) noexcept; // "en", "ru", "es"
} // namespace dbl::plugin
