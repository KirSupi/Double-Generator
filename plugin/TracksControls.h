#pragma once

#include "Strings.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <optional>

class DoubleGeneratorProcessor;

namespace dbl::plugin::tracks
{
inline const juce::Colour surface{ 0xffe7ebee }, ink{ 0xff202932 }, dim{ 0xff52616c }, rule{ 0xffbdc7cf },
    control{ 0xfff3f5f6 }, inset{ 0xffd5dde2 }, rail{ 0xffacbac5 }, active{ 0xff243a49 }, amber{ 0xffefb54e };
inline const std::array<juce::Colour, 3> channels{ juce::Colour(0xff157c77), juce::Colour(0xffce503c),
                                                   juce::Colour(0xff615bc0) };
inline const std::array<juce::Colour, 4> groups{ juce::Colour(0xffb74838), juce::Colour(0xff147771),
                                                 juce::Colour(0xff6155ae), juce::Colour(0xff796026) };

inline constexpr int rulerHeight = 24;
inline constexpr double unityPosition = 0.8;
inline constexpr double silentDb = -60.0;

struct Mixer
{
    bool dual, linked;
    std::array<float, 3> pan, db;
    std::array<bool, 3> muted, soloed, silenced;
};

Mixer readMixer(const DoubleGeneratorProcessor&);

class TrackSlider : public juce::Slider
{
public:
    using juce::Slider::Slider;
    void mouseDrag(const juce::MouseEvent&) override;
    double snapValue(double attemptedValue, DragMode) override;

private:
    bool mouseDragging = false;
};

double amplitude(double db);
juce::NormalisableRange<double> levelRange();
juce::String number(double, int decimals, Lang);
juce::String panText(double, Lang);
std::optional<double> parsePan(juce::String);
std::optional<double> parseLevel(juce::String, bool decibels);
std::optional<double> parseNumber(juce::String, const juce::String& unit);
std::unique_ptr<juce::Drawable> makeMascots();

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();
    void drawButtonBackground(juce::Graphics&, juce::Button&, const juce::Colour&, bool, bool) override;
    void drawButtonText(juce::Graphics&, juce::TextButton&, bool, bool) override;
    juce::Font getTextButtonFont(juce::TextButton&, int) override;
    juce::Font getComboBoxFont(juce::ComboBox&) override;
    void drawComboBox(juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText(juce::ComboBox&, juce::Label&) override;
    juce::Slider::SliderLayout getSliderLayout(juce::Slider&) override;
    juce::Label* createSliderTextBox(juce::Slider&) override;
    void drawLinearSlider(juce::Graphics&, int, int, int, int, float, float, float, juce::Slider::SliderStyle,
                          juce::Slider&) override;
    void drawRotarySlider(juce::Graphics&, int, int, int, int, float, float, float, juce::Slider&) override;
};
} // namespace dbl::plugin::tracks
