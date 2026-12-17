#include "AnalysisHistory.h"
#include "AnalysisView.h"
#include "Parameters.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"

#include "double/dev/TestSignals.h"

#include <catch2/catch_test_macros.hpp>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace
{
constexpr double kSr = 48000.0;
constexpr int kLatency = 19200;
constexpr int kCol = dbl::DoubleEngine::kTelemetryColumn;

struct PlayHead : juce::AudioPlayHead
{
    int64_t time = 0;
    bool playing = true;

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setIsPlaying(playing);
        info.setTimeInSamples(time);
        return info;
    }
};

UiRecord columnRecord(int64_t index, float shiftMs = 0.0f)
{
    UiRecord r;
    r.kind = UiRecord::Column;
    r.column.index = index;
    r.column.inMin = -0.5f;
    r.column.inMax = 0.5f;
    r.column.outMin = -0.4f;
    r.column.outMax = 0.4f;
    r.column.shiftMs = shiftMs;
    r.column.rate = 1.0f;
    return r;
}

std::vector<float> syllables(int64_t length)
{
    std::vector<double> onsets;
    for (double t = 0.05; t < 5.0; t += 0.23)
        onsets.push_back(t);
    std::vector<float> signal = dbl::dev::syllables(kSr, onsets, 0.17, 220.f, 0.5f, 7);
    signal.resize(static_cast<size_t>(length), 0.0f);
    return signal;
}

// Feeds input positions [start, end) of `signal` through `p` with the host transport at those positions.
// With `out`, the output is appended as interleaved stereo samples (independent of the block size).
void run(DoubleGeneratorProcessor& p, PlayHead& head, const std::vector<float>& signal, int64_t start, int64_t end,
         int block = 512, std::vector<float>* out = nullptr)
{
    juce::AudioBuffer<float> buffer(2, block);
    juce::MidiBuffer midi;
    p.setPlayHead(&head);
    for (int64_t pos = start; pos < end; pos += block)
    {
        const int n = static_cast<int>(std::min<int64_t>(block, end - pos));
        buffer.setSize(2, n, false, false, true);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < n; ++i)
                buffer.setSample(ch, i, signal[static_cast<size_t>(pos + i)]);
        head.time = pos;
        p.processBlock(buffer, midi);
        if (out != nullptr)
            for (int i = 0; i < n; ++i)
                for (int ch = 0; ch < 2; ++ch)
                    out->push_back(buffer.getSample(ch, i));
    }
}

std::vector<int64_t> poppedColumns(DoubleGeneratorProcessor& p)
{
    std::vector<int64_t> columns;
    UiRecord r;
    while (p.popUiRecord(r))
        if (r.kind == UiRecord::Column)
            columns.push_back(r.column.index);
    return columns;
}

void moveOver(AnalysisView& view, juce::Point<float> point)
{
    const auto now = juce::Time::getCurrentTime();
    view.mouseMove(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), point, {}, 0.f, 0.f,
                                   0.f, 0.f, 0.f, &view, &view, now, point, now, 0, false));
}

// Find an on-screen syllable whose two boundaries move clearly in opposite directions.
std::array<float, 3> shiftedBoundary(const AnalysisView& view)
{
    const auto& history = view.history();
    const auto right = static_cast<double>((history.latestIndex() + 1) * kCol);
    const double span = view.windowSeconds() * history.sampleRate();
    const auto x = [&](double pos)
    {
        return 1.f + static_cast<float>((pos + history.latency() - right + span) * (view.getWidth() - 2) / span);
    };
    float best = 0.f;
    std::array<float, 3> positions{};
    for (const auto& event : history.segments())
    {
        const auto dry = x(static_cast<double>(event.pos));
        if (event.type != dbl::EventType::Onset || dry < 30.f || dry > view.getWidth() - 30.f)
            continue;
        const auto first = history.outputXForInputPos(event.pos);
        const auto second = history.outputXForInputPos(event.pos, AnalysisHistory::Voice::second);
        if (first && second)
        {
            const auto wet1 = x(*first);
            const auto wet2 = x(*second);
            const float separation = std::min(std::abs(wet1 - dry), std::abs(wet2 - dry));
            if ((wet1 - dry) * (wet2 - dry) < 0.f && separation > best)
            {
                best = separation;
                positions = { dry, wet1, wet2 };
            }
        }
    }
    return positions;
}
} // namespace

TEST_CASE("AnalysisHistory: keeps last 8 seconds")
{
    AnalysisHistory h;
    h.setFormat(kSr, kLatency);
    const auto count = static_cast<int64_t>(10.0 * kSr / kCol);
    for (int64_t c = 0; c < count; ++c)
        h.add(columnRecord(c));

    const int64_t latest = h.latestIndex();
    // 8 s plus the latency, so the input lane of an 8 s view is filled too
    const auto held = static_cast<int64_t>(std::ceil((8.0 * kSr + kLatency) / kCol));
    REQUIRE(held == 1575);
    CHECK(h.capacity() == held);
    REQUIRE(latest == count - 1);
    CHECK(h.column(latest) != nullptr);
    CHECK(h.column(latest)->index == latest);
    REQUIRE(h.column(latest - held + 1) != nullptr);
    CHECK(h.column(latest - held + 1)->index == latest - held + 1);
    CHECK(h.column(latest - held) == nullptr);
    CHECK(h.column(0) == nullptr);
    CHECK(h.column(latest + 1) == nullptr);
}

TEST_CASE("AnalysisHistory: history clears on reset marker")
{
    AnalysisHistory h;
    h.setFormat(kSr, kLatency);
    for (int64_t c = 0; c < 100; ++c)
        h.add(columnRecord(c));
    UiRecord seg;
    seg.kind = UiRecord::Segment;
    seg.segment = { 5000, dbl::EventType::Onset };
    h.add(seg);
    REQUIRE(h.column(50) != nullptr);
    REQUIRE(h.segmentsBetween(0, 100 * kCol).size() == 1);

    UiRecord reset;
    reset.kind = UiRecord::Reset;
    h.add(reset);
    CHECK(h.column(50) == nullptr);
    CHECK(h.column(99) == nullptr);
    CHECK(h.segmentsBetween(0, 100 * kCol).empty());

    h.add(columnRecord(400));
    CHECK(h.latestIndex() == 400);
    CHECK(h.column(400) != nullptr);
    CHECK(h.column(99) == nullptr);
}

TEST_CASE("AnalysisHistory: output x for input pos uses column shift")
{
    AnalysisHistory h;
    h.setFormat(kSr, kLatency);
    for (int64_t c = 0; c < 1000; ++c)
        h.add(columnRecord(c, 20.0f));

    for (int64_t p : { int64_t{ 10000 }, int64_t{ 50000 }, int64_t{ 123457 } })
    {
        INFO("pos " << p);
        const auto x = h.outputXForInputPos(p);
        REQUIRE(x.has_value());
        CHECK(std::abs(*x - (static_cast<double>(p) + 0.02 * kSr)) <= 256.0);
    }
    // beyond what the double has played so far
    CHECK(! h.outputXForInputPos(1000 * kCol).has_value());
}

TEST_CASE("AnalysisHistory: isolated columns locate an exact boundary without bridging dropped data")
{
    AnalysisHistory history;
    history.setFormat(kSr, kLatency);
    history.add(columnRecord(100));
    history.add(columnRecord(103));
    const int64_t centre = 100 * kCol + kCol / 2 - kLatency;
    CHECK(history.outputXForInputPos(centre) == static_cast<double>(centre));
    CHECK_FALSE(history.outputXForInputPos(centre + kCol).has_value());
}

TEST_CASE("AnalysisHistory: second double resolves its own opposite shift without crossing missing data")
{
    AnalysisHistory history;
    // At 48 kHz, +20 ms is +960 samples and -7 ms is -336 samples.
    for (int64_t c = 100; c <= 110; ++c)
    {
        auto record = columnRecord(c, 20.f);
        if (c != 104) // Unknown second-voice metadata at this column.
            record.column.shift2Ms = -7.f;
        if (c != 103) // Dropped column.
            history.add(record);
    }
    using Voice = AnalysisHistory::Voice;
    CHECK(history.outputXForInputPos(7250) == 8210.0);
    CHECK(history.outputXForInputPos(7250, Voice::second) == 6914.0);
    CHECK(history.outputXForInputPos(7376, Voice::second) == 7040.0);
    CHECK_FALSE(history.outputXForInputPos(7730, Voice::second).has_value());
    CHECK_FALSE(history.outputXForInputPos(7900, Voice::second).has_value());
}

TEST_CASE("Processor: ui records flow while playing")
{
    auto p = std::make_unique<DoubleGeneratorProcessor>();
    p->prepareToPlay(kSr, 512);
    CHECK(p->uiSampleRate() == kSr);
    CHECK(p->uiLatency() == kLatency);

    const auto signal = syllables(static_cast<int64_t>(5.0 * kSr));
    PlayHead head;
    run(*p, head, signal, 0, static_cast<int64_t>(2.0 * kSr));
    CHECK(p->transportPlaying.load());

    std::vector<int64_t> columns;
    int segments = 0, resets = 0; // resets once data flows (prepareToPlay pushes one before)
    UiRecord r;
    while (p->popUiRecord(r))
    {
        if (r.kind == UiRecord::Column)
            columns.push_back(r.column.index);
        else if (r.kind == UiRecord::Segment)
            ++segments;
        else if (! columns.empty())
            ++resets;
    }
    REQUIRE(columns.size() == static_cast<size_t>(2.0 * kSr / kCol));
    bool consecutive = true;
    for (size_t i = 0; i < columns.size(); ++i)
        consecutive = consecutive && columns[i] == static_cast<int64_t>(i);
    CHECK(consecutive);
    CHECK(segments > 3);
    CHECK(resets == 0);

    // transport jump: a Reset, then columns from the new position
    const auto jump = static_cast<int64_t>(3.0 * kSr);
    run(*p, head, signal, jump, jump + 10 * 512);
    REQUIRE(p->popUiRecord(r));
    CHECK(r.kind == UiRecord::Reset);
    bool sawColumn = false;
    while (p->popUiRecord(r))
        if (r.kind == UiRecord::Column && ! sawColumn)
        {
            sawColumn = true;
            CHECK(r.column.index == jump / kCol);
        }
    CHECK(sawColumn);

    // transport stopped
    head.playing = false;
    run(*p, head, signal, jump + 10 * 512, jump + 11 * 512);
    CHECK(! p->transportPlaying.load());
}

TEST_CASE("Processor: long blocks keep output and telemetry")
{
    constexpr int bigBlock = 20000; // more columns than the engine holds between drains
    constexpr int64_t end = 3 * bigBlock;
    const auto signal = syllables(end);

    auto big = std::make_unique<DoubleGeneratorProcessor>();
    auto small = std::make_unique<DoubleGeneratorProcessor>();
    big->prepareToPlay(kSr, bigBlock);
    small->prepareToPlay(kSr, 512);
    PlayHead headBig, headSmall;
    std::vector<float> outBig, outSmall;
    run(*big, headBig, signal, 0, end, bigBlock, &outBig);
    run(*small, headSmall, signal, 0, end, 512, &outSmall);

    REQUIRE(outBig.size() == outSmall.size());
    bool equal = true;
    double energy = 0.0;
    for (size_t i = 0; i < outBig.size(); ++i)
    {
        equal = equal && outBig[i] == outSmall[i];
        energy += static_cast<double>(outBig[i]) * outBig[i];
    }
    CHECK(equal);
    CHECK(energy > 1.0);

    const auto columnsBig = poppedColumns(*big);
    REQUIRE(columnsBig.size() == static_cast<size_t>(end / kCol));
    bool gapless = true;
    for (size_t i = 0; i < columnsBig.size(); ++i)
        gapless = gapless && columnsBig[i] == static_cast<int64_t>(i);
    CHECK(gapless);
    CHECK(poppedColumns(*small) == columnsBig);
}

TEST_CASE("AnalysisView: freezes while the transport is stopped")
{
    auto p = std::make_unique<DoubleGeneratorProcessor>();
    p->prepareToPlay(kSr, 512);
    AnalysisView view(*p);
    view.setSize(900, 300);

    const auto signal = syllables(static_cast<int64_t>(3.0 * kSr));
    PlayHead head;
    run(*p, head, signal, 0, static_cast<int64_t>(kSr));
    // Stop before the UI timer drains the final playing block.
    head.playing = false;
    run(*p, head, signal, static_cast<int64_t>(kSr), static_cast<int64_t>(kSr) + 512);
    view.pullRecords();
    const int64_t latest = view.history().latestIndex();
    REQUIRE(latest == static_cast<int64_t>(kSr) / kCol - 1);

    run(*p, head, signal, static_cast<int64_t>(kSr) + 512, static_cast<int64_t>(2.0 * kSr));
    REQUIRE(! p->transportPlaying.load());
    view.pullRecords();
    CHECK(view.history().latestIndex() == latest);
    view.pullRecords();
    CHECK(view.history().latestIndex() == latest);

    // a restart while stopped (host reset) still clears the picture
    p->reset();
    run(*p, head, signal, static_cast<int64_t>(2.0 * kSr), static_cast<int64_t>(2.0 * kSr) + 512);
    view.pullRecords();
    CHECK(view.history().empty());
}

TEST_CASE("AnalysisView: paints without crashing")
{
    auto p = std::make_unique<DoubleGeneratorProcessor>();
    p->prepareToPlay(kSr, 512);
    AnalysisView view(*p);
    view.setSize(900, 300);

    auto signal = syllables(static_cast<int64_t>(4.0 * kSr));
    std::fill(signal.begin() + static_cast<std::ptrdiff_t>(1.6 * kSr), signal.begin() + static_cast<std::ptrdiff_t>(2.4 * kSr),
              0.0f); // a phrase break
    PlayHead head;
    run(*p, head, signal, 0, static_cast<int64_t>(signal.size()));
    view.pullRecords();
    CHECK(view.history().latestIndex() == static_cast<int64_t>(4.0 * kSr / kCol) - 1);

    for (int seconds : { 2, 4, 8 })
    {
        INFO(seconds << " s");
        view.setWindowSeconds(seconds);
        CHECK(view.windowSeconds() == seconds);
        const juce::Image image = view.createComponentSnapshot(view.getLocalBounds());
        CHECK(image.getWidth() == 900);
        CHECK(image.getHeight() == 300);
    }
}

TEST_CASE("AnalysisView: both routing modes keep the full graph and change its help")
{
    DoubleGeneratorProcessor p;
    DoubleGeneratorEditor editor(p);
    AnalysisView* view = nullptr;
    for (auto* child : editor.getChildren())
        if ((view = dynamic_cast<AnalysisView*>(child)) != nullptr)
            break;
    REQUIRE(view != nullptr);
    const auto graph = view->getBounds();
    CHECK(graph.getWidth() < editor.getWidth() - 400);
    CHECK(graph.getHeight() == 350);
    CHECK(graph.getY() == 138);
    auto* mode = p.apvts.getParameter(dbl::plugin::ids::dual);
    for (const auto lang : { dbl::plugin::Lang::EN, dbl::plugin::Lang::RU, dbl::plugin::Lang::ES })
    {
        editor.setLanguage(lang);
        editor.showHelpFor(view);
        mode->setValueNotifyingHost(0.0f);
        CHECK(editor.helpBar().getText() == dbl::plugin::tr(lang, "help.view"));
        mode->setValueNotifyingHost(1.0f);
        CHECK(view->getBounds() == graph);
        const auto help = editor.helpBar().getText();
        CHECK(help == dbl::plugin::tr(lang, "help.view.dual"));
        CHECK(help != dbl::plugin::tr(lang, "help.view"));
    }
}

TEST_CASE("AnalysisView: aligned sources render in distinct colours and a muted row dims")
{
    DoubleGeneratorProcessor p;
    p.prepareToPlay(kSr, 512);
    AnalysisView view(p);
    view.setSize(500, 350);
    view.setDualMode(true);
    PlayHead head;
    const auto signal = syllables(static_cast<int64_t>(3.0 * kSr));
    run(p, head, signal, 0, static_cast<int64_t>(signal.size()));
    view.pullRecords();
    const auto pixelsOf = [&](juce::Colour colour, int row)
    {
        const auto image = view.createComponentSnapshot(view.getLocalBounds());
        int count = 0;
        for (int y = 24 + row * 108; y < 24 + (row + 1) * 108; ++y)
            for (int x = 1; x < image.getWidth() - 1; ++x)
                count += image.getPixelAt(x, y) == colour;
        return count;
    };
    CHECK(pixelsOf(juce::Colour(0xff63d9c5), 0) > 200);
    const int normal = pixelsOf(juce::Colour(0xffff957c), 1);
    CHECK(normal > 100);
    CHECK(pixelsOf(juce::Colour(0xffaaa4ff), 2) > 100);
    namespace ids = dbl::plugin::ids;
    p.apvts.getParameter(ids::gain1)->setValueNotifyingHost(p.apvts.getParameter(ids::gain1)->convertTo0to1(-20.f));
    view.pullRecords();
    CHECK(pixelsOf(juce::Colour(0xffff957c), 1) < normal);
    p.apvts.getParameter(ids::mute1)->setValueNotifyingHost(1.f);
    view.pullRecords();
    CHECK(pixelsOf(juce::Colour(0xffff957c), 1) == 0);
}

TEST_CASE("AnalysisView: hovering a segment emphasizes the same interval on every visible row")
{
    DoubleGeneratorProcessor p;
    p.prepareToPlay(kSr, 512);
    AnalysisView view(p);
    view.setSize(900, 350);
    view.setWindowSeconds(2);
    PlayHead head;
    const auto signal = syllables(static_cast<int64_t>(4 * kSr));
    run(p, head, signal, 0, static_cast<int64_t>(signal.size()));
    view.pullRecords();

    // Input 2.7 s plus latency, relative to the [2, 4] s displayed window.
    constexpr float x = 495.f;
    const auto snapshot = [&] { return view.createComponentSnapshot(view.getLocalBounds()); };
    const auto changes = [](const juce::Image& a, const juce::Image& b, int fromY, int toY)
    {
        int count = 0;
        for (int y = fromY; y < toY; ++y)
            for (int px = 1; px < a.getWidth() - 1; ++px)
                count += a.getPixelAt(px, y) != b.getPixelAt(px, y);
        return count;
    };

    const auto idle = snapshot();
    moveOver(view, { x, 60.f });
    const auto hover = snapshot();
    CHECK(changes(idle, hover, 0, 24) > 20);
    for (const int top : { 24, 132, 241 })
        CHECK(changes(idle, hover, top, top + 108) > 100);
    moveOver(view, { x, 280.f });
    CHECK(changes(hover, snapshot(), 0, 350) == 0);

    head.playing = false;
    run(p, head, signal, 0, 512);
    view.pullRecords();
    CHECK(changes(hover, snapshot(), 0, 350) == 0);
    head.playing = true;
    run(p, head, signal, 0, 512); // seek back to the beginning: no old hover readout
    view.pullRecords();
    CHECK(changes(idle, snapshot(), 0, 24) == 0);

    // Single still highlights the matching first double and has no second waveform.
    p.apvts.getParameter(dbl::plugin::ids::dual)->setValueNotifyingHost(0.f);
    view.setDualMode(false);
    run(p, head, signal, 512, static_cast<int64_t>(signal.size()));
    view.pullRecords();
    moveOver(view, { x, 0.f });
    const auto single = snapshot();
    moveOver(view, { x, 280.f });
    CHECK(changes(single, snapshot(), 187, 350) > 100);
}

TEST_CASE("AnalysisView: each connector starts at the original and meets its own waveform cut")
{
    DoubleGeneratorProcessor p;
    p.prepareToPlay(kSr, 512);
    AnalysisView view(p);
    view.setSize(900, 350);
    view.setWindowSeconds(2);
    PlayHead head;
    const auto signal = syllables(static_cast<int64_t>(4 * kSr));
    run(p, head, signal, 0, static_cast<int64_t>(signal.size()));
    view.pullRecords();

    const auto [dry, first, second] = shiftedBoundary(view);
    REQUIRE(std::abs(dry - first) > 4.f);
    REQUIRE(std::abs(dry - second) > 4.f);
    const auto image = view.createComponentSnapshot(view.getLocalBounds());
    const auto wetTintAt = [&](float x, int y, bool voice2)
    {
        const int centre = juce::roundToInt(x);
        for (int px = centre - 1; px <= centre + 1; ++px)
        {
            const auto pixel = image.getPixelAt(px, y);
            if (voice2 ? pixel.getBlue() > 92 && pixel.getRed() > 58
                       : pixel.getRed() > 83 && pixel.getRed() > pixel.getBlue())
                return true;
        }
        return false;
    };
    CHECK(wetTintAt(dry, 133, false));
    CHECK(wetTintAt(first, 138, false));
    CHECK(wetTintAt(first, 235, false));
    CHECK(wetTintAt(dry, 243, true));
    CHECK_FALSE(wetTintAt(first, 243, true));
    CHECK(wetTintAt(second, 247, true));
    CHECK(wetTintAt(second, 344, true));
}

TEST_CASE("Editor: export native Tracks snapshots while playing", "[.snapshot]")
{
    const auto folder = juce::SystemStats::getEnvironmentVariable("DOUBLE_TRACKS_SNAPSHOT_DIR", {});
    if (folder.isEmpty())
        SKIP("Set DOUBLE_TRACKS_SNAPSHOT_DIR to a directory containing dry.wav.");
    const juce::File directory(folder);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(directory.getChildFile("dry.wav")));
    REQUIRE(reader != nullptr);
    const int length = static_cast<int>(std::min(reader->lengthInSamples, juce::int64(6.75 * reader->sampleRate)));
    REQUIRE(length >= 5 * reader->sampleRate);
    juce::AudioBuffer<float> audio(1, length);
    REQUIRE(reader->read(&audio, 0, length, 0, true, false));
    const float peak = audio.getMagnitude(0, length);
    REQUIRE(peak > 0.f);
    audio.applyGain(0.9f / peak);
    const auto* samples = audio.getReadPointer(0);
    const std::vector<float> signal(samples, samples + length);

    namespace ids = dbl::plugin::ids;
    using dbl::plugin::Lang;
    const auto save = [&](bool dual, std::initializer_list<std::pair<Lang, const char*>> captures)
    {
        DoubleGeneratorProcessor p;
        p.apvts.getParameter(ids::dual)->setValueNotifyingHost(dual ? 1.f : 0.f);
        auto& seed = *p.apvts.getParameter(ids::seed);
        seed.setValueNotifyingHost(seed.convertTo0to1(42.f));
        p.prepareToPlay(reader->sampleRate, 512);
        DoubleGeneratorEditor editor(p);
        AnalysisView* view = nullptr;
        for (auto* child : editor.getChildren())
            if ((view = dynamic_cast<AnalysisView*>(child)) != nullptr)
                break;
        REQUIRE(view != nullptr);
        PlayHead head;
        run(p, head, signal, 0, length);
        view->pullRecords();
        REQUIRE_FALSE(view->history().empty());
        REQUIRE(p.transportPlaying.load());

        const auto capture = [&](const char* name)
        {
            const auto image = editor.createComponentSnapshot(editor.getLocalBounds());
            REQUIRE(image.getWidth() == 1000);
            REQUIRE(image.getHeight() == 686);
            juce::MemoryOutputStream encoded;
            REQUIRE(juce::PNGImageFormat().writeImageToStream(image, encoded));
            REQUIRE(directory.getChildFile(name).replaceWithData(encoded.getData(), encoded.getDataSize()));
        };
        for (const auto& [lang, name] : captures)
        {
            editor.setLanguage(lang);
            capture(name);
        }
        if (dual)
        {
            editor.setLanguage(Lang::RU);
            const auto [dry, first, second] = shiftedBoundary(*view);
            REQUIRE(std::abs(dry - first) > 0.5f);
            REQUIRE(std::abs(dry - second) > 0.5f);
            moveOver(*view, { std::max({ dry, first, second }) + 2.f, 65.f });
            capture("tracks-ru-hover.png");
        }
    };
    save(true, { { Lang::EN, "tracks-en.png" }, { Lang::RU, "tracks-ru.png" }, { Lang::ES, "tracks-es.png" } });
    save(false, { { Lang::RU, "tracks-single.png" } });
}
