# Double Generator: start here

Double Generator is a vocal doubling effect. New plugin instances open in **Tracks Dual**, with the original and two distinct doubles; **Tracks Single** hides the second double and keeps the original available. Each row has pan, level, mute, Solo and fixed pitch (`100 × semitones + fine cents`). The original is pitch-transparent only when that sum is zero; wet pitch variation is independent of fixed pitch. Double-click a Tracks pan/level fader or pitch knob to reset it to its parameter default, or click its value to enter a number. Level faders have a 0 dB detent when dragged; hovering an analysis segment shows the corresponding segment and measured shifts across tracks. Both modes report 400 ms latency; Dual caps each double's Timing at 30 ms.

Old projects keep their legacy routing until a Tracks mixer edit or a full preset load. Legacy Single is wet-only; legacy Dual adds the delayed original and uses fixed −6 dB doubles with outward pans (100% linked by default). `double_render` retains the legacy syntax and defaults, with explicit `--tracks` for the mixer and its `--solo-dry`, `--solo1` and `--solo2` switches. Playback and offline rendering matter more than live monitoring; preserve the current sound unless the task calls for different voicing.

Keep the engine clock continuous through short loop wraps. Bypass outputs the delayed original and crossfades back to the effect on resume. WSOLA preserves attacks where possible and adapts its correlation window to the voice period.

- [README.md](README.md): English user guide, parameter ranges, factory presets, CLI, installation. Keep [README.ru.md](README.ru.md) in sync. The editor defaults to English unless the user has chosen a language.
- [docs/architecture.md](docs/architecture.md): signal path, timing model, threads, persistence and design decisions.

## Get a working baseline

Windows x64, Visual Studio 2022 with desktop C++, Git and CMake ≥ 3.22. Run in the repository root (first configure needs network access to fetch pinned dependencies):

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

`double_tests` exercises the JUCE-free engine; `plugin_tests` exercises the processor, state and editor. Build **all** targets before full CTest: the CLI tests also need `double_render`. For a focused run, e.g. `ctest --test-dir build -C Release -R Planner --output-on-failure`. Run GUI tests in an interactive desktop session. Keep tests' settings/presets in temp directories.

Release bundle: `build/plugin/DoubleGenerator_artefacts/Release/VST3/Double Generator.vst3`. If pluginval is available, validate the **whole bundle**, e.g.:

```powershell
& '.\build\tools\pluginval.exe' --strictness-level 5 --validate 'build\plugin\DoubleGenerator_artefacts\Release\VST3\Double Generator.vst3'
```

pluginval is an optional external executable, not part of a clean checkout. On the development machine FL Studio uses a junction to the bundle. If Windows reports the binary is locked, unload it or close FL before rebuilding. Do not delete the junction or overwrite a user's installed plugins to resolve this.

## Where to make a change

| Change | Start with | Check alongside it |
|---|---|---|
| Syllable detection, shifts, pitch | `core/src/{FrameAnalyzer,Segmenter,Planner}.cpp` | `SegmenterTests`, `PlannerTests`, `DoubleEngineTests` |
| Time stretch / interpolation | `core/src/{GrainEngine,RingBuffer}.cpp` | Identity, F0, attack preservation, adaptive correlation, continuity and render cost in Release |
| Routing, latency, seeks, bypass | `plugin/PluginProcessor.cpp`, `core/src/DoubleEngine.cpp` | Stereo and mono fold-down, smooth resume from delayed dry, jump/reset/jitter, dry latency and engine clock continuity through short loop wraps |
| New parameter | `plugin/Parameters.*`, the owning core params | CLI options, presets, state defaults, labels/help **in all 3 languages**, README |
| Preset or state format | `plugin/PresetManager.*`, processor state methods | Old projects, missing values, Cyrillic names, seed preservation |
| Visuals | `plugin/PluginEditor.*`, `plugin/AnalysisView.*`, `plugin/AnalysisHistory.*` | EN/RU/ES at actual window size; playing, stopped and empty view; tooltips and keyboard |
| Offline file processing | `tools/double_render.cpp` | Legacy Single, legacy `--dual` and `--tracks` in both modes; stereo expansion, dry isolation, fixed pitch, block invariance, exact length, clipping count/peak on written samples, invalid inputs and failed writes |

## Invariants worth testing before handing off

1. Same audio, seed, initial state, sample rate and parameter timeline must produce the same take across host block sizes. Test a 1-sample block and a block larger than the prepared size. This is not a promise of bit identity across CPU architectures or different host automation schedules.
2. The audio callback must not wait on the message thread, allocate, touch disk or draw. Allocate in `prepare`; UI data may be dropped, samples may not. Stereo channels use one timing map.
3. Keep host parameter IDs, plugin class identity and state schema compatible. Legacy pan reaches the DSP as 0–100; Tracks pan is signed −100…100. Variation, stretch and sensitivity are fractions there. Factory and v2 user presets recall generation and the full mixer, including fixed pitch. Older user presets recall generation only. Seed and Solo are DAW state only. Projects predating Dual default to legacy Single.
4. For changes to sound, compare the original **plus** the latency-aligned double in mono, then listen to the double solo. Hard L/R panning can hide comb filtering. A coherence score or a passing pluginval run is not a listening test.
5. For a release check the linked VST3, not just Standalone or the CLI. Report what was actually run, any remaining audible/visual limitations and which paths were not verified.
