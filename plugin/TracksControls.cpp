#include "TracksControls.h"

#include "PluginProcessor.h"

#include <charconv>
#include <cmath>

namespace dbl::plugin::tracks
{
namespace
{
constexpr double maxDb = 6.0;
const double maxAmplitude = std::pow(10.0, maxDb / 20.0);
const auto minus = juce::String::fromUTF8("−");
const auto infinity = juce::String::fromUTF8("∞");

juce::String normalise(juce::String text)
{
    // The host process may be using the C locale, which does not case-fold Cyrillic.
    return text.trim().toLowerCase()
        .replaceCharacters(juce::String::fromUTF8("АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ"),
                           juce::String::fromUTF8("абвгдеёжзийклмнопрстуфхцчшщъыьэюя"))
        .replace(minus, "-").replaceCharacter(',', '.');
}

std::optional<double> decimal(const juce::String& text)
{
    const auto input = text.toStdString();
    const auto* first = input.data();
    const auto* end = first + input.size();
    if (first != end && *first == '+')
    {
        ++first;
        if (first != end && *first == '-')
            return {};
    }
    double value{};
    const auto parsed = std::from_chars(first, end, value, std::chars_format::fixed);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value))
        return {};
    return value;
}

bool takeSuffix(juce::String& text, const juce::String& suffix)
{
    if (suffix.isEmpty() || !text.endsWith(suffix))
        return false;
    text = text.dropLastCharacters(suffix.length()).trimEnd();
    return true;
}

double decibels(double linear)
{
    return linear <= 0.0 ? silentDb : juce::jlimit(silentDb, maxDb, 20.0 * std::log10(linear));
}

class ValueLabel : public juce::Label
{
public:
    explicit ValueLabel(juce::Slider& owner) : slider(owner) {}

    void editorShown(juce::TextEditor* field) override
    {
        field->selectAll();
        Label::editorShown(field);
    }

    void editorAboutToBeHidden(juce::TextEditor* field) override
    {
        Label::editorAboutToBeHidden(field);
        // An automation update during editing is shown after the entry closes.
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<juce::Slider>(&slider)]
        {
            if (safe != nullptr)
                safe->updateText();
        });
    }

private:
    void paint(juce::Graphics& g) override
    {
        if (isBeingEdited())
            return;
        const auto box = getLocalBounds().toFloat().reduced(0.5f);
        g.setColour(findColour(backgroundColourId));
        g.fillRoundedRectangle(box, 3.f);
        g.setColour(findColour(outlineColourId));
        g.drawRoundedRectangle(box, 3.f, 1.f);
        g.setColour(findColour(textColourId));
        g.setFont(getFont());
        const auto textBox = getLocalBounds().reduced(5, 0);
        g.drawText(getText(), textBox, getJustificationType());
        if (isMouseOver())
        {
            g.setColour(dim.withAlpha(0.65f));
            g.drawHorizontalLine(getHeight() - 1, box.getX() + 3.f, box.getRight() - 3.f);
        }
    }

    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }

    juce::Slider& slider;
};
} // namespace

Mixer readMixer(const DoubleGeneratorProcessor& p)
{
    // ParameterAttachment listeners can run before APVTS updates its cached raw values.
    const auto value = [&p](const char* id)
    {
        const auto& parameter = *p.apvts.getParameter(id);
        return parameter.convertFrom0to1(parameter.getValue());
    };
    const bool dual = value(ids::dual) >= 0.5f;
    const bool linked = dual && value(ids::panLink) >= 0.5f;
    const float dry = value(ids::dryGain);
    if (p.usesLegacyRouting())
    {
        const float left = value(ids::panL);
        const std::array muted{ !dual, false, !dual };
        return { dual, linked, { 0.f, dual ? -left : 0.f, linked ? left : value(ids::panR) },
                 { dry, dual ? -6.f : 0.f, -6.f }, muted, {}, muted };
    }
    const float first = value(ids::pan1);
    const std::array muted{ value(ids::muteDry) >= 0.5f, value(ids::mute1) >= 0.5f, value(ids::mute2) >= 0.5f };
    const std::array soloed{ value(ids::soloDry) >= 0.5f, value(ids::solo1) >= 0.5f, value(ids::solo2) >= 0.5f };
    return { dual, linked,
             { value(ids::dryPan), first, linked ? -first : value(ids::pan2) },
             { dry, value(ids::gain1), value(ids::gain2) },
             muted, soloed, silencedTracks(dual, muted, soloed) };
}

void TrackSlider::mouseDrag(const juce::MouseEvent& event)
{
    const juce::ScopedValueSetter guard(mouseDragging, true);
    Slider::mouseDrag(event);
}

double TrackSlider::snapValue(double attemptedValue, DragMode mode)
{
    // Use the projected fader position so relative drags work even off the fader cap.
    if (mouseDragging && mode != notDragging && isHorizontal() && !getProperties().contains("pan")
        && std::abs(getPositionOfValue(attemptedValue) - getPositionOfValue(0.0)) <= 4.f)
        return 0.0;
    return attemptedValue;
}

double amplitude(double db)
{
    return db <= silentDb ? 0.0 : std::pow(10.0, db / 20.0);
}

juce::NormalisableRange<double> levelRange()
{
    return { silentDb, maxDb,
             [](double, double, double position)
             {
                 return decibels(position <= unityPosition ? position / unityPosition
                                  : 1.0 + (position - unityPosition) * (maxAmplitude - 1.0) / (1.0 - unityPosition));
             },
             [](double, double, double db)
             {
                 const auto linear = amplitude(db);
                 return linear <= 1.0 ? linear * unityPosition
                        : unityPosition + (linear - 1.0) * (1.0 - unityPosition) / (maxAmplitude - 1.0);
             } };
}

juce::String number(double value, int digits, Lang lang)
{
    auto text = digits == 0 ? juce::String(static_cast<int>(std::lround(value))) : juce::String(value, digits);
    if (text.containsChar('.'))
        text = text.trimCharactersAtEnd("0").trimCharactersAtEnd(".");
    if (text == "-0")
        text = "0";
    return (lang == Lang::EN ? text : text.replaceCharacter('.', ',')).replace("-", minus);
}

juce::String panText(double value, Lang lang)
{
    if (value == 0.0)
        return tr(lang, "tracks.centre");
    return number(std::abs(value), 0, lang) + " " + tr(lang, value < 0 ? "tracks.left" : "tracks.right");
}

std::optional<double> parsePan(juce::String text)
{
    text = normalise(text);
    for (const auto lang : { Lang::EN, Lang::RU, Lang::ES })
        if (text == normalise(tr(lang, "tracks.centre")))
            return 0.0;
    int direction = 0;
    const auto side = [](juce::juce_wchar c)
    {
        if (juce::String::fromUTF8("liл").containsChar(c))
            return -1;
        if (juce::String::fromUTF8("rdп").containsChar(c))
            return 1;
        return 0;
    };
    if (text.isNotEmpty())
    {
        direction = side(text[0]);
        if (direction != 0)
            text = text.substring(1).trimStart();
        else if ((direction = side(text.getLastCharacter())) != 0)
            text = text.dropLastCharacters(1).trimEnd();
    }
    if (const auto value = decimal(text))
        return std::round(juce::jlimit(-100.0, 100.0, direction == 0 ? *value : direction * std::abs(*value)));
    return {};
}

std::optional<double> parseLevel(juce::String text, bool decibelsDisplay)
{
    text = normalise(text);
    if (takeSuffix(text, "%"))
        decibelsDisplay = false;
    else if (takeSuffix(text, "db") || takeSuffix(text, juce::String::fromUTF8("дб")))
        decibelsDisplay = true;
    if (text == "-inf" || text == "-" + infinity)
        return silentDb;
    if (const auto value = decimal(text))
        return decibelsDisplay ? juce::jlimit(silentDb, maxDb, *value) : decibels(*value / 100.0);
    return {};
}

std::optional<double> parseNumber(juce::String text, const juce::String& unit)
{
    text = normalise(text);
    const auto suffix = normalise(unit);
    if (!takeSuffix(text, suffix))
    {
        if (suffix == juce::String::fromUTF8("дб"))
            takeSuffix(text, "db");
        else if (suffix == juce::String::fromUTF8("мс"))
            takeSuffix(text, "ms");
        else if (suffix == juce::String::fromUTF8("ц"))
            takeSuffix(text, "cents");
    }
    return decimal(text);
}

std::unique_ptr<juce::Drawable> makeMascots()
{
    const auto drawing = juce::parseXML(R"svg(
        <svg viewBox="0 0 74 56" xmlns="http://www.w3.org/2000/svg">
          <g transform="rotate(-14 21 31)" stroke="#202932" stroke-linecap="round" stroke-linejoin="round">
            <path d="M24 28V5c3 3 9 4 15 2-2 6-7 10-15 7" fill="#202932" stroke-width="2"/>
            <path d="m12 40-3 6-6-1m21-3 4 5 6-2m-26-17-4-4" fill="none" stroke-width="2"/>
            <ellipse cx="19" cy="32" rx="14" ry="11.5" fill="#eb9079" stroke-width="2"/>
            <path d="M12 30q2-3 4 0m6-1q2-3 4 0" fill="none" stroke-width="1.65"/>
            <ellipse cx="20" cy="35.5" rx="2.8" ry="2.4" fill="#202932"/>
            <path d="m10 34 2 .2m15-.9 2-.3" stroke="#fff0e3" stroke-width="1.25"/>
          </g>
          <g transform="rotate(13 55 36)" stroke="#202932" stroke-linecap="round" stroke-linejoin="round">
            <path d="M62 35V13c-3 3-8 4-13 3 2 6 7 8 13 6" fill="#202932" stroke-width="2"/>
            <path d="m45 46-2 5-5-1m20-3 6 4 5-3m-3-11 5-3" fill="none" stroke-width="2"/>
            <ellipse cx="53" cy="37" rx="14" ry="11" fill="#57b8aa" stroke-width="2"/>
            <path d="M47 35q1-3 3 0m6 0q2-3 4 0" fill="none" stroke-width="1.65"/>
            <ellipse cx="53" cy="40" rx="2.5" ry="3" fill="#202932"/>
            <path d="m44 39 2 .2m14-.2 2-.2" stroke="#f2fff0" stroke-width="1.25"/>
          </g>
        </svg>)svg");
    return drawing != nullptr ? juce::Drawable::createFromSVG(*drawing) : nullptr;
}

LookAndFeel::LookAndFeel()
{
    setColour(juce::ResizableWindow::backgroundColourId, surface);
    setColour(juce::Slider::rotarySliderOutlineColourId, rail);
    setColour(juce::Label::textColourId, ink);
    setColour(juce::TextButton::textColourOffId, ink);
    setColour(juce::TextButton::textColourOnId, control);
    setColour(juce::TextButton::buttonColourId, control);
    setColour(juce::TextButton::buttonOnColourId, active);
    setColour(juce::ComboBox::backgroundColourId, control);
    setColour(juce::ComboBox::outlineColourId, rule);
    setColour(juce::ComboBox::textColourId, ink);
    setColour(juce::ComboBox::arrowColourId, dim);
    setColour(juce::PopupMenu::backgroundColourId, control);
    setColour(juce::PopupMenu::textColourId, ink);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, active);
    setColour(juce::PopupMenu::highlightedTextColourId, control);
    setColour(juce::AlertWindow::backgroundColourId, surface);
    setColour(juce::AlertWindow::textColourId, ink);
}

void LookAndFeel::drawButtonBackground(juce::Graphics& g, juce::Button& button, const juce::Colour& base,
                                       bool hovered, bool pressed)
{
    const auto face = button.getLocalBounds().toFloat().reduced(0.5f);
    g.setColour((pressed ? base.darker(0.12f) : hovered ? base.contrasting(0.08f) : base)
                    .withMultipliedAlpha(button.isEnabled() ? 1.f : 0.5f));
    g.fillRoundedRectangle(face, 4.f);
    g.setColour(button.hasKeyboardFocus(true) ? juce::Colour(0xff357ede)
                  : button.getToggleState() ? base : rule);
    g.drawRoundedRectangle(face, 4.f, 1.f);
}

void LookAndFeel::drawButtonText(juce::Graphics& g, juce::TextButton& button, bool hovered, bool down)
{
    const auto& id = button.getComponentID();
    if (id != "random" && id != "panLink")
    {
        LookAndFeel_V4::drawButtonText(g, button, hovered, down);
        return;
    }
    g.setColour(button.findColour(button.getToggleState() ? juce::TextButton::textColourOnId
                                                            : juce::TextButton::textColourOffId));
    const float y = static_cast<float>(button.getHeight()) / 2.f;
    if (id == "random")
    {
        const float x = static_cast<float>(button.getWidth()) / 2.f;
        g.drawRoundedRectangle(x - 7.f, y - 7.f, 14.f, 14.f, 3.f, 1.3f);
        for (const auto dot : { juce::Point<float>{ 0, 0 }, { -3.5f, -3.5f }, { 3.5f, -3.5f },
                                { -3.5f, 3.5f }, { 3.5f, 3.5f } })
            g.fillEllipse(x + dot.x - 0.9f, y + dot.y - 0.9f, 1.8f, 1.8f);
        return;
    }
    juce::Path chain;
    chain.startNewSubPath(13, y + 1);
    chain.lineTo(17, y - 3);
    chain.cubicTo(21, y - 7, 26, y - 2, 22, y + 2);
    chain.lineTo(20, y + 4);
    chain.startNewSubPath(17, y - 4);
    chain.lineTo(14, y - 1);
    chain.cubicTo(10, y + 3, 14, y + 8, 18, y + 4);
    chain.lineTo(20, y + 2);
    g.strokePath(chain, { 1.25f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded });
    g.setFont(getTextButtonFont(button, button.getHeight()));
    g.drawFittedText(button.getButtonText(), button.getLocalBounds().withTrimmedLeft(29).withTrimmedRight(6),
                     juce::Justification::centredLeft, 1, 1.f);
}

juce::Font LookAndFeel::getTextButtonFont(juce::TextButton&, int height)
{
    return juce::FontOptions(height <= 20 ? 11.f : 13.f, juce::Font::bold);
}

juce::Font LookAndFeel::getComboBoxFont(juce::ComboBox& combo)
{
    return juce::FontOptions(combo.getWidth() < 64 ? 11.f : 14.f, juce::Font::bold);
}

void LookAndFeel::drawComboBox(juce::Graphics& g, int width, int height, bool down, int arrowX, int arrowY,
                               int arrowWidth, int arrowHeight, juce::ComboBox& combo)
{
    const auto id = combo.getComponentID();
    if (id != "language" && id != "viewWindow")
    {
        LookAndFeel_V4::drawComboBox(g, width, height, down, arrowX, arrowY, arrowWidth, arrowHeight, combo);
        return;
    }
    const auto face = combo.getLocalBounds().toFloat().reduced(0.5f);
    auto background = combo.findColour(juce::ComboBox::backgroundColourId);
    g.setColour(down || combo.isMouseOver(true) ? background.contrasting(0.09f) : background);
    g.fillRoundedRectangle(face, 4.f);
    g.setColour(combo.hasKeyboardFocus(true) ? juce::Colour(0xff357ede) : combo.findColour(juce::ComboBox::outlineColourId));
    g.drawRoundedRectangle(face, 4.f, 1.f);
}

void LookAndFeel::positionComboBoxText(juce::ComboBox& combo, juce::Label& label)
{
    const auto id = combo.getComponentID();
    if (id != "language" && id != "viewWindow")
    {
        LookAndFeel_V4::positionComboBoxText(combo, label);
        return;
    }
    label.setBounds(combo.getLocalBounds().reduced(2, 0));
    label.setFont(getComboBoxFont(combo));
    label.setJustificationType(id == "viewWindow" ? juce::Justification::centredRight : juce::Justification::centred);
}

juce::Slider::SliderLayout LookAndFeel::getSliderLayout(juce::Slider& slider)
{
    const auto bounds = slider.getLocalBounds();
    if (slider.getComponentID() == "seed")
        return { {}, bounds };
    if (slider.isHorizontal())
        return { bounds.withTrimmedTop(18).removeFromTop(22).reduced(6, 0),
                 bounds.withSizeKeepingCentre(92, 18).withY(0)
                     .withX(slider.getProperties().contains("pan") ? bounds.getRight() - 92 : 0) };
    return LookAndFeel_V4::getSliderLayout(slider);
}

juce::Label* LookAndFeel::createSliderTextBox(juce::Slider& slider)
{
    auto* label = new ValueLabel(slider);
    const bool seed = slider.getComponentID() == "seed";
    const bool pan = slider.getProperties().contains("pan");
    const bool mixer = slider.isHorizontal() && !seed;
    label->setEditable(true, false, false);
    label->setFont(juce::FontOptions(mixer || seed ? 14.f : 12.f, juce::Font::bold));
    label->setJustificationType(pan ? juce::Justification::centredRight
                                   : seed || mixer ? juce::Justification::centredLeft : juce::Justification::centred);
    label->setColour(juce::Label::textColourId, ink);
    label->setColour(juce::Label::textWhenEditingColourId, ink);
    label->setColour(juce::Label::backgroundColourId, seed ? control : mixer ? juce::Colours::transparentBlack : inset);
    label->setColour(juce::Label::outlineColourId, mixer ? juce::Colours::transparentBlack : rule);
    label->setColour(juce::Label::backgroundWhenEditingColourId, control);
    label->setColour(juce::Label::outlineWhenEditingColourId, juce::Colour(0xff357ede));
    label->setColour(juce::CaretComponent::caretColourId, ink);
    return label;
}

void LookAndFeel::drawLinearSlider(juce::Graphics& g, int x, int y, int width, int height, float position,
                                   float, float, juce::Slider::SliderStyle, juce::Slider& slider)
{
    if (slider.getComponentID() == "seed")
        return;
    const bool pan = slider.getProperties().contains("pan");
    const auto accent = slider.findColour(juce::Slider::trackColourId);
    const auto centre = static_cast<float>(y) + static_cast<float>(height) / 2.f;
    const float left = static_cast<float>(x);
    const float length = static_cast<float>(width);
    const float origin = left + (pan ? 0.5f * length : 0.f);
    g.setColour(rail);
    g.fillRoundedRectangle(left, centre - 2.f, length, 4.f, 2.f);
    g.setColour(accent);
    g.fillRoundedRectangle(std::min(origin, position), centre - 2.f, std::abs(origin - position), 4.f, 2.f);
    g.setColour(ink.withAlpha(0.66f));
    g.fillRect(left + length * (pan ? 0.5f : static_cast<float>(unityPosition)), centre - 6.f, 1.f, 12.f);
    g.setColour(accent);
    if (pan)
        g.fillEllipse(position - 5.5f, centre - 5.5f, 11.f, 11.f);
    else
    {
        const juce::Rectangle<float> cap(position - 6.f, centre - 8.f, 12.f, 16.f);
        g.setColour(ink.withAlpha(0.17f));
        g.fillRoundedRectangle(cap.translated(0, 1.f), 3.f);
        g.setColour(juce::Colour(0xfffbfcfd));
        g.fillRoundedRectangle(cap, 3.f);
        g.setColour(accent);
        g.drawRoundedRectangle(cap, 3.f, 1.f);
    }
}

void LookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int width, int height, float position,
                                   float start, float end, juce::Slider& slider)
{
    const auto centre = juce::Rectangle<int>(x, y, width, height).toFloat().getCentre();
    const auto accent = slider.findColour(juce::Slider::rotarySliderFillColourId);
    const float angle = start + position * (end - start);
    const bool bipolar = slider.getProperties().contains("bipolar");
    const float scale = bipolar ? 0.68f : 1.f;
    const juce::PathStrokeType stroke(3.f * scale, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    const auto arc = [&](float from, float to, juce::Colour colour)
    {
        juce::Path path;
        path.addCentredArc(centre.x, centre.y, 27.5f * scale, 27.5f * scale, 0.f, from, to, true);
        g.setColour(colour);
        g.strokePath(path, stroke);
    };
    const float origin = bipolar ? (start + end) / 2.f : start;
    arc(start, end, rail);
    if (angle != origin)
        arc(std::min(origin, angle), std::max(origin, angle), accent);
    g.setColour(dim.withAlpha(0.67f));
    for (int i = 0; i <= 10; ++i)
    {
        const float tick = start + (end - start) * static_cast<float>(i) * 0.1f;
        g.drawLine({ centre.getPointOnCircumference((i % 5 == 0 ? 31.5f : 32.5f) * scale, tick),
                     centre.getPointOnCircumference(35.f * scale, tick) });
    }
    const auto face = juce::Rectangle<float>(41.f * scale, 41.f * scale).withCentre(centre);
    g.setColour(ink.withAlpha(0.17f));
    g.fillEllipse(face.translated(0, 2.f).expanded(0.8f));
    g.setColour(juce::Colour(0xfff5f7f8));
    g.fillEllipse(face);
    g.setColour(dim);
    g.drawEllipse(face, 1.f);
    g.setColour(juce::Colours::white.withAlpha(0.48f));
    g.drawEllipse(face.reduced(1.7f), 0.75f);
    g.setColour(accent);
    g.drawLine({ centre.getPointOnCircumference(9.f * scale, angle),
                 centre.getPointOnCircumference(16.f * scale, angle) }, 2.7f * scale);
}
} // namespace dbl::plugin::tracks
