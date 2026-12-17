#include "Parameters.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Settings.h"
#include "Strings.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <thread>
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
using dbl::plugin::Lang;
using dbl::plugin::Settings;
using dbl::plugin::tr;

namespace
{
constexpr Lang kLangs[] = { Lang::EN, Lang::RU, Lang::ES };

struct TemporarySettings
{
    const juce::File file = dbl::plugin::PresetManager::defaultUserDir().getSiblingFile("Language.settings");
    const juce::File previous = Settings::setFileForTesting(file);

    ~TemporarySettings()
    {
        Settings::setFileForTesting(previous);
        file.deleteFile();
    }
};

bool hasKey(std::string_view key)
{
    const auto keys = dbl::plugin::allStringKeys();
    return std::find(keys.begin(), keys.end(), key) != keys.end();
}

bool hasCyrillic(const juce::String& s)
{
    for (const auto c : s)
        if (c >= 0x0400 && c <= 0x04ff)
            return true;
    return false;
}

// Parameter IDs of the ten sound knobs shown by this editor.
std::vector<std::string> knobIds()
{
    DoubleGeneratorProcessor p;
    const juce::StringArray notKnobs{ ids::seed, ids::dual, ids::panL, ids::panR, ids::panLink, ids::dryGain,
                                    "dryPan", "pan1", "pan2", "gain1", "gain2", "muteDry", "mute1", "mute2",
                                    "dryPitch", "dryFine", "pitch1", "fine1", "pitch2", "fine2",
                                    "soloDry", "solo1", "solo2" };
    std::vector<std::string> result;
    for (auto* param : p.getParameters())
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(param);
            withId && ! notKnobs.contains(withId->paramID))
            result.push_back(withId->paramID.toStdString());
    return result;
}

// the help bar without a hovered control: the default hint and the fixed 400 ms latency
juce::String defaultHelp(Lang lang)
{
    return tr(lang, "help.default") + juce::String::fromUTF8(" \u00b7 ") + tr(lang, "latency") + " 400 " + tr(lang, "unit.ms");
}

float plain(DoubleGeneratorProcessor& p, const char* id)
{
    return p.apvts.getParameter(id)->convertFrom0to1(p.apvts.getParameter(id)->getValue());
}

// what a host does: automation and project restore change values without gestures from the editor
void hostSet(DoubleGeneratorProcessor& p, const char* id, float value)
{
    auto* param = p.apvts.getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1(value));
}

// Records parameter notifications of the Dual routing parameters: "panL:begin panL:value panL:end ..."
struct GestureLog : juce::AudioProcessorParameter::Listener
{
    explicit GestureLog(DoubleGeneratorProcessor& proc) : processor(proc)
    {
        for (auto* parameter : processor.getParameters())
            parameter->addListener(this);
    }
    ~GestureLog() override
    {
        for (auto* parameter : processor.getParameters())
            parameter->removeListener(this);
    }

    void parameterValueChanged(int index, float) override { add(index, "value"); }
    void parameterGestureChanged(int index, bool starting) override
    {
        const auto id = idOf(index);
        open[id] += starting ? 1 : -1;
        if (open[id] < 0 || open[id] > 1)
            unbalanced = true;
        add(index, starting ? "begin" : "end");
    }

    juce::String idOf(int index) const
    {
        return dynamic_cast<juce::AudioProcessorParameterWithID*>(processor.getParameters()[index])->paramID;
    }
    void add(int index, const char* what) { events.add(idOf(index) + ":" + what); }
    auto count(const char* id, const char* what) const
    {
        return std::count(events.begin(), events.end(), juce::String(id) + ":" + what);
    }
    bool balanced() const
    {
        for (const auto& [id, n] : open)
            if (n != 0)
                return false;
        return ! unbalanced;
    }
    juce::String sequence() const { return events.joinIntoString(" "); }
    void clear() { events.clear(); }

    DoubleGeneratorProcessor& processor;
    juce::StringArray events;
    std::map<juce::String, int> open;
    bool unbalanced = false;
};

// a drag with the left button from one value of the slider to another
void dragSliderPixels(juce::Slider& s, float from, float to)
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto y = static_cast<float>(s.getHeight()) * 0.5f;
    const juce::Point<float> start(from, y);
    const auto now = juce::Time::getCurrentTime();
    const auto event = [&](juce::Point<float> position, bool dragged)
    {
        return juce::MouseEvent(source, position, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f,
                                0.0f, 0.0f, 0.0f, &s, &s, now, start, now, 1, dragged);
    };
    s.mouseDown(event(start, false));
    for (const float t : { 0.3f, 0.6f, 1.f })
        s.mouseDrag(event({ from + (to - from) * t, y }, true));
    s.mouseUp(event({ to, y }, true));
}

void dragSlider(juce::Slider& s, double from, double to)
{
    dragSliderPixels(s, s.getPositionOfValue(from), s.getPositionOfValue(to));
}

void doubleClick(juce::Slider& slider)
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto position = slider.getLocalBounds().getCentre().toFloat();
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent event(source, position, juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier),
                                1.0f, 0, 0, 0, 0, &slider, &slider, now, position, now, 2, false);
    slider.mouseDoubleClick(event);
}

juce::TextEditor& enterValue(juce::Slider& s, const juce::String& text)
{
    s.showTextBox();
    juce::TextEditor* editor = nullptr;
    for (auto* child : s.getChildren())
        if (auto* label = dynamic_cast<juce::Label*>(child))
            if ((editor = label->getCurrentTextEditor()) != nullptr)
                break;
    REQUIRE(editor != nullptr);
    editor->setText(text, false);
    return *editor;
}

juce::String fieldText(juce::Slider& s)
{
    for (auto* child : s.getChildren())
        if (auto* label = dynamic_cast<juce::Label*>(child))
            return label->getText();
    return {};
}

template <typename Control>
Control& routingControl(DoubleGeneratorEditor& editor, const char* id)
{
    auto* control = dynamic_cast<Control*>(editor.findChildWithID(id));
    REQUIRE(control != nullptr);
    return *control;
}

void pumpRoutingMessages(int ms)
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

template <typename Predicate>
bool waitForRoutingCondition(Predicate ready)
{
    const auto deadline = juce::Time::getMillisecondCounterHiRes() + 1500.0;
    while (!ready())
    {
        if (juce::Time::getMillisecondCounterHiRes() >= deadline)
            return false;
        pumpRoutingMessages(5);
    }
    return true;
}

struct ScopedDesktopEditor
{
    explicit ScopedDesktopEditor(DoubleGeneratorEditor& component)
        : editor(component), wasAlwaysOnTop(component.isAlwaysOnTop()), wasVisible(component.isVisible())
    {
        const auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        REQUIRE(primary != nullptr);
        editor.setCentrePosition(primary->userBounds.getCentre().roundToInt());
        editor.addToDesktop(0);
        editor.setAlwaysOnTop(true);
        editor.setVisible(true);
        editor.toFront(true);
        editor.grabKeyboardFocus();
    }

    ~ScopedDesktopEditor()
    {
        editor.setAlwaysOnTop(wasAlwaysOnTop);
        editor.removeFromDesktop();
        editor.setVisible(wasVisible);
    }

    DoubleGeneratorEditor& editor;
    const bool wasAlwaysOnTop, wasVisible;
};

juce::TextEditor& clickReadout(juce::Slider& slider)
{
    juce::Label* label = nullptr;
    for (auto* child : slider.getChildren())
        if ((label = dynamic_cast<juce::Label*>(child)) != nullptr)
            break;
    REQUIRE(label != nullptr);
    const auto position = label->getLocalBounds().getCentre().toFloat();
    const auto canClick = [&]
    {
        const auto* peer = label->getPeer();
        return peer != nullptr && peer->isFocused() && label->contains(position);
    };
    const bool ready = waitForRoutingCondition(canClick);
    INFO("readout centre hittable: " << label->contains(position)
         << ", peer focused: " << (label->getPeer() != nullptr && label->getPeer()->isFocused()));
    REQUIRE(ready);

    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent event(juce::Desktop::getInstance().getMainMouseSource(), position, {}, 1.f,
                                 0, 0, 0, 0, label, label, now, position, now, 1, false);
    static_cast<juce::Component&>(*label).mouseUp(event);
    auto* field = label->getCurrentTextEditor();
    REQUIRE(field != nullptr);
    return *field;
}

void typeValue(juce::Slider& s, const juce::String& text)
{
    CHECK(enterValue(s, text).keyPressed(juce::KeyPress(juce::KeyPress::returnKey)));
    pumpRoutingMessages(20); // Return posts a JUCE command message to commit the label.
}

void click(juce::Button& b)
{
    REQUIRE(b.isVisible());
    REQUIRE(b.isEnabled());
    b.triggerClick();
    pumpRoutingMessages(20);
}
} // namespace

TEST_CASE("Strings: every key has non-empty text in all languages")
{
    const auto keys = dbl::plugin::allStringKeys();
    REQUIRE(keys.size() >= 60);
    CHECK(std::set<std::string_view>(keys.begin(), keys.end()).size() == keys.size());

    const char* required[] = {
        "title", "group.generation", "group.slicing", "group.variation", "group.output", "seed", "help.seed",
        "random", "help.random", "preset", "help.preset", "preset.save", "help.preset.save", "preset.delete",
        "help.preset.delete", "preset.name.Natural", "preset.name.Tight", "preset.name.Subtle", "preset.name.Loose",
        "preset.name.FastRap", "preset.name.WideChorus", "preset.saveTitle", "preset.namePrompt", "preset.overwrite",
        "preset.deleteConfirm", "language", "help.language", "view.before", "view.after", "view.window",
        "help.view.window", "legend.slower", "legend.faster", "legend.pitch", "legend.phrase", "legend.silence",
        "latency", "help.default",
        "routing.single", "routing.dual", "routing.hint", "routing.panL", "routing.panR", "routing.link",
        "routing.dryGain", "routing.mute", "help.routing", "help.panL", "help.panR", "help.panLink", "help.dryGain",
         "view.after.dual", "help.view.dual", "help.timing.dual", "help.outputGain.dual",
         "tracks.dry", "tracks.one", "tracks.two", "tracks.centre", "help.tracks.clean",
         "help.tracks.pan", "help.tracks.level", "help.tracks.output",
          "tracks.pitch", "tracks.fine", "tracks.shifted", "help.tracks.pitch",
          "tracks.solo", "help.tracks.solo",
    };
    for (const char* key : required)
    {
        INFO(key);
        CHECK(hasKey(key));
    }

    for (const auto key : keys)
        for (const Lang lang : kLangs)
        {
            INFO(std::string(key) << " / " << static_cast<int>(lang));
            const juce::String text = tr(lang, key);
            CHECK(text.isNotEmpty());
            CHECK(text != juce::String(std::string(key)));
            if (key.starts_with("help."))
                CHECK(text.length() <= 220); // fits the help bar
        }
}

TEST_CASE("Strings: RU and ES differ from EN for knob help")
{
    for (const auto& id : knobIds())
    {
        const std::string key = "help." + id;
        INFO(key);
        const juce::String en = tr(Lang::EN, key), ru = tr(Lang::RU, key), es = tr(Lang::ES, key);
        CHECK(ru != en);
        CHECK(es != en);
        CHECK(es != ru);
        CHECK(hasCyrillic(ru)); // decoded as UTF-8
        CHECK(! hasCyrillic(es));
    }
    CHECK(tr(Lang::RU, "knob.timing") != tr(Lang::EN, "knob.timing"));
    CHECK(tr(Lang::ES, "group.output") != tr(Lang::EN, "group.output"));
}

TEST_CASE("Strings: help exists for every knob parameter")
{
    const auto knobs = knobIds();
    REQUIRE(knobs.size() == 10);
    for (const auto& id : knobs)
    {
        INFO(id);
        CHECK(hasKey("knob." + id));
        CHECK(hasKey("help." + id));
    }
}

TEST_CASE("Settings: English is the fallback without a valid saved language")
{
    const TemporarySettings settings;

    SECTION("no settings file")
        REQUIRE_FALSE(settings.file.existsAsFile());

    SECTION("no language key")
    {
        juce::PropertiesFile props(settings.file, {});
        props.setValue("other", "value");
    }

    SECTION("unknown language")
    {
        juce::PropertiesFile props(settings.file, {});
        props.setValue("language", "xx");
    }

    SECTION("malformed settings file")
    {
        REQUIRE(settings.file.getParentDirectory().createDirectory().wasOk());
        REQUIRE(settings.file.replaceWithText("<PROPERTIES><VALUE name=\"language\" val=\"ru\""));
    }

    CHECK(Settings::language() == Lang::EN);
}

TEST_CASE("Settings: explicit language choices round trip")
{
    const TemporarySettings settings;
    for (const Lang lang : { Lang::RU, Lang::ES, Lang::EN })
    {
        Settings::setLanguage(lang);
        CHECK(Settings::language() == lang);
    }
}

TEST_CASE("Editor routing: Single keeps the original and first double visible")
{
    DoubleGeneratorProcessor p;
    hostSet(p, ids::dual, 0);
    DoubleGeneratorEditor editor(p);
    auto& single = routingControl<juce::Button>(editor, "single");
    auto& dual = routingControl<juce::Button>(editor, ids::dual);
    auto& left = routingControl<juce::Slider>(editor, ids::pan1);
    auto& right = routingControl<juce::Slider>(editor, ids::pan2);
    auto& link = routingControl<juce::Button>(editor, ids::panLink);
    auto& dry = routingControl<juce::Slider>(editor, ids::dryGain);

    for (const auto lang : kLangs)
    {
        editor.setLanguage(lang);
        CHECK(single.getButtonText() == tr(lang, "routing.single"));
        CHECK(dual.getButtonText() == tr(lang, "routing.dual"));
        CHECK(single.getToggleState());
        CHECK_FALSE(dual.getToggleState());
        CHECK(left.isVisible());
        CHECK(dry.isVisible());
        CHECK_FALSE(right.isVisible());
        CHECK_FALSE(link.isVisible());
        CHECK_FALSE(routingControl<juce::Button>(editor, ids::mute2).isVisible());

        click(dual);
        CHECK(plain(p, ids::dual) == 1);
        CHECK_FALSE(single.getToggleState());
        CHECK(dual.getToggleState());
        CHECK(link.getButtonText() == tr(lang, "routing.link"));
        CHECK(link.getTooltip() == tr(lang, "help.panLink"));
        CHECK(right.isVisible());
        CHECK(link.isVisible());
        CHECK(routingControl<juce::Button>(editor, ids::mute2).isVisible());
        click(single);
        CHECK(plain(p, ids::dual) == 0);
    }
}

TEST_CASE("Editor routing: linked drags and numeric edits write both pans with balanced gestures")
{
    DoubleGeneratorProcessor p;
    hostSet(p, ids::dual, 1);
    hostSet(p, ids::panLink, 1);
    hostSet(p, ids::pan1, -40);
    hostSet(p, ids::pan2, 10);
    DoubleGeneratorEditor editor(p);
    auto& left = routingControl<juce::Slider>(editor, ids::pan1);
    auto& right = routingControl<juce::Slider>(editor, ids::pan2);
    GestureLog log(p);

    const auto verifyEdit = [&](double expected, bool continuous)
    {
        CHECK(plain(p, ids::pan1) == expected);
        CHECK(plain(p, ids::pan2) == -expected);
        CHECK(left.getValue() == expected);
        CHECK(right.getValue() == -expected);
        for (const auto* id : { ids::pan1, ids::pan2 })
        {
            CHECK(log.count(id, "begin") == 1);
            CHECK(log.count(id, "end") == 1);
            CHECK(log.count(id, "value") >= (continuous ? 2 : 1));
            const auto prefix = juce::String(id) + ":";
            juce::StringArray trace;
            for (const auto& event : log.events)
                if (event.startsWith(prefix))
                    trace.add(event);
            REQUIRE(trace.size() >= 3);
            CHECK(trace[0] == prefix + "begin");
            CHECK(trace[trace.size() - 1] == prefix + "end");
        }
        CHECK(log.balanced());
        log.clear();
    };
    CHECK(left.getValue() == -40);
    CHECK(right.getValue() == 40);
    dragSlider(left, -40, -60);
    verifyEdit(-60, true);
    dragSlider(right, 60, 30);
    verifyEdit(-30, true);
    typeValue(left, juce::String::fromUTF8("75 Л"));
    verifyEdit(-75, false);
    typeValue(right, "25");
    verifyEdit(-25, false);

    hostSet(p, ids::pan2, 90);
    log.clear();
    click(routingControl<juce::Button>(editor, ids::panLink));
    CHECK(plain(p, ids::panLink) == 0);
    CHECK(plain(p, ids::pan2) == 25);
    CHECK(right.getValue() == 25);
    CHECK(log.sequence() == "pan2:begin pan2:value pan2:end panLink:begin panLink:value panLink:end");
    CHECK(log.balanced());
    typeValue(right, "50");
    CHECK(plain(p, ids::pan2) == 50);
    CHECK(plain(p, ids::pan1) == -25);
    click(routingControl<juce::Button>(editor, ids::panLink));
    CHECK(plain(p, ids::panLink) == 1);
    CHECK(plain(p, ids::pan2) == 50);
    CHECK(right.getValue() == 25);
}

TEST_CASE("Editor routing: reopening a project and host automation only update the display")
{
    juce::MemoryBlock state;
    {
        DoubleGeneratorProcessor p;
        hostSet(p, ids::dual, 1);
        hostSet(p, ids::panLink, 1);
        hostSet(p, ids::pan1, -73);
        hostSet(p, ids::pan2, 40);
        hostSet(p, ids::dryGain, -22);
        p.getStateInformation(state);
    }
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);
    GestureLog log(p);
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    pumpRoutingMessages(250);
    CHECK(log.count(ids::pan2, "begin") == 0);
    CHECK(plain(p, ids::pan2) == 40);
    auto& right = routingControl<juce::Slider>(editor, ids::pan2);
    CHECK(right.isVisible());
    CHECK(right.getValue() == 73);
    CHECK(routingControl<juce::Slider>(editor, ids::dryGain).getValue() == -22);

    log.clear();
    std::thread automation([&]
    {
        hostSet(p, ids::pan1, -36);
        hostSet(p, ids::pan2, 80);
    });
    automation.join();
    pumpRoutingMessages(20);
    CHECK(right.getValue() == 36);
    CHECK(plain(p, ids::pan2) == 80);
    hostSet(p, ids::panLink, 0);
    CHECK(right.getValue() == 80);
    enterValue(right, "5"); // An uncommitted edit must not become automation when the host hides the field.
    hostSet(p, ids::dual, 0);
    CHECK_FALSE(right.isVisible());
    CHECK(plain(p, ids::pan2) == 80);
    CHECK(log.sequence() == "pan1:value pan2:value panLink:value dual:value");
    log.clear();
    CHECK(editor.createComponentSnapshot(editor.getLocalBounds()).isValid());
    pumpRoutingMessages(250);
    CHECK(log.events.isEmpty());
    CHECK(log.balanced());
}

TEST_CASE("Editor routing: double click resets only the selected slider and its mirrored partner")
{
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);
    GestureLog log(p);
    const auto verify = [&](const char* id, float expected, const char* partner = nullptr, float mirrored = 0.f)
    {
        INFO(id);
        hostSet(p, id, id == ids::dryPan ? 32.f : -14.f);
        if (partner != nullptr)
            hostSet(p, partner, 17.f);
        auto& slider = routingControl<juce::Slider>(editor, id);
        REQUIRE(slider.isVisible());
        log.clear();
        doubleClick(slider);
        CHECK(std::abs(plain(p, id) - expected) < 0.001f);
        if (partner != nullptr)
            CHECK(plain(p, partner) == mirrored);
        CHECK(log.count(id, "value") == 1);
        CHECK(log.events.size() == (partner != nullptr ? 6 : 3));
        CHECK(log.balanced());
    };

    for (const bool dual : { true, false })
    {
        hostSet(p, ids::dual, dual ? 1.f : 0.f);
        hostSet(p, ids::panLink, dual ? 0.f : 1.f);
        verify(ids::dryPan, 0.f);
        verify(ids::pan1, -75.f);
        verify(ids::dryGain, 0.f);
        verify(ids::gain1, -6.0206f);
        if (dual)
        {
            verify(ids::pan2, 75.f);
            verify(ids::gain2, -6.0206f);
            hostSet(p, ids::panLink, 1.f);
            verify(ids::pan1, -75.f, ids::pan2, 75.f);
            verify(ids::pan2, 75.f, ids::pan1, -75.f);
            verify(ids::dryGain, 0.f);
            verify(ids::gain1, -6.0206f);
            verify(ids::gain2, -6.0206f);
        }
        click(routingControl<juce::Button>(editor, "levels.db"));
    }
}

TEST_CASE("Editor routing: readouts accept localized values and unit switching does not write")
{
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);
    editor.setLanguage(Lang::RU);
    auto& dry = routingControl<juce::Slider>(editor, ids::dryGain);
    auto& one = routingControl<juce::Slider>(editor, ids::gain1);
    auto& two = routingControl<juce::Slider>(editor, ids::gain2);
    auto& pan = routingControl<juce::Slider>(editor, ids::pan1);
    typeValue(dry, "50,0");
    CHECK(std::abs(plain(p, ids::dryGain) + 6.0206f) < 0.001f);
    typeValue(one, juce::String::fromUTF8("−3,5 дБ"));
    CHECK(std::abs(plain(p, ids::gain1) + 3.5f) < 0.001f);
    typeValue(two, "150%");
    CHECK(std::abs(plain(p, ids::gain2) - 3.5218f) < 0.001f);
    GestureLog log(p);
    click(routingControl<juce::Button>(editor, "levels.db"));
    CHECK(log.events.isEmpty());
    CHECK(fieldText(one).endsWith(tr(Lang::RU, "unit.dB")));
    typeValue(dry, "0%");
    CHECK(plain(p, ids::dryGain) == -60.f);
    typeValue(one, "-inf");
    CHECK(plain(p, ids::gain1) == -60.f);
    typeValue(two, "200%");
    CHECK(plain(p, ids::gain2) == 6.f);
    typeValue(pan, "I 28");
    CHECK(plain(p, ids::pan1) == -28.f);
    typeValue(pan, "12 D");
    CHECK(plain(p, ids::pan1) == 12.f);
    typeValue(pan, juce::String::fromUTF8("Центр"));
    CHECK(plain(p, ids::pan1) == 0.f);
    typeValue(pan, "12 junk");
    CHECK(plain(p, ids::pan1) == 0.f);
    CHECK(enterValue(pan, "75").keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    pumpRoutingMessages(20);
    CHECK(plain(p, ids::pan1) == 0.f);
    auto& output = editor.knobSlider(ids::outputGain);
    typeValue(output, juce::String::fromUTF8("−2,5 dB"));
    CHECK(std::abs(plain(p, ids::outputGain) + 2.5f) < 0.001f);
    typeValue(output, "-3abc");
    CHECK(std::abs(plain(p, ids::outputGain) + 2.5f) < 0.001f);

    // JUCE hit-tests the native peer before opening the readout.
    {
        const ScopedDesktopEditor desktop(editor);
        auto& field = clickReadout(two);
        CHECK(field.getHighlightedRegion().getLength() == field.getText().length());
        REQUIRE(field.hasKeyboardFocus(false));
        field.setText("25%", false);
        field.giveAwayKeyboardFocus();
        CHECK(waitForRoutingCondition([&] { return std::abs(plain(p, ids::gain2) + 12.0412f) < 0.001f; }));
    }
    auto& mute = routingControl<juce::Button>(editor, ids::mute2);
    log.clear();
    click(mute);
    CHECK(plain(p, ids::mute2) == 1.f);
    CHECK(log.sequence() == "mute2:begin mute2:value mute2:end");
    CHECK(log.balanced());
}

TEST_CASE("Editor routing: the level detent is in mouse pixels and leaves exact entries alone")
{
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);
    GestureLog log(p);
    for (const auto* unit : { "levels.percent", "levels.db" })
    {
        click(routingControl<juce::Button>(editor, unit));
        for (const auto* id : { ids::dryGain, ids::gain1, ids::gain2 })
        {
            CAPTURE(unit, id);
            auto& slider = routingControl<juce::Slider>(editor, id);
            const auto unity = slider.getPositionOfValue(0.f);
            for (const auto direction : { -1.f, 1.f })
            {
                hostSet(p, id, -12.f);
                log.clear();
                dragSliderPixels(slider, slider.getPositionOfValue(-12.f), unity + direction * 3.5f);
                CHECK(plain(p, id) == 0.f);
                CHECK(log.count(id, "begin") == 1);
                CHECK(log.count(id, "end") == 1);
                CHECK(log.balanced());
                dragSliderPixels(slider, unity, unity + direction * 5.f);
                CHECK(plain(p, id) * direction > 0.f);
            }
            typeValue(slider, "-0.05 dB");
            CHECK(std::abs(plain(p, id) + 0.05f) < 1e-5f);
            hostSet(p, id, 0.05f);
            CHECK(std::abs(slider.getValue() - 0.05) < 1e-5);
        }
    }
}

TEST_CASE("Editor routing: Solo is accessible, independent of Mute, and activates legacy Tracks")
{
    DoubleGeneratorProcessor p;
    const auto legacy = juce::XmlDocument::parse("<PARAMETERS><PARAM id=\"dual\" value=\"1\"/></PARAMETERS>");
    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary(*legacy, state);
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(p.usesLegacyRouting());
    DoubleGeneratorEditor editor(p);
    GestureLog log(p);
    auto& solo = routingControl<juce::Button>(editor, "solo2");
    auto& mute = routingControl<juce::Button>(editor, ids::mute2);
    auto& dryLevel = routingControl<juce::Slider>(editor, ids::dryGain);
    for (const auto lang : kLangs)
    {
        editor.setLanguage(lang);
        CHECK(solo.getTitle() == tr(lang, "tracks.solo") + ": " + tr(lang, "tracks.two"));
        CHECK(solo.getTooltip() == tr(lang, "help.tracks.solo"));
    }
    CHECK(editor.getWidth() == 1000);
    CHECK(editor.getHeight() == 686);
    CHECK(solo.getButtonText() == "S");

    click(solo);
    CHECK_FALSE(p.usesLegacyRouting());
    CHECK(solo.getToggleState());
    CHECK_FALSE(mute.getToggleState());
    CHECK(log.sequence() == "solo2:begin solo2:value solo2:end");
    CHECK(log.balanced());
    CHECK(dryLevel.findColour(juce::Slider::trackColourId).getFloatAlpha() < 0.5f);
    CHECK_FALSE(routingControl<juce::Button>(editor, ids::muteDry).getToggleState());
    click(mute);
    CHECK(solo.getToggleState());
    CHECK(mute.getToggleState());

    hostSet(p, ids::dual, 0.f);
    CHECK_FALSE(solo.isVisible());
    CHECK(dryLevel.findColour(juce::Slider::trackColourId).getFloatAlpha() == 1.f);
    CHECK(plain(p, "solo2") == 1.f);
    hostSet(p, ids::dual, 1.f);
    CHECK(solo.isVisible());
    CHECK(solo.getToggleState());
}

TEST_CASE("Editor pitch: display is passive and a numeric edit enables legacy Tracks")
{
    DoubleGeneratorProcessor p;
    const auto legacy = juce::XmlDocument::parse("<PARAMETERS/>");
    juce::MemoryBlock state;
    juce::AudioProcessor::copyXmlToBinary(*legacy, state);
    p.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
    REQUIRE(p.usesLegacyRouting());

    GestureLog log(p);
    DoubleGeneratorEditor editor(p);
    editor.setLanguage(Lang::RU);
    auto& coarse = routingControl<juce::Slider>(editor, "dryPitch");
    auto& fine = routingControl<juce::Slider>(editor, "dryFine");
    auto& original = routingControl<juce::Label>(editor, "originalPitchStatus");
    CHECK(log.events.isEmpty());
    CHECK(original.getText() == juce::String::fromUTF8("Без эффектов"));
    CHECK(enterValue(coarse, "+12").keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)));
    pumpRoutingMessages(20);
    CHECK(log.events.isEmpty());
    CHECK(p.usesLegacyRouting());

    typeValue(coarse, "+1,2");
    CHECK_FALSE(p.usesLegacyRouting());
    CHECK(plain(p, "dryPitch") == 1.f);
    CHECK(fieldText(coarse) == "+1");
    CHECK(original.getText() == juce::String::fromUTF8("Сдвиг высоты"));
    CHECK(log.count("dryPitch", "begin") == 1);
    CHECK(log.count("dryPitch", "end") == 1);
    CHECK(log.balanced());

    typeValue(fine, juce::String::fromUTF8("−100,0"));
    CHECK(plain(p, "dryFine") == -100.f);
    CHECK(fieldText(fine) == juce::String::fromUTF8("−100"));
    CHECK(original.getText() == juce::String::fromUTF8("Без эффектов"));
    log.clear();
    editor.setLanguage(Lang::EN);
    CHECK(original.getText() == tr(Lang::EN, "tracks.clean"));
    CHECK(log.events.isEmpty());
}

TEST_CASE("Editor pitch: reset and numeric edits stay independent of pan mirror and Single visibility")
{
    DoubleGeneratorProcessor p;
    hostSet(p, ids::panLink, 1.f);
    DoubleGeneratorEditor editor(p);
    GestureLog log(p);
    for (const auto* id : { "dryPitch", "dryFine", "pitch1", "fine1", "pitch2", "fine2" })
        REQUIRE(p.apvts.getParameter(id) != nullptr);

    hostSet(p, "pitch1", 3.f);
    hostSet(p, "fine1", -15.f);
    hostSet(p, "pitch2", 7.f);
    hostSet(p, "fine2", 20.f);
    log.clear();
    auto& first = routingControl<juce::Slider>(editor, "pitch1");
    auto& firstFine = routingControl<juce::Slider>(editor, "fine1");
    auto& second = routingControl<juce::Slider>(editor, "pitch2");
    auto& secondFine = routingControl<juce::Slider>(editor, "fine2");
    CHECK(first.isVisible());
    CHECK(second.isVisible());
    CHECK(secondFine.isVisible());
    doubleClick(first);
    CHECK(plain(p, "pitch1") == 0.f);
    CHECK(plain(p, "fine1") == -15.f);
    CHECK(plain(p, "pitch2") == 7.f);
    CHECK(log.sequence() == "pitch1:begin pitch1:value pitch1:end");

    log.clear();
    typeValue(secondFine, "+50");
    CHECK(plain(p, "fine2") == 50.f);
    CHECK(plain(p, "fine1") == -15.f);
    CHECK(log.sequence() == "fine2:begin fine2:value fine2:end");
    CHECK(log.balanced());

    enterValue(second, "+9");
    hostSet(p, ids::dual, 0.f);
    CHECK(first.isVisible());
    CHECK(firstFine.isVisible());
    CHECK_FALSE(second.isVisible());
    CHECK_FALSE(secondFine.isVisible());
    CHECK(plain(p, "pitch2") == 7.f);
    hostSet(p, ids::dual, 1.f);
    CHECK(second.isVisible());
    CHECK(secondFine.isVisible());
    CHECK(fieldText(second) == "+7");
    CHECK(fieldText(secondFine) == "+50");
}

TEST_CASE("Editor: switching language relabels editor")
{
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);

    const auto expectLanguage = [&](Lang lang)
    {
        INFO("language " << static_cast<int>(lang));
        CHECK(editor.language() == lang);
        CHECK(editor.languageSelector().getSelectedId() == static_cast<int>(lang) + 1);
        CHECK(routingControl<juce::Label>(editor, "presetLabel").getText() == tr(lang, "preset"));
        CHECK(editor.presetSelector().getNumItems() >= 6);
        CHECK(editor.knobLabel(ids::timing).getText() == tr(lang, "knob.timing"));
        CHECK(editor.knobLabel(ids::minOffset).getText() == tr(lang, "knob.minOffset"));
        CHECK(editor.knobSlider(ids::pitchVar).getTooltip() == tr(lang, "help.pitchVar"));
        CHECK(editor.knobSlider(ids::pitchVar).getTextValueSuffix() == " " + tr(lang, "unit.cents"));
        const char* groupKeys[] = { "group.generation", "group.slicing", "group.variation", "group.output" };
        for (int i = 0; i < 4; ++i)
            CHECK(editor.groupFrame(i).getText() == tr(lang, groupKeys[i]));
        CHECK(editor.seedLabel().getText() == tr(lang, "seed"));
        CHECK(editor.randomButton().getButtonText() == tr(lang, "random"));
        CHECK(editor.randomButton().getTooltip() == tr(lang, "help.random"));
        CHECK(editor.helpBar().getText() == defaultHelp(lang));
    };

    editor.setLanguage(Lang::RU);
    expectLanguage(Lang::RU);
    CHECK(editor.knobLabel(ids::pitchVar).getText() == juce::String::fromUTF8("Разброс тона"));
    const juce::Label* presetText = nullptr;
    for (const auto* child : editor.presetSelector().getChildren())
        if ((presetText = dynamic_cast<const juce::Label*>(child)) != nullptr)
            break;
    REQUIRE(presetText != nullptr);
    CHECK(juce::GlyphArrangement::getStringWidth(presetText->getFont(),
          juce::String::fromUTF8("Воздушный бэк-вокал *")) < presetText->getWidth() - 10.f);
    editor.setLanguage(Lang::ES);
    expectLanguage(Lang::ES);
    CHECK(editor.knobLabel(ids::pitchVar).getText() == "Var. tono");
    editor.setLanguage(Lang::EN);
    expectLanguage(Lang::EN);
    CHECK(editor.knobLabel(ids::pitchVar).getText() == "Pitch spread");

    // the help bar follows the hovered control, also across a language switch
    editor.showHelpFor(&editor.knobSlider(ids::minOffset));
    CHECK(editor.helpBar().getText() == tr(Lang::EN, "help.minOffset"));
    editor.setLanguage(Lang::RU);
    CHECK(editor.helpBar().getText() == tr(Lang::RU, "help.minOffset"));
    editor.showHelpFor(&editor.languageSelector());
    CHECK(editor.helpBar().getText() == tr(Lang::RU, "help.language"));
    editor.showHelpFor(nullptr);
    CHECK(editor.helpBar().getText() == defaultHelp(Lang::RU));
}

TEST_CASE("Editor: language combo switches and stores the language")
{
    const TemporarySettings settings;

    SECTION("fresh settings")
        REQUIRE_FALSE(settings.file.existsAsFile());

    SECTION("malformed settings")
    {
        REQUIRE(settings.file.getParentDirectory().createDirectory().wasOk());
        REQUIRE(settings.file.replaceWithText("<PROPERTIES><VALUE name=\"language\" val=\"es\""));
    }

    {
        DoubleGeneratorProcessor p;
        DoubleGeneratorEditor editor(p);
        REQUIRE(editor.language() == Lang::EN);
        CHECK(editor.languageSelector().getSelectedId() == 1);
        CHECK(editor.knobLabel(ids::pitchVar).getText() == "Pitch spread");

        for (const Lang lang : { Lang::RU, Lang::ES, Lang::EN, Lang::RU })
        {
            INFO("language " << static_cast<int>(lang));
            editor.languageSelector().setSelectedId(static_cast<int>(lang) + 1, juce::sendNotificationSync);
            CHECK(editor.language() == lang);
            CHECK(Settings::language() == lang);
            CHECK(editor.knobLabel(ids::timing).getText() == tr(lang, "knob.timing"));
            CHECK(editor.helpBar().getText() == defaultHelp(lang));
        }
    }

    // a new editor starts in the stored language
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);
    CHECK(editor.language() == Lang::RU);
    CHECK(editor.groupFrame(0).getText() == tr(Lang::RU, "group.generation"));
}
