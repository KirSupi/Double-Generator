// double_render: offline WAV renderer running the same DoubleEngine as the plugin.

#include "double/DoubleEngine.h"
#include "double/dev/TestSignals.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace
{
enum class Routing { Either, Legacy, Tracks };

struct Option
{
    const char* name;
    double min, max, value;
    bool isInt;
    Routing routing = Routing::Either;
};

constexpr dbl::EngineParams kEngineDefaults{};

// Defaults and ranges match the plugin parameters (plugin/Parameters.cpp); percent values are divided by 100.
struct Options
{
    Option seed{ "--seed", 0, 999999, 1, true };
    Option timing{ "--timing", 0, 60, 30, false };
    Option minOffset{ "--min-offset", 0, 40, 12, false };
    Option variation{ "--variation", 0, 100, 60, false };
    Option stretch{ "--stretch", 2, 30, 12, false };
    Option sensitivity{ "--sensitivity", 0, 100, 50, false };
    Option minSegment{ "--min-segment", 40, 400, 90, false };
    Option silence{ "--silence", -80, -20, -50, false };
    Option pitch{ "--pitch", 0, 50, 12, false };
    Option volume{ "--volume", 0, 6, 1, false };
    Option gain{ "--gain", -24, 12, 0, false };
    Option block{ "--block", 1, 65536, 512, true };
    Option panL{ "--pan-l", 0, 100, 100, false, Routing::Legacy };
    Option panR{ "--pan-r", 0, 100, 100, false, Routing::Legacy };
    Option dryGain{ "--dry-gain", -60, 6, 0, false };
    Option dryPan{ "--dry-pan", -100, 100, kEngineDefaults.dryPan, false, Routing::Tracks };
    Option pan1{ "--pan1", -100, 100, kEngineDefaults.pan1, false, Routing::Tracks };
    Option pan2{ "--pan2", -100, 100, kEngineDefaults.pan2, false, Routing::Tracks };
    Option gain1{ "--gain1", -60, 6, kEngineDefaults.gain1Db, false, Routing::Tracks };
    Option gain2{ "--gain2", -60, 6, kEngineDefaults.gain2Db, false, Routing::Tracks };
    Option dryPitch{ "--dry-pitch", -24, 24, 0, true, Routing::Tracks };
    Option pitch1{ "--pitch1", -24, 24, 0, true, Routing::Tracks };
    Option pitch2{ "--pitch2", -24, 24, 0, true, Routing::Tracks };
    Option dryFine{ "--dry-fine", -100, 100, 0, true, Routing::Tracks };
    Option fine1{ "--fine1", -100, 100, 0, true, Routing::Tracks };
    Option fine2{ "--fine2", -100, 100, 0, true, Routing::Tracks };
    bool dual = false;
    bool unlink = false;
    bool tracks = false;
    bool linkPans = false;
    bool muteDry = false, mute1 = false, mute2 = false;
    bool soloDry = false, solo1 = false, solo2 = false;

    std::vector<Option*> all()
    {
        return { &seed, &timing, &minOffset, &variation, &stretch, &sensitivity, &minSegment,
                 &silence, &pitch, &volume, &gain, &block, &panL, &panR, &dryGain,
                 &dryPan, &pan1, &pan2, &gain1, &gain2, &dryPitch, &pitch1, &pitch2, &dryFine, &fine1, &fine2 };
    }

    dbl::EngineParams engineParams() const
    {
        dbl::EngineParams e;
        e.seg.sensitivity = static_cast<float>(sensitivity.value / 100.0);
        e.seg.minSegmentMs = static_cast<float>(minSegment.value);
        e.seg.silenceThresholdDb = static_cast<float>(silence.value);
        e.plan.seed = static_cast<uint64_t>(seed.value);
        e.plan.timingMs = static_cast<float>(timing.value);
        e.plan.minOffsetMs = static_cast<float>(minOffset.value);
        e.plan.variation = static_cast<float>(variation.value / 100.0);
        e.plan.stretchLimit = static_cast<float>(stretch.value / 100.0);
        e.plan.pitchVarCents = static_cast<float>(pitch.value);
        e.plan.volumeVarDb = static_cast<float>(volume.value);
        e.outputGainDb = static_cast<float>(gain.value);
        e.dual = dual;
        e.panL = static_cast<float>(panL.value);
        e.panR = static_cast<float>(panR.value);
        e.panLink = tracks ? linkPans : !unlink;
        e.dryGainDb = static_cast<float>(dryGain.value);
        e.tracks = tracks;
        e.dryPan = static_cast<float>(dryPan.value);
        e.pan1 = static_cast<float>(pan1.value);
        e.pan2 = static_cast<float>(pan2.value);
        e.gain1Db = static_cast<float>(gain1.value);
        e.gain2Db = static_cast<float>(gain2.value);
        e.muteDry = muteDry;
        e.mute1 = mute1;
        e.mute2 = mute2;
        e.soloDry = soloDry;
        e.solo1 = solo1;
        e.solo2 = solo2;
        e.dryCents = static_cast<float>(100 * dryPitch.value + dryFine.value);
        e.voice1Cents = static_cast<float>(100 * pitch1.value + fine1.value);
        e.voice2Cents = static_cast<float>(100 * pitch2.value + fine2.value);
        return e;
    }
};

int fail(const std::string& message)
{
    std::cerr << "double_render: " << message << "\n";
    return 1;
}

void printUsage()
{
    std::cerr << "usage:\n"
                 "  double_render <in.wav> <out.wav> [--seed N] [--timing ms] [--min-offset ms] [--variation %]\n"
                 "                [--stretch %] [--sensitivity %] [--min-segment ms] [--silence dB] [--pitch cents]\n"
                 "                [--volume dB] [--gain dB] [--block N]\n"
                 "                [--dual] [--pan-l %] [--pan-r %] [--unlink] [--dry-gain dB]\n"
                 "  double_render <in.wav> <out.wav> --tracks [common options] [--dual] [--dry-gain dB]\n"
                 "                [--dry-pan %] [--pan1 %] [--pan2 %] [--gain1 dB] [--gain2 dB]\n"
                 "                [--mute-dry] [--mute1] [--mute2] [--link-pans]\n"
                 "                [--solo-dry] [--solo1] [--solo2]\n"
                 "                [--dry-pitch st] [--pitch1 st] [--pitch2 st] [--dry-fine cents] [--fine1 cents] [--fine2 cents]\n"
                 "  double_render --synth <out.wav>\n"
                 "Tracks writes stereo: dry + voice 1, plus voice 2 with --dual. Signed pans: -100..100, independent by default.\n"
                 "--link-pans mirrors pan1 onto pan2. Track gains: -60..6 dB (-60 mutes).\n"
                 "Fixed pitch: integer -24..24 semitones plus integer -100..100 cents. --pitch sets wet pitch variation.\n"
                 "Dry is pitch-transparent only when its combined shift is zero.\n"
                 "Use --pan-l, --pan-r and --unlink only without --tracks.\n";
}

bool parseNumber(const std::string& text, double& out)
{
    if (text.empty())
        return false;
    char* end = nullptr;
    out = std::strtod(text.c_str(), &end);
    return end == text.c_str() + text.size() && std::isfinite(out);
}

template <typename WriteSamples>
int writeWav(const juce::File& file, int channels, double sampleRate, WriteSamples writeSamples)
{
    const auto path = file.getFullPathName().toStdString();
    if (file.isDirectory())
        return fail("output is a directory: " + path);
    juce::TemporaryFile staged(file);
    auto output = staged.getFile().createOutputStream();
    if (output == nullptr)
        return fail("cannot open output file " + path);
    auto* fileStream = output.get();
    std::unique_ptr<juce::OutputStream> stream = std::move(output);

    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions{}
                                                  .withSampleRate(sampleRate)
                                                  .withNumChannels(channels)
                                                  .withBitsPerSample(24));
    if (!writer)
        return fail("cannot create WAV writer for " + path);
    if (const auto status = writeSamples(*writer); status != 0)
        return status;
    if (!writer->flush())
        return fail("cannot finalise " + path);
    fileStream->flush();
    if (fileStream->getStatus().failed())
        return fail("cannot flush " + path);
    writer.reset();
    return staged.overwriteTargetFileWithTemporary() ? 0 : fail("cannot replace " + path);
}

std::vector<float> demoSignal(double sr)
{
    using namespace dbl::dev;
    auto x = concat({ silence(sr, 0.4),
                      syllables(sr, { 0.0, 0.28, 0.52, 0.80, 1.10, 1.38 }, 0.26, 220.0f, 0.5f, 11),
                      silence(sr, 0.6),
                      syllables(sr, { 0.0, 0.22, 0.50, 0.75, 1.00, 1.30, 1.60 }, 0.30, 196.0f, 0.5f, 12),
                      silence(sr, 0.5),
                      syllables(sr, { 0.0, 0.30, 0.60, 0.90, 1.25 }, 0.35, 247.0f, 0.5f, 13) });
    x.resize(numSamples(sr, 8.0), 0.0f);
    return x;
}

int runSynth(const juce::File& out)
{
    constexpr double sr = 48000.0;
    const auto x = demoSignal(sr);
    juce::AudioBuffer<float> buffer(1, static_cast<int>(x.size()));
    std::copy(x.begin(), x.end(), buffer.getWritePointer(0));

    const int status = writeWav(out, 1, sr, [&](juce::AudioFormatWriter& writer)
    {
        return writer.writeFromAudioSampleBuffer(buffer, 0, buffer.getNumSamples()) ? 0 : fail("cannot write demo WAV");
    });
    if (status != 0)
        return status;
    std::cout << "wrote " << out.getFullPathName().toStdString() << " (48000 Hz, mono, 8 s)\n";
    return 0;
}

int runRender(const juce::File& in, const juce::File& out, const Options& opt)
{
    if (!in.existsAsFile())
        return fail("input file not found: " + in.getFullPathName().toStdString());
    if (out.existsAsFile())
    {
        std::error_code error;
        if (std::filesystem::equivalent(std::filesystem::u8path(in.getFullPathName().toStdString()),
                                        std::filesystem::u8path(out.getFullPathName().toStdString()), error))
            return fail("input and output refer to the same file");
        if (error)
            return fail("cannot check output file identity: " + error.message());
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(in));
    if (reader == nullptr)
        return fail("cannot read audio file: " + in.getFullPathName().toStdString());

    const int inputChannels = static_cast<int>(reader->numChannels);
    if (inputChannels < 1 || inputChannels > 2)
        return fail("only mono or stereo input is supported (got " + std::to_string(inputChannels) + " channels)");
    const int channels = opt.dual || opt.tracks ? 2 : inputChannels;

    const double sr = reader->sampleRate;
    // Bound FFT/history allocation and exclude rates for which the analysis hop would be zero.
    if (!(sr > 100 && sr <= 768000))
        return fail("unsupported input sample rate (expected >100 through 768000 Hz)");
    dbl::DoubleEngine engine;
    const int block = static_cast<int>(opt.block.value);
    engine.prepare(sr, channels, block);
    const int latency = engine.latencySamples();

    const auto length = reader->lengthInSamples;
    if (length < 0 || length > std::numeric_limits<juce::int64>::max() / (3 * channels) - latency)
        return fail("input file is too long");

    engine.reset(0);
    engine.setParams(opt.engineParams());

    juce::AudioBuffer<float> work(channels, block);
    juce::int64 clipped = 0;
    float peak = 0.0f;
    const int status = writeWav(out, channels, sr, [&](juce::AudioFormatWriter& writer)
    {
        const auto end = length + latency;
        for (juce::int64 pos = 0; pos < end;)
        {
            const int n = static_cast<int>(std::min<juce::int64>(block, end - pos));
            const int input = static_cast<int>(std::clamp<juce::int64>(length - pos, 0, n));
            if (input > 0 && !reader->read(&work, 0, input, pos, true, true))
                return fail("cannot read samples from " + in.getFullPathName().toStdString());
            if (channels > inputChannels)
                std::copy_n(work.getReadPointer(0), input, work.getWritePointer(1));
            work.clear(input, n - input);
            engine.process(work.getArrayOfWritePointers(), channels, n);
            const int skip = static_cast<int>(std::clamp<juce::int64>(latency - pos, 0, n));
            for (int ch = 0; ch < channels; ++ch)
            {
                const float* samples = work.getReadPointer(ch);
                for (int i = skip; i < n; ++i)
                {
                    const float magnitude = std::abs(samples[i]);
                    peak = std::max(peak, magnitude);
                    clipped += magnitude > 1.0f;
                }
            }
            if (n > skip && !writer.writeFromAudioSampleBuffer(work, skip, n - skip))
                return fail("cannot write samples to " + out.getFullPathName().toStdString());
            pos += n;
        }
        return 0;
    });
    if (status != 0)
        return status;
    if (clipped > 0)
        std::cerr << "double_render: clipping: " << clipped << " samples, peak "
                  << std::fixed << std::setprecision(2) << 20.0 * std::log10(static_cast<double>(peak)) << " dBFS\n";
    std::cout << "wrote " << out.getFullPathName().toStdString() << " (" << length << " samples, " << channels << " ch, "
              << sr << " Hz)\n";
    return 0;
}
} // namespace

#ifdef _MSC_VER
int wmain(int argc, wchar_t* argv[])
{
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i)
        args.push_back(juce::String(argv[i]).toStdString());
#else
int main(int argc, char* argv[])
{
    const std::vector<std::string> args(argv + 1, argv + argc);
#endif
    const auto cwd = juce::File::getCurrentWorkingDirectory();
    const auto fileArg = [&](const std::string& s) { return cwd.getChildFile(juce::String::fromUTF8(s.c_str())); };

    if (args.size() == 2 && args[0] == "--synth" && !args[1].empty() && args[1].rfind("--", 0) != 0)
        return runSynth(fileArg(args[1]));

    if (args.size() < 2 || args[0].rfind("--", 0) == 0 || args[1].rfind("--", 0) == 0)
    {
        printUsage();
        return 1;
    }

    Options opt;
    const auto numericOptions = opt.all();
    const struct Flag
    {
        const char* name;
        bool Options::*value;
        Routing routing;
    } flags[] = {
        { "--dual", &Options::dual, Routing::Either },
        { "--unlink", &Options::unlink, Routing::Legacy },
        { "--tracks", &Options::tracks, Routing::Either },
        { "--link-pans", &Options::linkPans, Routing::Tracks },
        { "--mute-dry", &Options::muteDry, Routing::Tracks },
        { "--mute1", &Options::mute1, Routing::Tracks },
        { "--mute2", &Options::mute2, Routing::Tracks },
        { "--solo-dry", &Options::soloDry, Routing::Tracks },
        { "--solo1", &Options::solo1, Routing::Tracks },
        { "--solo2", &Options::solo2, Routing::Tracks },
    };
    const char* legacyOption = nullptr;
    const char* tracksOption = nullptr;
    const auto recordRouting = [&](const char* name, Routing routing)
    {
        if (routing == Routing::Legacy)
            legacyOption = name;
        if (routing == Routing::Tracks)
            tracksOption = name;
    };
    for (size_t i = 2; i < args.size(); ++i)
    {
        const auto flag = std::find_if(std::begin(flags), std::end(flags),
                                       [&](const Flag& f) { return args[i] == f.name; });
        if (flag != std::end(flags))
        {
            opt.*(flag->value) = true;
            recordRouting(flag->name, flag->routing);
            continue;
        }
        Option* match = nullptr;
        for (auto* o : numericOptions)
            if (args[i] == o->name)
                match = o;
        if (match == nullptr)
        {
            printUsage();
            return fail("unknown option " + args[i]);
        }
        double v = 0.0;
        if (i + 1 >= args.size() || !parseNumber(args[i + 1], v))
            return fail("option " + args[i] + " needs a numeric value");
        const auto& text = args[i + 1];
        const bool fixedPitch = match->isInt && match->routing == Routing::Tracks;
        const bool decimalInteger = text.find_first_not_of("0123456789", text[0] == '+' || text[0] == '-' ? 1 : 0)
                                  == std::string::npos;
        if (v < match->min || v > match->max || (match->isInt && v != std::floor(v))
            || (fixedPitch && !decimalInteger))
        {
            std::string range = juce::String(match->min).toStdString() + " .. " + juce::String(match->max).toStdString();
            return fail("option " + args[i] + " must be " + (match->isInt ? "an integer " : "") + "in " + range);
        }
        match->value = v;
        recordRouting(match->name, match->routing);
        ++i;
    }

    if (opt.tracks && legacyOption != nullptr)
        return fail(std::string(legacyOption) + " cannot be used with --tracks");
    if (!opt.tracks && tracksOption != nullptr)
        return fail(std::string(tracksOption) + " requires --tracks");
    return runRender(fileArg(args[0]), fileArg(args[1]), opt);
}
