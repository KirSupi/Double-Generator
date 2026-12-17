# Double Generator architecture

English · [Русский](architecture.ru.md) · [User guide](../README.md)

## One analysis, two performances

`DoubleEngine` writes incoming audio to a `RingBuffer`. `FrameAnalyzer` measures energy and positive spectral flux on the channel mean. `Segmenter` combines these measurements with a minimum interval, hysteresis and a silence hold. A `SilenceEnd` event is already the first attack of a phrase. A segment is an interval between decisions, not an audio clip cut out of the input.

Two `Planner` instances use the same boundaries but different seeds. Hashing the seed, absolute frame index and a per-parameter salt keeps the performance independent of the host block size. Pitch combines syllable offsets with smooth drift. The second voice runs in Single mode too, so entering Dual does not require a warm-up.

Timing targets stay on one side of the original within a phrase. Repeatedly crossing zero delay can produce audible comb filtering in mono. In Dual the voices aim for opposite sides, with each target capped at 30 ms. A short pause may leave too little time to change sides. The stretch limit takes precedence over reaching the target immediately.

## Mapping input to output

For input sample `u`, planned shift `s(u)` and latency `L = round(0.4 × sampleRate)`, the nominal output is `t = u + L + s(u)`. At 48 kHz, a syllable at 1.000 s shifted by +20 ms plays at 1.420 s, or **1.020 s after host compensation**. Each planner's mapping is inverted at the grain centre. The 400 ms budget covers detection, ramps ahead of attacks and the synthesis search window.

`GrainEngine` overlaps roughly 30 ms Hann windows at half-window hops. WSOLA aligns each window to the continuation of the previous one using normalized correlation. Where pitch is clear, it compares about two periods near the centre of the overlap. Otherwise it uses the full overlap. It favours continuity when repeating an attack would produce a second onset. The alignment search means the displayed shift is a plan, not an exact measurement of each waveform peak.

Pitch changes the read step within a grain. Large upward shifts use a precomputed bandlimited interpolation table. A double's fixed shift is added to its planner variation. A nonzero shift on the original uses a separate stereo synthesis path without random variation or timing offsets. Returning to zero crossfades to the exact delayed input.

## Mixer and transport

Tracks mixes the delayed stereo original with one or two mono doubles. The original uses balance; the doubles use equal-power pan. A shared audibility rule applies Solo only to visible rows, then Mute. Mix changes ramp over 20 ms, and Output is applied last. Mono output is the stereo mean. Mono-to-stereo input is duplicated before processing.

`PluginProcessor` prepares two engines. On a transport jump the previous engine drains with silence while the other starts at the new absolute position. Short backward loop wraps keep a continuous engine clock. Bypass has a separate delayed dry line; processing continues and the effect fades back in over 5 ms. A seek clears obsolete audio. Starting mid-word cannot reconstruct the detector's prior history.

Analysis and plan commits run on an absolute 32-sample grid. Once a grain has read a region, the planner cannot rewrite it. The callback uses prepared storage. Neither UI work nor disk access belongs on the audio thread.

## Analysis display

The active engine sends events and 256-sample columns through bounded single-producer, single-consumer queues. Columns include pre-fader source extrema and separate shifts for each double. `AnalysisHistory` retains the visible interval plus latency and interpolates adjacent valid columns to locate a boundary on each row. `AnalysisView` draws the aligned waveforms, highlights matching segments and displays signed shifts on hover. Under load, the UI can drop telemetry without dropping audio.

## State and compatibility

| Storage | Contents |
| --- | --- |
| DAW project | All parameters including Seed and Solo, selected preset name and legacy routing flag |
| Factory and v2 `.dgpreset` | Generator settings and Tracks mix, including mode, pan link, levels, mutes and fixed pitch |
| Earlier user presets | Generator settings only |
| User settings | Explicit language choice across projects; English if missing or invalid |

Legacy Single passes only the first wet voice with its stereo channels intact. Legacy Dual adds two −6 dB doubles with outward pans to the delayed original. Opening the editor does not migrate the project. A mixer edit transfers the current settings to Tracks; loading a full preset applies that preset's mix instead.

Saving a legacy mix captures the displayed mixer values without changing playback. Restoring a DAW project uses the preset name only as a reference for the modified indicator, so editing a preset file cannot change the sound of an existing project.

`double_render` uses the same core, pads the stream with silence and discards the initial latency. Only samples in the written range count towards clipping diagnostics.
