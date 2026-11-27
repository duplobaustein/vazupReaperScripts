# Phase Remodulator (VST3)

JUCE 8 + Signalsmith Stretch. Private-use build (JUCE is AGPL/commercial; do not distribute binaries without complying).

## Windows build
1. Install Visual Studio 2022 (Desktop C++) and CMake.
2. `cmake -S . -B build` then `cmake --build build --config Release --target PhaseRemodulator_VST3`
3. Copy `build/PhaseRemodulator_artefacts/Release/VST3/PhaseRemodulator.vst3` to `C:\Program Files\Common Files\VST3`.

Or push to GitHub: the Actions workflow builds Windows/macOS/Linux and uploads the VST3 as an artifact.

## Tests
`PhaseRemodulatorTests` (68 headless checks); `--perf` for a CPU benchmark; `--snapshot out.png` renders the UI.

## Presets
Preset bar in the header strip. User presets are plain files in `Documents\PhaseRemodulator\Presets` (`*.vdpreset`); the engine/latency mode is not part of a preset.

## Phase Gap, mono check, undo
- **PHASE GAP** (knob in the Humanize panel, 0 = OFF .. 25 ms): after drift and humanize, all active voices (not the dry signal) are
  pushed apart until every pair is at least this many ms from each other, with the smallest possible change to the wanted delays.
  The visualizer shows the final positions. With many voices and a big gap the delays may exceed 200 ms (12 voices x 25 ms = 300 ms).
- **MONO CHECK** (header, right): level change when the output is folded to mono. 0 dB = fully mono compatible, about -3 dB = unrelated
  left/right content, much lower = phase cancellation.
- **UNDO / REDO** (header, or Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z): every finished user action (drag, wheel, typed value, group button, preset load) is one step.
  Host automation never enters the history.

## Pitch engines (button in the right column)
HQ (orange): Signalsmith, 120 ms. LOW (cyan): Signalsmith, 60 ms. SHIFTER (green): precise splice shifter, ~18 ms, exact pitch for small detunes, very low CPU.

## Notes
Latency: HQ 120 ms engine, Low 60 ms (+3 ms LFO reserve), reported to the host; dry is delayed to match.

## Third-party

- JUCE 8 (AGPLv3/commercial), Signalsmith Stretch (MIT)
- Effects: 78 Airwindows effects (MIT, (c) Chris Johnson / Airwindows), taken from the airwin2rack "consolidated" port (MIT, (c) Paul Walker and contributors) - `Source/Airwindows/`, licences in `Source/Airwindows/LICENSE-airwindows.txt` and `LICENSE-airwin2rack.md`
- Title font: Antonio Bold (SIL Open Font License 1.1) - `Resources/Antonio-Bold.ttf`, licence in `Resources/Antonio-OFL.txt`

## FX slots (EFFECTS view)
Three slots left of the EQ, each with an effect menu (8 categories), INSERT / SEND, up to nine effect knobs and DRY/WET (INSERT) or LEVEL (SEND).
INSERT: the signal passing through is cross-faded between dry and effect and continues to the next slot. SEND: the signal passes untouched, the effect (100 % wet) is added at its level.
The result goes into the EQ. The effects' own dry/wet knobs are hidden and kept at 100 %. Spiral, GuitarConditioner and VerbSevens have no controls. Airwindows effects report no latency.
Shortcuts: Alt + any voice control (or voice switch) = linked for all active voices, Shift + drag / wheel = fine control.
Latency: when an effect is chosen it is measured (noise through a fresh instance, best correlation lag, 0..256 samples; only for the in-place categories Dynamics, EQ, Saturation, Lo-Fi, Stereo - Modulation, Delay and Reverb count as 0). The plugin reports engine + effect latencies to the host, and the dry / passing signal waits the same time inside the slot so INSERT cross-fades and SENDs stay aligned.
