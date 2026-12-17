#pragma once

#include "AnalysisView.h"
#include "PluginProcessor.h"
#include "Strings.h"
#include "TracksControls.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

// A ComboBox that also reports picking the item that is already selected (juce::ComboBox only reports changes).
class ReselectComboBox : public juce::ComboBox
{
public:
    std::function<void()> onReselect;

    void showPopup() override;
    void choose(int itemId); // what picking an item in the popup does
};

class DoubleGeneratorEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    using Lang = dbl::plugin::Lang;

    explicit DoubleGeneratorEditor(DoubleGeneratorProcessor&);
    ~DoubleGeneratorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseEnter(const juce::MouseEvent&) override; // also for every child: drives the help bar
    void mouseExit(const juce::MouseEvent&) override;

    void setLanguage(Lang); // relabels everything; does not store the choice
    Lang language() const noexcept { return lang; }
    void showHelpFor(juce::Component*); // help bar text for a control (or a child of one); null: default text

    const juce::Label& knobLabel(std::string_view paramId) const;
    juce::Slider& knobSlider(std::string_view paramId);
    const juce::GroupComponent& groupFrame(int index) const { return groups[static_cast<size_t>(index)].frame; }
    const juce::Label& seedLabel() const noexcept { return seedLabel_; }
    juce::TextButton& randomButton() noexcept { return randomButton_; }
    const juce::Label& helpBar() const noexcept { return helpBar_; }
    juce::ComboBox& languageSelector() noexcept { return languageBox; }

    ReselectComboBox& presetSelector() noexcept { return presetBox; }
    juce::TextButton& savePresetButton() noexcept { return saveButton; }
    juce::TextButton& deletePresetButton() noexcept { return deleteButton; }
    void stepPreset(int delta);  // loads the next (+1) or previous (-1) preset, wrapping around
    void syncPresetControls();   // follows the processor's current preset and its modified state

private:
    struct Knob
    {
        juce::Slider slider{ juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    struct Group
    {
        juce::GroupComponent frame;
        int firstKnob, numKnobs;
    };

    struct MixerSlider
    {
        dbl::plugin::tracks::TrackSlider slider{ juce::Slider::LinearHorizontal, juce::Slider::TextBoxAbove };
        std::unique_ptr<juce::ParameterAttachment> attachment;
        bool dragging = false;
        bool gestureOpen = false;
    };

    struct Track
    {
        juce::Label name, pitchStatus;
        juce::TextButton mute{ "M" }, solo{ "S" };
        MixerSlider pitch, fine, pan, level;
        std::unique_ptr<juce::ParameterAttachment> muteAttachment, soloAttachment;
        juce::Rectangle<int> nameArea, pitchArea, fineArea, panArea, levelArea;
    };

    void initialiseMixer();
    void updateMixer();
    void editMixerSlider(size_t row, MixerSlider&);
    void writeMixerSlider(MixerSlider&, float value, bool continuous);
    void endMixerGestures();
    void updateOriginalPitchStatus();
    void setDual(bool);
    void setLevelUnits(bool);
    void randomiseSeed();
    juce::String text(std::string_view key) const { return dbl::plugin::tr(lang, key); }

    void timerCallback() override;
    void refreshPresets(bool rescan); // rebuilds the preset list items; rescan re-reads the preset folder
    void askPresetName();
    void savePreset(const juce::String& name, bool overwriteConfirmed);
    void deleteSelectedPreset();
    void confirm(const juce::String& message, std::function<void()> onOk);
    void showMessage(const juce::String& message);

    DoubleGeneratorProcessor& processor;
    dbl::plugin::tracks::LookAndFeel lookAndFeel;
    Lang lang = Lang::EN;

    AnalysisView analysisView;
    juce::Label helpBar_;
    juce::Component::SafePointer<juce::Component> hovered; // control whose help is shown

    juce::TextButton singleButton, dualButton, panLinkButton;
    juce::TextButton percentButton{ "%" }, dbButton;
    std::array<Track, 3> tracks;
    std::unique_ptr<juce::ParameterAttachment> modeAttachment, linkAttachment;
    std::array<std::unique_ptr<juce::ParameterAttachment>, 2> legacyPanAttachments;
    bool decibels = false;
    bool writingMixer = false;
    std::optional<bool> shownDual;

    std::array<Knob, 10> knobs;
    std::array<Group, 4> groups{ { { {}, 0, 4 }, { {}, 4, 3 }, { {}, 7, 2 }, { {}, 9, 1 } } };

    juce::Label seedLabel_;
    juce::Slider seedSlider{ juce::Slider::LinearHorizontal, juce::Slider::TextBoxLeft };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> seedAttachment;
    juce::TextButton randomButton_;
    juce::ComboBox languageBox;
    std::unique_ptr<juce::Drawable> mascots;

    ReselectComboBox presetBox; // item id = index in presetList + 1
    juce::Label presetLabel;
    juce::TextButton prevButton, nextButton;
    juce::TextButton saveButton, deleteButton;
    std::vector<dbl::plugin::PresetInfo> presetList;
    juce::String shownPreset;
    bool shownModified = false;

    juce::TooltipWindow tooltipWindow{ this };
    // dialogs: children of the editor, closed with it
    std::unique_ptr<juce::AlertWindow> nameDialog;
    juce::ScopedMessageBox messageBox;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DoubleGeneratorEditor)
};
