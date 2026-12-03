# C.24 — DAW integration repair

## Confirmed cause of the missing automatic slices

The import path decoded the file into `SampleStorage`, initialized `SliceEngine` with a whole-sample slice, published that snapshot, and scheduled BPM, key, and transient analysis. The processor already had a worker path for the Conditional Conservative decision, but repository search found no caller for `requestConditionalAutoSlice()`. Analysis therefore completed without asking the planner for a plan; the engine correctly remained at its initial whole-sample slice.

The processor now watches the current sample's analysis stamp on its message-thread timer. It schedules planning once for the completed generation. The existing native planner and `AutoSliceSession` are retained. The session still checks sample identity, source generation, and slice revision, validates the plan, and applies the plan and playback snapshot together. A late result is rejected and leaves the current edits intact.

The UI reports distinct analysis/planning/ready/fallback/failure/stale states. A one-slice fallback is described as a fallback, not as successful multi-slicing. Failed planning or snapshot publication is surfaced instead of silently appearing as a ready kit.

## Control and audio paths

The UI-v2 per-slice Volume, Pan, Pitch, Attack, Decay, Sustain, and Release controls send typed commands with sample ID, slice ID, and revision. The native command updates the selected `SliceEngine` region. A new immutable playback snapshot then reaches `SlicePlaybackEngine`; `SliceVoice` applies volume, pan, pitch, and ADSR during MIDI playback. These per-slice controls are stored in the in-memory slice model; they are not individual host-automatable parameters.

The former UI-v2 production surface did not contain FX controls or an FX DSP chain. Four working, host-automatable APVTS parameters now drive a small master effect stage: Tone (one-pole low-pass), Drive (soft saturation), Echo (280 ms feedback delay), and Blend (dry/processed). Four built-in presets set those same parameters. APVTS state serialization preserves the values, and the UI reads authoritative parameter values back from the native snapshot. Processing is prepared before playback, preallocated, and has no file I/O or locks in `processBlock`.

## Basic and Advanced views

Basic is now the initial UI-v2 view. It shows sample and slice-preparation status, a compact playable-kit/MIDI-note overview, a built-in FX preset selector, and four Lithic macro dials. It hides the waveform and manual slice editor.

Advanced shows the same sample and current boundaries, the waveform, per-slice controls, and direct FX controls. Its revision-checked native editing commands support splitting a selected slice, merging across an adjacent boundary, entering a precise right-edge time, and dragging an internal shared boundary on the waveform. The mode switch is presentation state in React: it does not reload the sample, rebuild the Slice Plan, or clear Advanced edits.

## Verification run

- UI-v2 production build and TypeScript strict check: passed.
- UI bridge / interaction tests: 23 passed.
- Full Python Auto Slicing validation suite: 97 passed.
- CTest: 8/8 passed.
- Release macOS VST3 and Standalone builds: passed.
- VST3 bundle inspected: macOS arm64 Mach-O present; this is not a Windows artifact.
- No Windows Actions run or FL Studio test is claimed in this local repair report.

The following still requires a user DAW check: import representative loop and one-shot files; verify that the displayed status and actual MIDI slices agree; audition the four FX controls and presets; test host automation/state reload; move/split/merge a boundary in Advanced; switch modes and confirm the edit remains; confirm MIDI notes still trigger their displayed slices. This report does not close C.24.
