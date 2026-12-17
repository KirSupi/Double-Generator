# Double Generator

Double Generator is a Windows VST3 effect that turns one vocal take into one or two doubles. It detects syllables and varies their timing, pitch and level independently for each voice. Mix the doubles with the original on the same track, or mute the original for a send.

![Double Generator in Dual mode, with the original vocal and two doubles, segment markers and per-track controls](docs/images/tracks-en.png)

English · [Русский](README.ru.md) · [Build and install](#build-and-install) · [Offline rendering](#offline-rendering) · [How it works](docs/architecture.md)

## Start with a vocal

1. Insert **Double Generator** on an isolated vocal track. **Two doubles** is the default: the original stays in the centre at 100%, with two doubles at 50% each, panned 75% left and right.
2. Play a phrase. Hover over a syllable to highlight it across the waveforms and see how far each double moved in milliseconds. Change **Seed** to try a different performance with the same settings.
3. Use **S** to listen to one or more tracks and **M** to mute a track. Check the blend in mono and lower **Output** if the sum clips. There is no automatic gain reduction.

The plugin reports **400 ms of latency** so it can plan shifts before an attack. Use it for mixing and offline rendering rather than live vocal monitoring.

## Mixer

**One double** keeps the original and the first double. Adding a double does not turn down the original. For a wet-only return, mute the original.

| Control | Behaviour |
| --- | --- |
| Pitch / Fine | Set a fixed interval on any track: ±24 semitones plus ±100 cents. At a total of zero, the original bypasses pitch processing. |
| Pan | −100 to +100. The original uses stereo balance. Each double is summed to mono and panned with equal power. **Mirror double pans** links only the two doubles. |
| Level | −60 to +6 dB. The minimum is silent. Switch between % and dB without changing the mix. Dragging snaps to 100% (0 dB). |
| M / S | Mute overrides Solo. In One double mode, the hidden second double's Solo has no effect. |

Click a value or press Tab to type it, then press Enter to apply or Esc to cancel. Try `50%`, `-6 dB` or a pan of `-75`. Double-click a knob or fader to restore its default.

The interface starts in **English**. Choose EN, RU or ES at the top right. Your choice is remembered across projects.

## Presets

The 16 factory presets include **Natural**, **Tight**, **Subtle**, **Loose**, **Fast rap**, **Wide chorus**, **Pop lead**, **Airy backing vocals**, **Long notes**, **Spoken word**, **Quiet vocal** and **Timing only**, plus four mixes:

| Mix | Level per double | Pan 1 / 2 | Fixed pitch 1 / 2 |
| --- | ---: | ---: | ---: |
| Quiet doubles | 20% | −60 / +60 | Unison |
| Two doubles in mono | 30% | 0 / 0 | Unison |
| Octave backing vocals | 20% | −55 / +55 | −12 / +12 semitones |
| Micro pitch | 35% | −100 / +100 | −7 / +7 cents |

**Save** writes a `.dgpreset` file to `Documents\Double Generator\Presets`. Factory and new user presets recall the generator and mixer, including fixed pitch. Seed and Solo stay with the DAW project. Older user presets change only the generator. Older projects keep their original routing until you edit the mixer or load a full preset.

## Fine-tune the doubles

| Parameter | Range | Default | What to listen for |
| --- | --- | ---: | --- |
| Seed | 0–999999 | 1 | A repeatable pattern of timing, pitch and gain changes |
| Timing | 0–60 ms | 30 ms | Maximum lead or lag, capped at 30 ms per voice in Dual |
| Min offset | 0–40 ms | 12 ms | Minimum target separation within a phrase, limited by Timing |
| Variation | 0–100% | 60% | How much the timing changes between syllables |
| Stretch | 2–30% | 12% | How quickly a voice can move to a new offset |
| Sensitivity | 0–100% | 50% | Higher values detect more syllable boundaries |
| Min segment | 40–400 ms | 90 ms | Minimum spacing between detected attacks |
| Silence gate | −80 to −20 dB | −50 dB | Pauses where timing can return to zero |
| Pitch spread | 0–50 cents | 12 cents | Syllable variation and slow drift, added to the doubles' fixed pitch |
| Level spread | 0–6 dB | 1 dB | Gain variation between syllables |
| Output | −24 to +12 dB | 0 dB | Gain after all tracks are summed |

## Build and install

Tested on Windows x64 with Visual Studio 2022 (Desktop development with C++), Git and CMake 3.22 or newer. The first configure downloads JUCE and Catch2. Run from the repository root in PowerShell:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Copy the **entire** `Double Generator.vst3` folder from `build\plugin\DoubleGenerator_artefacts\Release\VST3` to `C:\Program Files\Common Files\VST3`, then rescan plugins in your DAW. The build also produces a standalone application and a WAV renderer. Run the editor tests in an interactive desktop session.

## Offline rendering

Try the engine without a DAW. This example generates eight seconds of synthetic syllables, then renders the original plus two doubles with fixed detuning and no random pitch variation:

```powershell
$render = '.\build\tools\double_render_artefacts\Release\double_render.exe'
& $render --synth demo.wav
& $render demo.wav doubles.wav --tracks --dual --seed 42 --pitch 0 --fine1 -7 --fine2 7
```

`--tracks` writes stereo and includes the original and first double. Add `--dual` for the second. Without `--tracks`, the CLI retains its original wet-only default. Run the executable without arguments for usage.

<details>
<summary>Renderer options</summary>

```text
double_render input.wav output.wav [--seed N] [--timing ms] [--min-offset ms]
    [--variation %] [--stretch %] [--sensitivity %] [--min-segment ms]
    [--silence dB] [--pitch cents] [--volume dB] [--gain dB] [--block N]
    [--dual] [--dry-gain dB]
```

Add `--tracks` to use the mixer options below:

| Options | Values |
| --- | --- |
| `--dry-pan`, `--pan1`, `--pan2` | −100 to +100; `--link-pans` mirrors the first double's pan |
| `--dry-gain`, `--gain1`, `--gain2` | −60 to +6 dB per track |
| `--mute-dry`, `--mute1`, `--mute2` | Mute individual tracks |
| `--solo-dry`, `--solo1`, `--solo2` | Solo one or more audible tracks |
| `--dry-pitch`, `--pitch1`, `--pitch2` | Whole semitones from −24 to +24 |
| `--dry-fine`, `--fine1`, `--fine2` | Whole cents from −100 to +100 |

`--pitch` sets random pitch spread, not the fixed interval. In legacy Dual mode, use `--pan-l` and `--pan-r` for outward pans from 0 to 100, with `--unlink` for independent settings. `--block` accepts 1 to 65536 samples and defaults to 512.

</details>

The renderer compensates for latency, preserves the input frame count and writes 24-bit PCM WAV. It reports clipped samples and the peak before clipping. Use different input and output paths.

## Development

See [Architecture](docs/architecture.md) for the timing model, signal path and host integration. [AGENTS.md](AGENTS.md) lists the build targets and regression checks.

The build fetches [JUCE](https://github.com/juce-framework/JUCE) and uses [Catch2](https://github.com/catchorg/Catch2) for tests. See the [JUCE licensing terms](https://juce.com/legal/juce-8-licence/) and the dependency licenses before distributing builds.
