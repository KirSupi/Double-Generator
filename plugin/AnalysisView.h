#pragma once

#include "AnalysisHistory.h"
#include "TracksControls.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

class DoubleGeneratorProcessor;

// The delayed original and raw doubles on one output time axis.
class AnalysisView : public juce::Component, private juce::Timer
{
public:
    static constexpr int kTimerHz = 30;

    explicit AnalysisView(DoubleGeneratorProcessor&);
    ~AnalysisView() override;

    void setLanguage(dbl::plugin::Lang);
    void setDualMode(bool);

    void setWindowSeconds(int seconds); // 2, 4 or 8
    int windowSeconds() const noexcept { return windowSeconds_; }
    juce::ComboBox& windowSelector() noexcept { return windowBox; }

    void pullRecords(); // drains the last played records, including any still queued at transport stop
    const AnalysisHistory& history() const noexcept { return history_; }

    void paint(juce::Graphics&) override;
    void resized() override;
    void mouseEnter(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;

private:
    struct Peak
    {
        float min, max;
    };
    struct Boundary
    {
        dbl::EventType type;
        std::array<std::optional<float>, 3> x;
        std::array<std::optional<double>, 2> shiftMs;
    };

    void timerCallback() override;
    void rebuild();
    void refreshText();
    void updateHover();
    float rowEnd(size_t boundary, size_t row) const;
    int rowCount() const noexcept { return dualMode ? 3 : 2; }
    int rowTop(int row) const noexcept;
    juce::String translate(const char* key) const;
    void paintRuler(juce::Graphics&, int width) const;
    void paintBoundaries(juce::Graphics&, int row, int top, int bottom, int width) const;

    DoubleGeneratorProcessor& processor;
    AnalysisHistory history_;
    dbl::plugin::Lang language = dbl::plugin::Lang::EN;
    int windowSeconds_ = 4;
    bool dualMode = true;
    dbl::plugin::tracks::Mixer mixer{};

    juce::ComboBox windowBox;
    std::vector<std::array<Peak, 3>> peaks; // min/max per pixel, at the same output position for all three sources
    std::vector<Boundary> boundaries;
    float maxShiftPixels = 0.f;
    juce::Point<int> mouse{ -1, -1 };
    std::optional<size_t> hovered;
};
