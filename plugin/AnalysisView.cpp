#include "AnalysisView.h"

#include "PluginProcessor.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace
{
namespace ui = dbl::plugin::tracks;

constexpr int64_t kCol = dbl::DoubleEngine::kTelemetryColumn;
constexpr int kConnectorHeight = 8;
const juce::Colour kScope{ 0xff142635 }, kEdge{ 0xff263b49 }, kGrid{ 0xffa0b8bf }, kText{ 0xffbac8cc };
const std::array<juce::Colour, 3> kWave{ juce::Colour(0xff63d9c5), juce::Colour(0xffff957c), juce::Colour(0xffaaa4ff) };

const char* boundaryLabel(dbl::EventType type)
{
    switch (type)
    {
        case dbl::EventType::Onset: return "legend.syllable";
        case dbl::EventType::SilenceStart: return "legend.silenceStart";
        case dbl::EventType::SilenceEnd: return "legend.phrase";
    }
    return "legend.syllable";
}

int64_t columnAt(double t)
{
    return static_cast<int64_t>(std::floor(t / static_cast<double>(kCol)));
}
} // namespace

juce::String AnalysisView::translate(const char* key) const
{
    return dbl::plugin::tr(language, key);
}

AnalysisView::AnalysisView(DoubleGeneratorProcessor& p) : processor(p), mixer(ui::readMixer(p))
{
    history_.setFormat(processor.uiSampleRate(), processor.uiLatency());
    processor.clearUiRecords(); // Discard whatever piled up while the editor was closed.

    windowBox.onChange = [this] { setWindowSeconds(windowBox.getSelectedId()); };
    windowBox.setComponentID("viewWindow");
    windowBox.setColour(juce::ComboBox::backgroundColourId, kScope);
    windowBox.setColour(juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    windowBox.setColour(juce::ComboBox::textColourId, kText);
    windowBox.setColour(juce::ComboBox::arrowColourId, kText);
    addAndMakeVisible(windowBox);
    refreshText();
    startTimerHz(kTimerHz);
}

AnalysisView::~AnalysisView()
{
    stopTimer();
}

void AnalysisView::setLanguage(dbl::plugin::Lang lang)
{
    language = lang;
    refreshText();
    repaint();
}

void AnalysisView::setDualMode(bool dual)
{
    if (dualMode == dual)
        return;
    dualMode = dual;
    rebuild();
    repaint();
}

void AnalysisView::refreshText()
{
    windowBox.clear(juce::dontSendNotification);
    windowBox.addItem(translate("view.window2"), 2);
    windowBox.addItem(translate("view.window4"), 4);
    windowBox.addItem(translate("view.window8"), 8);
    windowBox.setTitle(translate("view.window"));
    windowBox.setSelectedId(windowSeconds_, juce::dontSendNotification);
}

void AnalysisView::setWindowSeconds(int seconds)
{
    windowSeconds_ = seconds <= 2 ? 2 : (seconds <= 4 ? 4 : 8);
    windowBox.setSelectedId(windowSeconds_, juce::dontSendNotification);
    rebuild();
    repaint();
}

void AnalysisView::timerCallback()
{
    pullRecords();
}

void AnalysisView::pullRecords()
{
    bool changed = false;
    const double sr = processor.uiSampleRate();
    const int latency = processor.uiLatency();
    if (sr != history_.sampleRate() || latency != history_.latency())
    {
        history_.setFormat(sr, latency);
        changed = true;
    }

    // Records already queued at stop belong to the last played moment.
    UiRecord record;
    while (processor.popUiRecord(record))
    {
        history_.add(record);
        changed = true;
    }
    if (changed)
        rebuild();

    const auto current = ui::readMixer(processor);
    if (changed || current.db != mixer.db || current.silenced != mixer.silenced)
    {
        mixer = current;
        repaint();
    }
}

void AnalysisView::resized()
{
    windowBox.setBounds(getWidth() - 47, 1, 46, ui::rulerHeight - 2);
    rebuild();
}

void AnalysisView::rebuild()
{
    peaks.clear();
    boundaries.clear();
    hovered.reset();

    const int width = getWidth() - 2;
    if (history_.empty() || width <= 0)
        return;

    const double right = static_cast<double>((history_.latestIndex() + 1) * kCol);
    const double span = windowSeconds_ * history_.sampleRate();
    const double left = right - span;
    const double perPixel = span / width;
    const float inf = std::numeric_limits<float>::infinity();
    const std::array<Peak, 3> empty{ Peak{ inf, -inf }, Peak{ inf, -inf }, Peak{ inf, -inf } };
    peaks.assign(static_cast<size_t>(width), empty);
    for (int x = 0; x < width; ++x)
    {
        const double from = left + x * perPixel;
        const double to = std::nextafter(from + perPixel, from);
        auto& pixel = peaks[static_cast<size_t>(x)];
        for (auto c = columnAt(from); c <= columnAt(to); ++c)
            if (const auto* column = history_.column(c))
            {
                const std::array<Peak, 3> sources{ Peak{ column->dryMin, column->dryMax },
                                                  Peak{ column->voice1Min, column->voice1Max },
                                                  Peak{ column->voice2Min, column->voice2Max } };
                for (size_t row = 0; row < sources.size(); ++row)
                {
                    pixel[row].min = std::min(pixel[row].min, sources[row].min);
                    pixel[row].max = std::max(pixel[row].max, sources[row].max);
                }
            }
    }

    const auto xAt = [&](double time) { return 1.f + static_cast<float>((time + history_.latency() - left) / perPixel); };
    const double msPerSample = 1000.0 / history_.sampleRate();
    const double maxShift = dbl::Planner::kMaxTimingMs / msPerSample;
    maxShiftPixels = static_cast<float>(maxShift / perPixel);
    const auto& events = history_.segments();
    const auto first = std::lower_bound(events.begin(), events.end(), left - history_.latency() - maxShift,
                                        [](const auto& event, double time)
                                        { return static_cast<double>(event.pos) < time; });
    const double last = right - history_.latency() + maxShift;
    for (auto it = first == events.begin() ? first : std::prev(first); it != events.end(); ++it)
    {
        const auto& event = *it;
        const auto input = static_cast<double>(event.pos);
        Boundary boundary{ event.type, { xAt(input), {}, {} }, {} };
        for (int row = 1; row < rowCount(); ++row)
        {
            const auto index = static_cast<size_t>(row);
            const auto voice = row == 1 ? AnalysisHistory::Voice::first : AnalysisHistory::Voice::second;
            if (const auto output = history_.outputXForInputPos(event.pos, voice))
            {
                boundary.x[index] = xAt(*output);
                boundary.shiftMs[index - 1] = (*output - input) * msPerSample;
            }
        }
        // Keep one boundary beyond either edge to resolve segments that straddle the window.
        boundaries.push_back(boundary);
        if (input > last)
            break;
    }
    updateHover();
}

int AnalysisView::rowTop(int row) const noexcept
{
    return ui::rulerHeight + row * (getHeight() - ui::rulerHeight) / rowCount();
}

float AnalysisView::rowEnd(size_t boundary, size_t row) const
{
    if (boundary + 1 == boundaries.size())
        return static_cast<float>(getWidth() - 1);
    const auto& next = boundaries[boundary + 1].x;
    // An unmapped next cut cannot be earlier than this. Hover only in the known part of the segment.
    return next[row].value_or(*next[0] - maxShiftPixels);
}

void AnalysisView::mouseEnter(const juce::MouseEvent& event)
{
    mouseMove(event);
}

void AnalysisView::mouseMove(const juce::MouseEvent& event)
{
    mouse = event.getPosition();
    updateHover();
}

void AnalysisView::mouseExit(const juce::MouseEvent&)
{
    mouse = { -1, -1 };
    updateHover();
}

void AnalysisView::updateHover()
{
    std::optional<size_t> hit;
    const auto pixel = static_cast<size_t>(mouse.x - 1);
    if (pixel < peaks.size() && mouse.y >= rowTop(0) && mouse.y < getHeight())
    {
        size_t row = 0;
        while (mouse.y >= rowTop(static_cast<int>(row) + 1))
            ++row;
        const auto [lo, hi] = peaks[pixel][row];
        if (lo <= hi)
        {
            const auto x = static_cast<float>(mouse.x);
            for (size_t i = boundaries.size(); i-- > 0;)
                if (const auto start = boundaries[i].x[row]; start && x >= *start && x < rowEnd(i, row))
                {
                    hit = i;
                    break;
                }
            // A known cut is still inspectable if the next boundary couldn't be mapped.
            if (!hit)
                for (size_t i = 0; i < boundaries.size(); ++i)
                    if (const auto cut = boundaries[i].x[row]; cut && std::abs(x - *cut) <= 1.f)
                    {
                        hit = i;
                        break;
                    }
        }
    }
    if (hovered != hit)
    {
        hovered = hit;
        repaint();
    }
}

void AnalysisView::paintRuler(juce::Graphics& g, int width) const
{
    g.setFont(juce::FontOptions(11.f));
    g.setColour(kText);
    if (hovered)
    {
        const auto& boundary = boundaries[*hovered];
        const int slot = std::max(0, windowBox.getX() - 8) / rowCount();
        if (slot <= 4)
            return;
        g.drawFittedText(translate(boundaryLabel(boundary.type)), { 5, 0, slot - 4, ui::rulerHeight },
                         juce::Justification::centredLeft, 1);
        for (int row = 1; row < rowCount(); ++row)
        {
            const auto shift = boundary.shiftMs[static_cast<size_t>(row - 1)];
            auto value = juce::String::fromUTF8("—");
            if (shift)
            {
                const auto signedValue = std::round(*shift * 10.0) / 10.0;
                value = (signedValue >= 0.0 ? "+" : "") + ui::number(signedValue, 1, language)
                        + " " + translate("unit.ms");
            }
            g.setColour(kWave[static_cast<size_t>(row)]);
            g.drawFittedText(translate(row == 1 ? "tracks.one" : "tracks.two") + ": " + value,
                             { 5 + row * slot, 0, slot - 4, ui::rulerHeight }, juce::Justification::centredLeft, 1);
        }
        return;
    }
    g.drawText("0", 8, 0, 23, ui::rulerHeight, juce::Justification::centredLeft);
    for (int i = 1; i < 4; ++i)
        g.drawText(juce::String(static_cast<double>(i * windowSeconds_) / 4.0).trimCharactersAtEnd("0")
                       .trimCharactersAtEnd("."),
                   1 + i * width / 4 - 14, 0, 28, ui::rulerHeight, juce::Justification::centred);
}

void AnalysisView::paintBoundaries(juce::Graphics& g, int row, int top, int bottom, int width) const
{
    const juce::Graphics::ScopedSaveState saved(g);
    const int bandTop = rowTop(row);
    g.reduceClipRegion(1, bandTop, width, bottom - bandTop);
    const auto index = static_cast<size_t>(row);
    const auto colour = kWave[index];
    const float dim = mixer.silenced[index] ? 0.35f : 1.f;
    if (row != 0)
    {
        g.setColour(kEdge.withAlpha(0.52f));
        g.fillRect(1, bandTop, width, top - bandTop);
    }

    if (hovered)
        if (const auto start = boundaries[*hovered].x[index])
        {
            g.setColour(colour.withAlpha(0.12f * dim));
            const float right = static_cast<float>(width + 1);
            const int first = juce::roundToInt(juce::jlimit(1.f, right, *start));
            const int end = juce::roundToInt(juce::jlimit(1.f, right, rowEnd(*hovered, index)));
            for (int x = first; x < end; ++x)
            {
                const auto [lo, hi] = peaks[static_cast<size_t>(x - 1)][index];
                if (lo <= hi)
                    g.fillRect(x, top, 1, bottom - top);
            }
        }

    for (size_t i = 0; i < boundaries.size(); ++i)
    {
        const auto& boundary = boundaries[i];
        const auto x = boundary.x[index];
        if (!x)
            continue;
        const auto selected = hovered == i;
        const auto phrase = boundary.type == dbl::EventType::SilenceEnd;
        const auto silence = boundary.type == dbl::EventType::SilenceStart;
        const float source = *boundary.x[0];
        if (row != 0 && std::max(source, *x) >= 1.f && std::min(source, *x) <= static_cast<float>(width + 1))
        {
            const float originY = static_cast<float>(bandTop + 1);
            g.setColour(colour.withAlpha((selected ? 1.f : phrase ? 0.82f : 0.66f) * dim));
            g.drawLine(source, originY, *x, static_cast<float>(top), selected ? 2.f : 1.3f);
        }
        if (*x < 1.f || *x > static_cast<float>(width + 1))
            continue;
        if (silence)
        {
            g.setColour((selected ? colour : kText).withAlpha((selected ? 0.95f : 0.55f) * dim));
            for (int y = top; y < bottom; y += 7)
                g.drawLine(*x, static_cast<float>(y), *x, static_cast<float>(std::min(y + 4, bottom)));
        }
        else
        {
            g.setColour((phrase ? colour.interpolatedWith(juce::Colours::white, 0.45f) : colour)
                            .withAlpha((selected ? 0.95f : phrase ? 0.83f : 0.43f) * dim));
            g.drawLine(*x, static_cast<float>(top), *x, static_cast<float>(bottom), phrase || selected ? 1.5f : 1.f);
        }
    }
}

void AnalysisView::paint(juce::Graphics& g)
{
    const int width = getWidth() - 2;
    const int height = getHeight() - ui::rulerHeight;
    if (width <= 0 || height <= 0)
        return;

    g.setColour(kScope);
    g.fillRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 5.f);
    g.setColour(kEdge);
    g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.5f), 5.f, 1.f);

    paintRuler(g, width);

    const auto ruleAt = [&](int y, float alpha)
    {
        g.setColour(kGrid.withAlpha(alpha));
        g.drawHorizontalLine(y, 1.f, static_cast<float>(width + 1));
    };
    ruleAt(ui::rulerHeight - 1, 0.22f);
    for (int i = 1; i < 16; ++i)
    {
        g.setColour(kGrid.withAlpha(i % 4 == 0 ? 0.21f : 0.105f));
        g.drawVerticalLine(1 + i * width / 16, static_cast<float>(ui::rulerHeight),
                           static_cast<float>(getHeight() - 1));
    }

    for (int row = 0; row < rowCount(); ++row)
    {
        const auto index = static_cast<size_t>(row);
        const int top = rowTop(row) + (row == 0 ? 0 : kConnectorHeight);
        const int bottom = rowTop(row + 1);
        const int mid = (top + bottom) / 2;
        const float half = static_cast<float>(bottom - top) * 0.5f - 2.f;
        paintBoundaries(g, row, top, bottom, width);
        if (row != 0)
            ruleAt(rowTop(row), 0.25f);
        ruleAt((top + mid) / 2, 0.105f);
        ruleAt(mid, 0.36f);
        ruleAt((mid + bottom) / 2, 0.105f);

        const auto gain = static_cast<float>(ui::amplitude(mixer.db[index]));
        g.setColour(kWave[index].withAlpha(mixer.silenced[index] ? 0.2f : 1.f));
        for (size_t x = 0; x < peaks.size(); ++x)
        {
            const auto [lo, hi] = peaks[x][index];
            if (gain <= 0.f || !(lo < hi))
                continue;
            const auto y = [&](float value)
            {
                return mid - juce::roundToInt(juce::jlimit(-1.f, 1.f, value * gain) * half);
            };
            const int yTop = y(hi);
            g.fillRect(1 + static_cast<int>(x), yTop, 1, std::max(1, y(lo) - yTop));
        }
    }
    if (history_.empty())
    {
        g.setColour(kText);
        g.setFont(juce::FontOptions(13.f));
        g.drawText(translate("view.waiting"), getLocalBounds().withTrimmedTop(ui::rulerHeight),
                   juce::Justification::centred);
    }
    else
    {
        // The window is anchored to the most recent received output column.
        const float x = static_cast<float>(width - 1);
        g.setColour(juce::Colour(0xffe4ded0).withAlpha(0.6f));
        g.drawLine(x, static_cast<float>(ui::rulerHeight), x, static_cast<float>(getHeight() - 3));
        juce::Path tip;
        tip.addTriangle(x - 6.f, static_cast<float>(ui::rulerHeight), x, static_cast<float>(ui::rulerHeight),
                        x, static_cast<float>(ui::rulerHeight + 6));
        g.fillPath(tip);
    }
}
