#include "PluginEditor.h"

#include "Settings.h"

#include <string>

namespace
{
namespace ids = dbl::plugin::ids;
namespace ui = dbl::plugin::tracks;

constexpr int kWidth = 1000, kHeight = 686;
constexpr int kMargin = 27, kHeaderHeight = 79, kMixerTop = 138, kMixerHeight = 350, kKnobTop = 500, kHelpTop = 651;
constexpr int kChannelWidth = 130, kPitchWidth = 63, kPanWidth = 154, kLevelWidth = 145, kGap = 16;

constexpr const char* kKnobIds[] = {
    ids::timing, ids::minOffset, ids::variation, ids::stretchLimit, ids::sensitivity,
    ids::minSegment, ids::silenceThreshold, ids::pitchVar, ids::volumeVar, ids::outputGain,
};
constexpr int kKnobDecimals[] = { 1, 1, 0, 1, 0, 0, 1, 1, 2, 1 };
constexpr const char* kGroupKeys[] = { "group.generation", "group.slicing", "group.variation", "group.output" };
constexpr const char* kLanguageNames[] = { "EN", "RU", "ES" };
constexpr const char* kPanIds[] = { ids::dryPan, ids::pan1, ids::pan2 };
constexpr const char* kPitchIds[] = { ids::dryPitch, ids::pitch1, ids::pitch2 };
constexpr const char* kFineIds[] = { ids::dryFine, ids::fine1, ids::fine2 };
constexpr const char* kGainIds[] = { ids::dryGain, ids::gain1, ids::gain2 };
constexpr const char* kMuteIds[] = { ids::muteDry, ids::mute1, ids::mute2 };
constexpr const char* kSoloIds[] = { ids::soloDry, ids::solo1, ids::solo2 };
constexpr const char* kTrackNames[] = { "tracks.dry", "tracks.one", "tracks.two" };

const juce::Identifier& helpKeyId()
{
    static const juce::Identifier id{ "helpKey" };
    return id;
}

void setHelpKey(juce::Component& c, const juce::String& key)
{
    c.getProperties().set(helpKeyId(), key);
}

void styleLabel(juce::Label& label, float size, bool bold = true)
{
    label.setFont(juce::FontOptions(size, bold ? juce::Font::bold : juce::Font::plain));
    label.setBorderSize({});
    label.setMinimumHorizontalScale(1.f);
}

void enableReadoutKeyboard(juce::Slider& slider)
{
    slider.setWantsKeyboardFocus(false);
    for (auto* child : slider.getChildren())
        if (auto* label = dynamic_cast<juce::Label*>(child))
        {
            label->setWantsKeyboardFocus(true);
            label->setMouseCursor(juce::MouseCursor::IBeamCursor);
            label->setTitle(slider.getTitle());
        }
}

juce::String displayDuringEdit(const juce::Slider& slider, juce::String formatted)
{
    // Slider::updateText can be called by host automation. Keep a focused draft alive.
    for (auto* child : slider.getChildren())
        if (auto* label = dynamic_cast<juce::Label*>(child); label != nullptr && label->isBeingEdited())
            return label->getText();
    return formatted;
}
} // namespace

// Same popup as juce::ComboBox::showPopup, but the result goes through choose().
void ReselectComboBox::showPopup()
{
    if (! isEnabled())
        return;

    auto menu = *getRootMenu();
    const int selected = getSelectedId();
    for (juce::PopupMenu::MenuItemIterator it(menu, true); it.next();)
        if (auto& item = it.getItem(); item.itemID != 0)
            item.isTicked = item.itemID == selected;

    juce::Label* textLabel = nullptr;
    for (auto* child : getChildren())
        if ((textLabel = dynamic_cast<juce::Label*>(child)) != nullptr)
            break;
    auto& lf = getLookAndFeel();
    menu.setLookAndFeel(&lf);
    const auto options = textLabel != nullptr ? lf.getOptionsForComboBoxPopupMenu(*this, *textLabel)
                                             : juce::PopupMenu::Options().withTargetComponent(this);
    menu.showMenuAsync(options,
                       [safe = SafePointer<ReselectComboBox>(this)](int result)
                       {
                           if (safe == nullptr)
                               return;
                           safe->hidePopup();
                           if (result != 0)
                               safe->choose(result);
                       });
}

void ReselectComboBox::choose(int itemId)
{
    if (itemId == getSelectedId() && onReselect)
        onReselect();
    else
        setSelectedId(itemId);
}

DoubleGeneratorEditor::DoubleGeneratorEditor(DoubleGeneratorProcessor& p)
    : AudioProcessorEditor(p), processor(p), analysisView(p), mascots(ui::makeMascots())
{
    setLookAndFeel(&lookAndFeel);
    addAndMakeVisible(analysisView);
    setHelpKey(analysisView, "help.view");
    setHelpKey(analysisView.windowSelector(), "help.view.window");
    helpBar_.setColour(juce::Label::textColourId, ui::dim);
    styleLabel(helpBar_, 12.f, false);
    helpBar_.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(helpBar_);

    for (size_t i = 0; i < groups.size(); ++i)
        for (int j = 0; j < groups[i].numKnobs; ++j)
            knobs[static_cast<size_t>(groups[i].firstKnob + j)].slider.setColour(
                juce::Slider::rotarySliderFillColourId, ui::groups[i]);

    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& knob = knobs[i];
        const auto key = juce::String("help.") + kKnobIds[i];
        knob.label.setJustificationType(juce::Justification::centred);
        styleLabel(knob.label, 12.f);
        setHelpKey(knob.label, key);
        addAndMakeVisible(knob.label);

        auto& slider = knob.slider;
        slider.setComponentID(kKnobIds[i]);
        slider.setRotaryParameters(juce::degreesToRadians(222.f), juce::degreesToRadians(498.f), true);
        slider.setMouseDragSensitivity(145);
        slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 65, 20);
        setHelpKey(slider, key);
        addAndMakeVisible(slider);
        knob.attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.apvts, kKnobIds[i], slider);
        slider.textFromValueFunction = [this, i](double value)
        {
            return ui::number(value, kKnobDecimals[i], lang);
        };
        slider.valueFromTextFunction = [&slider](const juce::String& input)
        {
            return ui::parseNumber(input, slider.getTextValueSuffix()).value_or(slider.getValue());
        };
        slider.sendLookAndFeelChange();
    }
    setHelpKey(knobs.back().label, "help.tracks.output");
    setHelpKey(knobs.back().slider, "help.tracks.output");

    for (auto* label : { &presetLabel, &seedLabel_ })
    {
        styleLabel(*label, 12.f);
        label->setColour(juce::Label::textColourId, ui::dim);
        addAndMakeVisible(*label);
    }
    setHelpKey(seedLabel_, "help.seed");
    seedSlider.setComponentID(ids::seed);
    seedSlider.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 79, 31);
    setHelpKey(seedSlider, "help.seed");
    addAndMakeVisible(seedSlider);
    seedAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(processor.apvts, ids::seed, seedSlider);
    seedSlider.textFromValueFunction = [this](double value)
    {
        return displayDuringEdit(seedSlider, ui::number(value, 0, lang));
    };
    seedSlider.valueFromTextFunction = [this](const juce::String& input)
    {
        return ui::parseNumber(input, {}).value_or(seedSlider.getValue());
    };
    seedSlider.sendLookAndFeelChange();
    seedSlider.updateText();

    randomButton_.setComponentID("random");
    randomButton_.onClick = [this] { randomiseSeed(); };
    setHelpKey(randomButton_, "help.random");
    addAndMakeVisible(randomButton_);

    languageBox.setComponentID("language");
    for (int i = 0; i < static_cast<int>(std::size(kLanguageNames)); ++i)
        languageBox.addItem(kLanguageNames[i], i + 1);
    languageBox.onChange = [this]
    {
        const auto chosen = static_cast<Lang>(juce::jlimit(1, 3, languageBox.getSelectedId()) - 1);
        dbl::plugin::Settings::setLanguage(chosen);
        setLanguage(chosen);
    };
    setHelpKey(languageBox, "help.language");
    addAndMakeVisible(languageBox);

    presetBox.onChange = [this]
    {
        const int index = presetBox.getSelectedId() - 1;
        if (index >= 0 && index < static_cast<int>(presetList.size()))
            refreshPresets(! processor.presets.load(presetList[static_cast<size_t>(index)]));
    };
    presetBox.onReselect = presetBox.onChange;
    setHelpKey(presetBox, "help.preset");
    presetLabel.setComponentID("presetLabel");
    setHelpKey(presetLabel, "help.preset");
    addAndMakeVisible(presetBox);

    prevButton.setButtonText(juce::String::fromUTF8("‹"));
    nextButton.setButtonText(juce::String::fromUTF8("›"));
    for (auto* button : { &prevButton, &nextButton })
    {
        setHelpKey(*button, "help.preset");
        addAndMakeVisible(*button);
    }
    prevButton.onClick = [this] { stepPreset(-1); };
    nextButton.onClick = [this] { stepPreset(1); };

    saveButton.onClick = [this] { askPresetName(); };
    setHelpKey(saveButton, "help.preset.save");
    addAndMakeVisible(saveButton);
    deleteButton.onClick = [this] { deleteSelectedPreset(); };
    setHelpKey(deleteButton, "help.preset.delete");
    addAndMakeVisible(deleteButton);

    presetList = processor.presets.list();
    initialiseMixer();
    addMouseListener(this, true);
    setLanguage(dbl::plugin::Settings::language());
    setSize(kWidth, kHeight);
    startTimerHz(5);
}

void DoubleGeneratorEditor::initialiseMixer()
{
    auto& state = processor.apvts;
    const auto configureButton = [this](juce::TextButton& button, const char* id, const char* help)
    {
        button.setComponentID(id);
        setHelpKey(button, help);
        addAndMakeVisible(button);
    };
    configureButton(singleButton, "single", "help.routing");
    configureButton(dualButton, ids::dual, "help.routing");
    configureButton(panLinkButton, ids::panLink, "help.panLink");
    configureButton(percentButton, "levels.percent", "help.tracks.units");
    configureButton(dbButton, "levels.db", "help.tracks.units");
    percentButton.onClick = [this] { setLevelUnits(false); };
    dbButton.onClick = [this] { setLevelUnits(true); };
    setLevelUnits(false);

    singleButton.onClick = [this] { setDual(false); };
    dualButton.onClick = [this] { setDual(true); };
    panLinkButton.onClick = [this]
    {
        if (!ui::readMixer(processor).dual)
            return;
        {
            const juce::ScopedValueSetter guard(writingMixer, true);
            processor.enableTracksMixer();
            const auto mixer = ui::readMixer(processor);
            if (mixer.linked)
                 writeMixerSlider(tracks[2].pan, mixer.pan[2], false);
            linkAttachment->setValueAsCompleteGesture(mixer.linked ? 0.f : 1.f);
        }
        updateMixer();
    };

    const auto attach = [this, &state](const char* id)
    {
        return std::make_unique<juce::ParameterAttachment>(*state.getParameter(id), [this](float) { updateMixer(); });
    };
    for (size_t row = 0; row < tracks.size(); ++row)
    {
        auto& track = tracks[row];
        styleLabel(track.name, 16.f);
        addAndMakeVisible(track.name);
        if (row == 0)
        {
            track.pitchStatus.setComponentID("originalPitchStatus");
            styleLabel(track.pitchStatus, 11.f);
            track.pitchStatus.setColour(juce::Label::textColourId, ui::dim);
            setHelpKey(track.name, "help.tracks.clean");
            setHelpKey(track.pitchStatus, "help.tracks.clean");
            addAndMakeVisible(track.pitchStatus);
        }
        configureButton(track.mute, kMuteIds[row], "help.tracks.mute");
        track.muteAttachment = attach(kMuteIds[row]);
        track.mute.onClick = [this, row]
        {
            {
                const juce::ScopedValueSetter guard(writingMixer, true);
                processor.enableTracksMixer();
                tracks[row].muteAttachment->setValueAsCompleteGesture(ui::readMixer(processor).muted[row] ? 0.f : 1.f);
            }
            updateMixer();
        };
        configureButton(track.solo, kSoloIds[row], "help.tracks.solo");
        track.solo.setToggleable(true);
        track.solo.setColour(juce::TextButton::buttonOnColourId, ui::amber);
        track.solo.setColour(juce::TextButton::textColourOnId, ui::ink);
        track.soloAttachment = attach(kSoloIds[row]);
        track.solo.onClick = [this, row]
        {
            if (!tracks[row].solo.isVisible())
                return;
            {
                const juce::ScopedValueSetter guard(writingMixer, true);
                processor.enableTracksMixer();
                tracks[row].soloAttachment->setValueAsCompleteGesture(ui::readMixer(processor).soloed[row] ? 0.f : 1.f);
            }
            updateMixer();
        };

        const auto bindSlider = [this, row](MixerSlider& control)
        {
            auto& slider = control.slider;
            slider.onValueChange = [this, row, &control] { editMixerSlider(row, control); };
            slider.onDragStart = [&control] { control.dragging = true; };
            slider.onDragEnd = [this, &control]
            {
                control.dragging = false;
                endMixerGestures();
            };
            slider.sendLookAndFeelChange();
        };
        const auto configurePitch = [&](MixerSlider& control, const char* id)
        {
            auto& slider = control.slider;
            slider.setComponentID(id);
            slider.getProperties().set("bipolar", true);
            slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            slider.setRotaryParameters(juce::degreesToRadians(222.f), juce::degreesToRadians(498.f), true);
            slider.setMouseDragSensitivity(145);
            slider.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 49, 18);
            setHelpKey(slider, "help.tracks.pitch");
            addAndMakeVisible(slider);
            auto& parameter = *state.getParameter(id);
            const auto range = parameter.getNormalisableRange();
            slider.setRange(range.start, range.end, range.interval);
            slider.setDoubleClickReturnValue(true, parameter.convertFrom0to1(parameter.getDefaultValue()));
            slider.textFromValueFunction = [this, &slider](double value)
            {
                return displayDuringEdit(slider, (value > 0.0 ? "+" : "") + ui::number(value, 0, lang));
            };
            slider.valueFromTextFunction = [&slider](const juce::String& input)
            {
                return ui::parseNumber(input, {}).value_or(slider.getValue());
            };
            control.attachment = std::make_unique<juce::ParameterAttachment>(parameter, [this, row, &slider](float value)
            {
                slider.setValue(value, juce::dontSendNotification);
                if (row == 0)
                    updateOriginalPitchStatus();
            });
            control.attachment->sendInitialUpdate();
            bindSlider(control);
        };
        configurePitch(track.pitch, kPitchIds[row]);
        configurePitch(track.fine, kFineIds[row]);

        const auto configureFader = [&](MixerSlider& fader, const char* id, bool pan)
        {
            auto& slider = fader.slider;
            slider.setComponentID(id);
            if (pan)
                slider.getProperties().set("pan", true);
            slider.setSliderSnapsToMousePosition(false);
            slider.setTextBoxStyle(juce::Slider::TextBoxAbove, false, 92, 18);
            setHelpKey(slider, pan ? "help.tracks.pan" : "help.tracks.level");
            addAndMakeVisible(slider);
            auto& parameter = *state.getParameter(id);
            if (pan)
                slider.setRange(-100., 100., 1.);
            else
                slider.setNormalisableRange(ui::levelRange());
            slider.setDoubleClickReturnValue(true, parameter.convertFrom0to1(parameter.getDefaultValue()));
            slider.textFromValueFunction = [this, &slider, pan](double value)
            {
                juce::String formatted;
                if (pan)
                    formatted = ui::panText(value, lang);
                else if (!decibels)
                    formatted = ui::number(100.0 * ui::amplitude(value), 2, lang) + "%";
                else
                    formatted = (value <= ui::silentDb ? juce::String::fromUTF8("−∞") : ui::number(value, 2, lang))
                                + " " + text("unit.dB");
                return displayDuringEdit(slider, formatted);
            };
            slider.valueFromTextFunction = [this, &slider, pan](const juce::String& input)
            {
                return (pan ? ui::parsePan(input) : ui::parseLevel(input, decibels)).value_or(slider.getValue());
            };
            fader.attachment = attach(id);
            bindSlider(fader);
        };
        configureFader(track.pan, kPanIds[row], true);
        configureFader(track.level, kGainIds[row], false);
    }
    modeAttachment = attach(ids::dual);
    linkAttachment = attach(ids::panLink);
    legacyPanAttachments[0] = attach(ids::panL);
    legacyPanAttachments[1] = attach(ids::panR);
    updateMixer();
}

void DoubleGeneratorEditor::setDual(bool dual)
{
    if (ui::readMixer(processor).dual == dual)
        return;
    {
        const juce::ScopedValueSetter guard(writingMixer, true);
        processor.enableTracksMixer();
        modeAttachment->setValueAsCompleteGesture(dual ? 1.f : 0.f);
    }
    updateMixer();
}

void DoubleGeneratorEditor::setLevelUnits(bool useDb)
{
    decibels = useDb;
    percentButton.setToggleState(!useDb, juce::dontSendNotification);
    dbButton.setToggleState(useDb, juce::dontSendNotification);
    for (auto& track : tracks)
        track.level.slider.updateText();
}

void DoubleGeneratorEditor::updateMixer()
{
    if (writingMixer)
        return;
    const auto values = ui::readMixer(processor);
    if (shownDual != values.dual)
    {
        shownDual = values.dual;
        singleButton.setToggleState(!values.dual, juce::dontSendNotification);
        dualButton.setToggleState(values.dual, juce::dontSendNotification);
        panLinkButton.setVisible(values.dual);
        auto& second = tracks[2];
        for (auto* slider : { &second.pitch.slider, &second.fine.slider, &second.pan.slider, &second.level.slider })
        {
            if (!values.dual)
                slider->hideTextBox(true);
            slider->setVisible(values.dual);
        }
        second.name.setVisible(values.dual);
        second.mute.setVisible(values.dual);
        second.solo.setVisible(values.dual);
        analysisView.setDualMode(values.dual);
        const auto timingHelp = values.dual ? "help.timing.dual" : "help.timing";
        setHelpKey(knobs.front().label, timingHelp);
        setHelpKey(knobs.front().slider, timingHelp);
        knobs.front().slider.setTooltip(text(timingHelp));
        setHelpKey(analysisView, values.dual ? "help.view.dual" : "help.view");
        auto* control = hovered.getComponent();
        showHelpFor(control != nullptr && control->isVisible() ? control : nullptr);
        resized();
    }
    panLinkButton.setToggleState(values.linked, juce::dontSendNotification);
    for (size_t row = 0; row < tracks.size(); ++row)
    {
        auto& track = tracks[row];
        track.pan.slider.setValue(values.pan[row], juce::dontSendNotification);
        track.level.slider.setValue(values.db[row], juce::dontSendNotification);
        track.mute.setToggleState(values.muted[row], juce::dontSendNotification);
        track.solo.setToggleState(values.soloed[row], juce::dontSendNotification);
        const auto tint = ui::channels[row].withAlpha(values.silenced[row] ? 0.36f : 1.f);
        for (auto* slider : { &track.pan.slider, &track.level.slider })
            if (slider->findColour(juce::Slider::trackColourId) != tint)
            {
                slider->setColour(juce::Slider::trackColourId, tint);
                repaint(track.nameArea);
            }
        for (auto* slider : { &track.pitch.slider, &track.fine.slider })
            if (slider->findColour(juce::Slider::rotarySliderFillColourId) != tint)
                slider->setColour(juce::Slider::rotarySliderFillColourId, tint);
    }
}

void DoubleGeneratorEditor::updateOriginalPitchStatus()
{
    auto& original = tracks[0];
    const double cents = 100.0 * original.pitch.slider.getValue() + original.fine.slider.getValue();
    original.pitchStatus.setText(text(cents == 0.0 ? "tracks.clean" : "tracks.shifted"), juce::dontSendNotification);
}

void DoubleGeneratorEditor::editMixerSlider(size_t row, MixerSlider& edited)
{
    if (writingMixer)
        return;
    const auto value = static_cast<float>(edited.slider.getValue());
    if (!edited.slider.isVisible())
        return;
    {
        const juce::ScopedValueSetter guard(writingMixer, true);
        processor.enableTracksMixer();
        if (&edited == &tracks[row].pan && row != 0 && ui::readMixer(processor).linked)
        {
            const float first = row == 1 ? value : -value;
            writeMixerSlider(tracks[1].pan, first, edited.dragging);
            writeMixerSlider(tracks[2].pan, -first, edited.dragging);
        }
        else
            writeMixerSlider(edited, value, edited.dragging);
    }
    updateMixer();
}

void DoubleGeneratorEditor::writeMixerSlider(MixerSlider& control, float value, bool continuous)
{
    if (continuous && !control.gestureOpen)
    {
        control.attachment->beginGesture();
        control.gestureOpen = true;
    }
    if (control.gestureOpen)
        control.attachment->setValueAsPartOfGesture(value);
    else
        control.attachment->setValueAsCompleteGesture(value);
}

void DoubleGeneratorEditor::endMixerGestures()
{
    const bool doublePanDragging = tracks[1].pan.dragging || tracks[2].pan.dragging;
    const auto close = [](MixerSlider& control, bool ownedByPartner)
    {
        if (control.gestureOpen && !control.dragging && !ownedByPartner)
        {
            control.gestureOpen = false;
            control.attachment->endGesture();
        }
    };
    for (size_t row = 0; row < tracks.size(); ++row)
    {
        close(tracks[row].level, false);
        close(tracks[row].pitch, false);
        close(tracks[row].fine, false);
        // A linked double-pan drag may own both pan gestures.
        close(tracks[row].pan, row != 0 && doublePanDragging);
    }
}

void DoubleGeneratorEditor::timerCallback()
{
    syncPresetControls();
    // State restoration publishes the legacy flag after APVTS parameter callbacks.
    updateMixer();
}

void DoubleGeneratorEditor::setLanguage(Lang newLang)
{
    lang = newLang;
    languageBox.setSelectedId(static_cast<int>(lang) + 1, juce::dontSendNotification);
    languageBox.setTitle(text("language"));
    singleButton.setButtonText(text("routing.single"));
    dualButton.setButtonText(text("routing.dual"));
    panLinkButton.setButtonText(text("routing.link"));
    dbButton.setButtonText(text("unit.dB"));

    for (size_t row = 0; row < tracks.size(); ++row)
    {
        auto& track = tracks[row];
        const auto name = text(kTrackNames[row]);
        track.name.setText(name, juce::dontSendNotification);
        track.mute.setTitle(text("tracks.mute") + ": " + name);
        track.solo.setTitle(text("tracks.solo") + ": " + name);
        track.solo.setHelpText(text("help.tracks.solo"));
        track.pitch.slider.setTitle(text("tracks.pitch") + ": " + name);
        track.fine.slider.setTitle(text("tracks.fine") + ": " + name);
        track.pan.slider.setTitle(text("tracks.pan") + ": " + name);
        track.level.slider.setTitle(text("tracks.level") + ": " + name);
        for (auto* slider : { &track.pitch.slider, &track.fine.slider, &track.pan.slider, &track.level.slider })
        {
            slider->updateText();
            enableReadoutKeyboard(*slider);
        }
    }
    updateOriginalPitchStatus();

    for (size_t i = 0; i < groups.size(); ++i)
        groups[i].frame.setText(text(kGroupKeys[i]));
    for (size_t i = 0; i < knobs.size(); ++i)
    {
        auto& knob = knobs[i];
        knob.label.setText(text(std::string("knob.") + kKnobIds[i]), juce::dontSendNotification);
        knob.slider.setTitle(knob.label.getText());
        const auto unit = processor.apvts.getParameter(kKnobIds[i])->getLabel();
        knob.slider.setTextValueSuffix(" " + (unit == "%" ? unit : text(("unit." + unit).toStdString())));
        knob.slider.updateText();
        enableReadoutKeyboard(knob.slider);
    }
    seedLabel_.setText(text("seed"), juce::dontSendNotification);
    seedSlider.setTitle(text("seed"));
    enableReadoutKeyboard(seedSlider);
    randomButton_.setButtonText(text("random"));

    presetLabel.setText(text("preset"), juce::dontSendNotification);
    presetBox.setTitle(text("preset"));
    presetBox.setTextWhenNothingSelected(text("preset"));
    saveButton.setButtonText(text("preset.save"));
    deleteButton.setButtonText(text("preset.delete"));
    refreshPresets(false);

    std::function<void(juce::Component&)> setTooltips = [&](juce::Component& parent)
    {
        for (auto* child : parent.getChildren())
        {
            const auto* key = child->getProperties().getVarPointer(helpKeyId());
            if (auto* client = dynamic_cast<juce::SettableTooltipClient*>(child); client != nullptr && key != nullptr)
                client->setTooltip(text(key->toString().toStdString()));
            setTooltips(*child);
        }
    };
    setTooltips(*this);
    analysisView.setLanguage(lang);
    showHelpFor(hovered.getComponent());
    repaint();
}

void DoubleGeneratorEditor::showHelpFor(juce::Component* c)
{
    while (c != nullptr && c != this && !c->getProperties().contains(helpKeyId()))
        c = c->getParentComponent();
    hovered = c != this ? c : nullptr;
    if (hovered == nullptr)
    {
        helpBar_.setText(text("help.default") + juce::String::fromUTF8(" · ") + text("latency") + " 400 "
                             + text("unit.ms"), juce::dontSendNotification);
        return;
    }
    helpBar_.setText(text(hovered->getProperties()[helpKeyId()].toString().toStdString()), juce::dontSendNotification);
}

void DoubleGeneratorEditor::mouseEnter(const juce::MouseEvent& e)
{
    showHelpFor(e.eventComponent);
}

void DoubleGeneratorEditor::mouseExit(const juce::MouseEvent&)
{
    showHelpFor(nullptr);
}

const juce::Label& DoubleGeneratorEditor::knobLabel(std::string_view paramId) const
{
    for (size_t i = 0; i < knobs.size(); ++i)
        if (paramId == kKnobIds[i])
            return knobs[i].label;
    jassertfalse;
    return knobs.front().label;
}

juce::Slider& DoubleGeneratorEditor::knobSlider(std::string_view paramId)
{
    for (size_t i = 0; i < knobs.size(); ++i)
        if (paramId == kKnobIds[i])
            return knobs[i].slider;
    jassertfalse;
    return knobs.front().slider;
}

DoubleGeneratorEditor::~DoubleGeneratorEditor()
{
    stopTimer();
    for (auto& track : tracks)
        for (auto* control : { &track.pitch, &track.fine, &track.pan, &track.level })
        {
            control->slider.onDragEnd = nullptr;
            control->dragging = false;
        }
    endMixerGestures();
    messageBox.close();
    nameDialog.reset();
    setLookAndFeel(nullptr);
}

void DoubleGeneratorEditor::paint(juce::Graphics& g)
{
    g.fillAll(ui::surface);
    g.setColour(ui::rule);
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 9.f, 1.f);
    g.drawHorizontalLine(kHeaderHeight, 1.f, static_cast<float>(getWidth() - 1));
    g.drawHorizontalLine(kKnobTop, kMargin, static_cast<float>(getWidth() - kMargin));
    g.drawHorizontalLine(kHelpTop, 1.f, static_cast<float>(getWidth() - 1));

    if (mascots != nullptr)
        mascots->drawWithin(g, { 27.f, 15.f, 62.f, 48.f }, juce::RectanglePlacement::centred, 1.f);
    g.setColour(ui::ink);
    g.setFont(juce::FontOptions(29.f, juce::Font::bold | juce::Font::italic));
    g.drawText("Double Generator", 100, 13, 300, 50, juce::Justification::centredLeft);

    const auto drawColumnTitle = [&](const char* key, int x, int w)
    {
        g.setColour(ui::dim);
        g.setFont(juce::FontOptions(12.f, juce::Font::bold));
        g.drawText(text(key).toUpperCase(), x, kMixerTop, w, ui::rulerHeight, juce::Justification::centredLeft);
    };
    drawColumnTitle("tracks.channel", tracks[0].nameArea.getX(), kChannelWidth);
    drawColumnTitle("tracks.pan", tracks[0].panArea.getX(), kPanWidth);
    drawColumnTitle("tracks.level", tracks[0].levelArea.getX(), 86);
    g.drawText(text("tracks.pitch"), tracks[0].pitchArea.getX(), kMixerTop, kPitchWidth, ui::rulerHeight,
               juce::Justification::centred);
    g.drawText(text("tracks.fine"), tracks[0].fineArea.getX(), kMixerTop, kPitchWidth, ui::rulerHeight,
               juce::Justification::centred);

    for (size_t row = 0; row < (shownDual == true ? 3u : 2u); ++row)
    {
        auto& track = tracks[row];
        for (const auto column : { track.nameArea, track.pitchArea, track.fineArea, track.panArea, track.levelArea })
        {
            g.setColour(ui::rule);
            g.fillRect(column.withHeight(1));
        }
        g.setColour(track.level.slider.findColour(juce::Slider::trackColourId));
        const auto stripe = track.nameArea.withWidth(3).withSizeKeepingCentre(3, 34);
        g.fillRoundedRectangle(stripe.toFloat(), 1.5f);

        const auto& pan = track.pan.slider;
        g.setColour(ui::dim);
        g.setFont(juce::FontOptions(11.f));
        g.drawText(text("tracks.panShort"), pan.getX() + 4, pan.getY(), 55, 18, juce::Justification::centredLeft);
        g.setFont(juce::FontOptions(10.f));
        for (const auto key : { "tracks.left", "tracks.mid", "tracks.right" })
        {
            const auto j = key == std::string_view("tracks.left") ? juce::Justification::centredLeft
                           : key == std::string_view("tracks.right") ? juce::Justification::centredRight
                                                                     : juce::Justification::centred;
            g.drawText(text(key), pan.getX() + 5, pan.getY() + 40, pan.getWidth() - 10, 12, j);
        }
        if (row == 0)
        {
            g.setFont(juce::FontOptions(11.f));
            const auto& level = track.level.slider;
            g.drawText("100% = 0 " + text("unit.dB"), level.getX() + 4, level.getY() + 40,
                       level.getWidth() - 8, 12, juce::Justification::centredLeft);
        }
    }

    for (size_t i = 0; i < groups.size(); ++i)
    {
        const auto& frame = groups[i].frame;
        if (i != 0)
        {
            g.setColour(ui::rule);
            g.fillRect(frame.getBounds().withWidth(1));
        }
        auto label = frame.getBounds().withTrimmedLeft(i == 0 ? 5 : 14).removeFromTop(19);
        g.setColour(ui::groups[i]);
        g.setFont(juce::FontOptions(12.f, juce::Font::bold));
        g.drawText(frame.getText().toUpperCase(), label, juce::Justification::centredLeft);
    }
    const float helpY = static_cast<float>(helpBar_.getBounds().getCentreY());
    g.setColour(ui::dim);
    g.drawEllipse(static_cast<float>(kMargin), helpY - 6.f, 12.f, 12.f, 1.f);
    g.fillRect(kMargin + 5.5f, helpY - 1.f, 1.f, 4.5f);
    g.fillEllipse(kMargin + 5.4f, helpY - 3.5f, 1.2f, 1.2f);
}

void DoubleGeneratorEditor::resized()
{
    if (getWidth() == 0)
        return;
    auto header = getLocalBounds().withY(15).withHeight(49).reduced(kMargin, 0);
    const auto field = [&header](int width) { return header.removeFromRight(width).withY(32).withHeight(31); };
    languageBox.setBounds(field(46));
    header.removeFromRight(13);
    randomButton_.setBounds(field(32));
    header.removeFromRight(4);
    seedSlider.setBounds(field(79));
    seedLabel_.setBounds(seedSlider.getX(), 15, 79, 16);
    header.removeFromRight(13);
    deleteButton.setBounds(field(76));
    header.removeFromRight(4);
    saveButton.setBounds(field(81));
    header.removeFromRight(4);
    nextButton.setBounds(field(22));
    presetBox.setBounds(field(214));
    prevButton.setBounds(field(22));
    presetLabel.setBounds(presetBox.getX(), 15, presetBox.getWidth(), 16);

    singleButton.setBounds(kMargin, 93, 108, 31);
    dualButton.setBounds(kMargin + 107, 93, 108, 31);
    panLinkButton.setBounds(getWidth() - kMargin - 192, 93, 192, 31);

    auto columns = juce::Rectangle<int>(kMargin, kMixerTop, getWidth() - 2 * kMargin, kMixerHeight);
    const auto names = columns.removeFromLeft(kChannelWidth);
    columns.removeFromLeft(kGap);
    const auto levels = columns.removeFromRight(kLevelWidth);
    columns.removeFromRight(kGap);
    const auto pans = columns.removeFromRight(kPanWidth);
    columns.removeFromRight(kGap);
    const auto fine = columns.removeFromRight(kPitchWidth);
    const auto pitch = columns.removeFromRight(kPitchWidth);
    columns.removeFromRight(kGap);
    analysisView.setBounds(columns);
    dbButton.setBounds(levels.getRight() - 30, kMixerTop + 3, 30, 18);
    percentButton.setBounds(dbButton.getX() - 25, kMixerTop + 3, 22, 18);
    const int rows = shownDual == true ? 3 : 2;
    for (int row = 0; row < rows; ++row)
    {
        const int trackHeight = kMixerHeight - ui::rulerHeight;
        const int first = kMixerTop + ui::rulerHeight + row * trackHeight / rows;
        const int last = kMixerTop + ui::rulerHeight + (row + 1) * trackHeight / rows;
        auto& track = tracks[static_cast<size_t>(row)];
        track.nameArea = names.withY(first).withHeight(last - first);
        track.pitchArea = pitch.withY(first).withHeight(last - first);
        track.fineArea = fine.withY(first).withHeight(last - first);
        track.panArea = pans.withY(first).withHeight(last - first);
        track.levelArea = levels.withY(first).withHeight(last - first);
        const int centre = track.nameArea.getCentreY();
        const int labelX = names.getX() + 11;
        const int nameY = centre - (row == 0 ? 30 : 23);
        const int buttonY = centre + (row == 0 ? 8 : 1);
        track.name.setBounds(labelX, nameY, names.getRight() - labelX, 22);
        if (row == 0)
            track.pitchStatus.setBounds(labelX, nameY + 22, names.getRight() - labelX, 14);
        track.mute.setBounds(labelX, buttonY, 26, 22);
        track.solo.setBounds(labelX + 30, buttonY, 26, 22);
        track.pitch.slider.setBounds(track.pitchArea.withSizeKeepingCentre(kPitchWidth, 72));
        track.fine.slider.setBounds(track.fineArea.withSizeKeepingCentre(kPitchWidth, 72));
        track.pan.slider.setBounds(pans.getX(), centre - 25, kPanWidth, 40);
        track.level.slider.setBounds(levels.getX(), centre - (row == 0 ? 25 : 20), kLevelWidth, 40);
        track.pan.slider.setMouseDragSensitivity(kPanWidth - 12);
        track.level.slider.setMouseDragSensitivity(kLevelWidth - 12);
    }

    auto bank = juce::Rectangle<int>(kMargin, kKnobTop + 12, getWidth() - 2 * kMargin, 131);
    const int knobWidth = bank.getWidth() / 10;
    for (auto& group : groups)
    {
        auto bounds = bank.removeFromLeft(group.numKnobs == 1 ? bank.getWidth() : knobWidth * group.numKnobs);
        group.frame.setBounds(bounds);
        bounds = bounds.reduced(5, 0).withTrimmedTop(21);
        for (int i = 0; i < group.numKnobs; ++i)
        {
            auto& knob = knobs[static_cast<size_t>(group.firstKnob + i)];
            auto cell = bounds.removeFromLeft(bounds.getWidth() / (group.numKnobs - i));
            knob.label.setBounds(cell.removeFromTop(17));
            knob.slider.setBounds(cell.removeFromTop(93));
        }
    }
    helpBar_.setBounds(kMargin + 19, kHelpTop + 1, getWidth() - 2 * kMargin - 19, getHeight() - kHelpTop - 2);
}

void DoubleGeneratorEditor::syncPresetControls()
{
    if (processor.presets.currentName() != shownPreset || processor.presets.isModified() != shownModified)
        refreshPresets(false);
}

// Factory presets show translated names, user presets their file names; the current one gets " *" if modified.
void DoubleGeneratorEditor::refreshPresets(bool rescan)
{
    const auto& pm = processor.presets;
    const juce::String current = pm.currentName();
    const bool modified = pm.isModified();
    const auto indexOf = [&]
    {
        for (size_t i = 0; i < presetList.size(); ++i)
            if (presetList[i].name == current)
                return static_cast<int>(i);
        return -1;
    };
    if (rescan)
        presetList = pm.list();
    int selected = indexOf();
    if (selected < 0 && current.isNotEmpty() && ! rescan) // e.g. a project using a preset saved elsewhere
    {
        presetList = pm.list();
        selected = indexOf();
    }

    presetBox.clear(juce::dontSendNotification);
    bool userHeading = false;
    presetBox.addSectionHeading(text("preset.factory"));
    for (size_t i = 0; i < presetList.size(); ++i)
    {
        const auto& info = presetList[i];
        if (! info.factory && ! userHeading)
        {
            presetBox.addSectionHeading(text("preset.user"));
            userHeading = true;
        }
        const bool isCurrent = static_cast<int>(i) == selected;
        presetBox.addItem(dbl::plugin::PresetManager::displayName(info, lang) + (isCurrent && modified ? " *" : ""),
                          static_cast<int>(i) + 1);
    }
    if (selected >= 0)
        presetBox.setSelectedId(selected + 1, juce::dontSendNotification);
    else if (current.isNotEmpty()) // the preset file is gone: still show which preset the project used
        presetBox.setText(current + (modified ? " *" : ""), juce::dontSendNotification);

    deleteButton.setEnabled(selected >= 0 && ! presetList[static_cast<size_t>(selected)].factory);
    shownPreset = current;
    shownModified = modified;
}

void DoubleGeneratorEditor::stepPreset(int delta)
{
    presetList = processor.presets.list();
    const int n = static_cast<int>(presetList.size());
    int index = -1;
    for (int i = 0; i < n; ++i)
        if (presetList[static_cast<size_t>(i)].name == processor.presets.currentName())
            index = i;
    index = index < 0 ? (delta > 0 ? 0 : n - 1) : ((index + delta) % n + n) % n;
    processor.presets.load(presetList[static_cast<size_t>(index)]);
    refreshPresets(false);
}

void DoubleGeneratorEditor::askPresetName()
{
    const juce::String current = processor.presets.currentName();
    const bool currentIsUser = dbl::plugin::PresetManager::isValidUserName(current); // factory names are not
    nameDialog = std::make_unique<juce::AlertWindow>(text("preset.saveTitle"), text("preset.namePrompt"),
                                                     juce::MessageBoxIconType::NoIcon);
    nameDialog->addTextEditor("name", currentIsUser ? current : juce::String());
    nameDialog->addButton(text("button.ok"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    nameDialog->addButton(text("button.cancel"), 0, juce::KeyPress(juce::KeyPress::escapeKey));
    addAndMakeVisible(*nameDialog);
    nameDialog->setCentrePosition(getLocalBounds().getCentre());
    nameDialog->enterModalState(true, juce::ModalCallbackFunction::create(
                                          [safe = SafePointer<DoubleGeneratorEditor>(this)](int result)
                                          {
                                              if (safe == nullptr || safe->nameDialog == nullptr)
                                                  return;
                                              const auto name = safe->nameDialog->getTextEditorContents("name").trim();
                                              safe->nameDialog->setVisible(false);
                                              if (result == 1)
                                                  safe->savePreset(name, false);
                                          }));
    if (auto* field = nameDialog->getTextEditor("name"))
        field->grabKeyboardFocus();
}

void DoubleGeneratorEditor::savePreset(const juce::String& name, bool overwriteConfirmed)
{
    auto& pm = processor.presets;
    if (! dbl::plugin::PresetManager::isValidUserName(name))
    {
        showMessage(text("preset.invalidName"));
        return;
    }
    if (! overwriteConfirmed)
        for (const auto& info : pm.list())
            if (! info.factory && info.name.equalsIgnoreCase(name))
            {
                confirm(text("preset.overwrite") + "\n\n" + info.name, [this, name] { savePreset(name, true); });
                return;
            }
    if (! pm.saveUser(name))
        showMessage(text("preset.saveFailed"));
    refreshPresets(true);
}

void DoubleGeneratorEditor::deleteSelectedPreset()
{
    const int index = presetBox.getSelectedId() - 1;
    if (index < 0 || index >= static_cast<int>(presetList.size()) || presetList[static_cast<size_t>(index)].factory)
        return;
    const auto info = presetList[static_cast<size_t>(index)];
    confirm(text("preset.deleteConfirm") + "\n\n" + info.name,
            [this, info]
            {
                processor.presets.deleteUser(info);
                refreshPresets(true);
            });
}

// Asynchronous OK/Cancel box over the editor; onOk runs only while the editor exists.
void DoubleGeneratorEditor::confirm(const juce::String& message, std::function<void()> onOk)
{
    const auto options = juce::MessageBoxOptions::makeOptionsOkCancel(juce::MessageBoxIconType::QuestionIcon,
                                                                      text("preset"), message, text("button.ok"),
                                                                      text("button.cancel"))
                             .withParentComponent(this);
    messageBox = juce::AlertWindow::showScopedAsync(options,
                                                    [safe = SafePointer<DoubleGeneratorEditor>(this),
                                                     onOk = std::move(onOk)](int result)
                                                    {
                                                        if (safe != nullptr && result == 1)
                                                            onOk();
                                                    });
}

void DoubleGeneratorEditor::showMessage(const juce::String& message)
{
    const auto options = juce::MessageBoxOptions()
                             .withIconType(juce::MessageBoxIconType::WarningIcon)
                             .withTitle(text("preset"))
                             .withMessage(message)
                             .withButton(text("button.ok"))
                             .withParentComponent(this);
    messageBox = juce::AlertWindow::showScopedAsync(options, nullptr);
}

void DoubleGeneratorEditor::randomiseSeed()
{
    auto* param = processor.apvts.getParameter(ids::seed);
    const auto range = param->getNormalisableRange();
    const int current = static_cast<int>(param->convertFrom0to1(param->getValue()));
    const int count = static_cast<int>(range.end) + 1;
    const int seed = (current + 1 + juce::Random::getSystemRandom().nextInt(count - 1)) % count;

    param->beginChangeGesture();
    param->setValueNotifyingHost(param->convertTo0to1(static_cast<float>(seed)));
    param->endChangeGesture();
}
