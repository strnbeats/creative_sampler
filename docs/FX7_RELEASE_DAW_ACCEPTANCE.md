# FX-7 — Release / DAW Acceptance

## Scope and acceptance map

FX-7 is an acceptance pass, not an FX redesign. It checks release packaging, the FX-5/FX-6 path, playback regressions, and real-host behavior separately.

| Acceptance area | Available automatic evidence | Current result | Manual host gate |
|---|---|---|---|
| Ten factory presets and 60 macro mappings | `FxFactoryPresetTests`, `FxEngineSchemaTests` | Passed in CTest | Confirm browser and sound in FL Studio |
| Macro values affect DSP; preset transitions and callback safety | `FxChainRuntimeTests`, `FxVoicePoolTests` | Passed in CTest; tests cover runtime output and allocation hooks | Confirm automation and audible transitions in host |
| State format, legacy IDs and migration | Factory state/schema tests | Automated schema/round-trip coverage passed | Save project, close DAW, reopen, confirm state and legacy session |
| Basic/Advanced slice isolation and playback | `WorkspaceSliceStateTests`, playback tests in `CreativeSamplerTests` | Passed in CTest | Check user-facing behavior and MIDI in FL Studio |
| Production MacroDial and preset browser bridge | Web UI tests and strict TypeScript build | 27/27 tests; strict check passed | Verify loaded JUCE WebView, accessibility and host automation |
| macOS Release VST3 and Standalone | Current local Release build | Passed, exit 0 | This is not a Windows artifact and does not close FL Studio acceptance |
| Windows x64 Release VST3/Standalone and published artifact | Windows Actions run #32 on `9c310df3d4041ee7d0cdc0bcf35eba8768f114b2` | **Passed**; artifact published and its pre-upload bundle checks passed | Install this artifact and complete the FL Studio manual checks below |
| Real VST3 host / FL Studio | No compatible host was available in this pass | **Not tested** | Waiting for the user's FL Studio run |

## Working copy and release identity

At this pass, branch `main` and `origin/main` both point to `5fd6646f05c0840377e67b7c53f9e99e934ecba4`. The current FX-1…FX-6 and C.24–C.26 implementation is present as a large set of unstaged and untracked working-tree changes; the staged diff is empty. The checked-in revision therefore does not represent the current source.

The local macOS Release build completed for `CreativeSamplerTests`, `CreativeSampler_VST3`, and `CreativeSampler_Standalone` (exit 0). The VST3 bundle is at:

`build/CreativeSampler_artefacts/Release/VST3/Creative Sampler.vst3`

Its executable is a Mach-O 64-bit arm64 bundle and `moduleinfo.json` is present. `otool -L` showed only system Apple frameworks and libc++ as linked runtime libraries. This confirms the local macOS bundle's basic structure and dependencies; it does not validate Windows packaging or host loading. The Windows workflow checks x64 binary and metadata and uploads `CreativeSampler-Windows-x64-VST3`, but it cannot build these unstaged changes. Running the workflow against `5fd6646` would test stale source, so no such run or artifact is represented as current.

The Standalone application is at `build/CreativeSampler_artefacts/Release/Standalone/Creative Sampler.app`; its executable is Mach-O 64-bit arm64 and its linked libraries are system frameworks plus system C/C++ runtimes.

No commit, push, or Windows CI run was made. This preserves the user's prior work and avoids publishing an incomplete or stale revision. A current Windows artifact requires a later, explicitly authorized coherent CI revision containing the required current source files, followed by a successful run of the existing workflow.

## Automated checks run in this pass

| Check | Result |
|---|---|
| Release `CreativeSamplerTests`, VST3, Standalone build | Exit 0 |
| Full CTest | Exit 0; 13/13 passed |
| Python validation suite | Exit 0; 97/97 passed |
| Web UI TypeScript strict check (`typecheck:v2`) | Exit 0 |
| Production WebView build (`build:v2`) | Exit 0 |
| Production UI/bridge tests | Exit 0; 27/27 passed |
| `git diff --check` | Exit 0 before this report; rerun after final edits |

These are automated build/model/runtime checks. They do not prove that the VST3 loads in FL Studio, that a host automation lane updates the MacroDials, or that factory presets sound musically correct.

## FX-4 constraints carried into acceptance

- TapeSat is global-only because its measured latency is 15 PCM frames.
- Delay, Space, and GranularTexture are not available in per-slice execution.
- Slice voice-pool preparation currently uses the control thread; any future user-facing preparation path must move expensive work to a worker and recheck revisions.
- CPU profiling on minimum-supported hardware is not confirmed. Existing local measurements and allocation hooks are bounded evidence for their tested machine/scenarios only.
- Macro target smoothers vary by parameter (roughly 5–20 ms); a uniform 10 ms response has not been verified.

## FL Studio Windows validation kit

The existing C.24 kit is reused; this does not ask for repeated musical review. Kit directory:

`tests/fixtures/auto_slicing/results/corpus-curation/c24-daw-kit/`

It includes `C24-DAW-kit.zip`, a manifest, a checklist, and four WAVs with recorded SHA-256 fingerprints, frame geometry, and saved plan boundaries:

- `wav/dru-04.wav` — multi-slice baseline control; baseline and conditional plans have identical boundaries.
- `wav/mel-03.wav` — one-slice Transient baseline versus the saved seven-slice Conditional plan; useful for checking the atomic transition and visible slice state.
- `wav/voc-01.wav` — saved multi-slice case, including the known near-silent fragment issue.
- `wav/water-bowl-12b.wav` — one-shot control; both saved plans remain one slice.

The manifest is the source of truth for fingerprints, frames and boundaries. Do not regenerate plans or use these files as a new listening study.

### Install and record setup

1. Download [`CreativeSampler-Windows-x64-VST3` from Actions run #32](https://github.com/strnbeats/creative_sampler/actions/runs/47297684500/artifacts/15823452538), built from commit `9c310df3d4041ee7d0cdc0bcf35eba8768f114b2`. The workflow validated the VST3 bundle, including a non-empty Windows x64 binary and `moduleinfo.json`, before upload. GitHub reports SHA-256 `c306855c7460caa3a8af95afce3e1ba04794833e26e682b3c6617d6c4911c637` and size 4,408,328 bytes. Do not use an older artifact from a different run.
2. Close FL Studio. Move the old `Creative Sampler.vst3` out of `C:\Program Files\Common Files\VST3\` as a backup, then copy the new bundle there.
3. Open FL Studio's Plugin Manager, rescan VST3 plugins, and create a new project. Record FL Studio version, Windows version, audio device, sample rate, buffer size, artifact run/revision, and test project path.
4. Copy the four WAVs from the kit's `wav` folder to a working test folder. Keep the originals unchanged.

For every row below record **Pass / Fail / Not tested**, the observed result, comment, and a screenshot/log path. Capture before/after screenshots for preset state, Basic/Advanced boundaries and MIDI assignment. Save the FL Studio project before closing it.

### Basic, slicing, and MIDI

| ID | Action | Expected result / pass condition | Failure evidence to save |
|---|---|---|---|
| B1 | Load `mel-03.wav`; wait for analysis | Basic reports completion and displays the saved current Basic slice set; no editor waveform or boundary handles appear in Basic | Status screenshot, plugin/host log |
| B2 | Play the sample and trigger first, middle, and last assigned slices by MIDI | Each note plays the corresponding current slice once; no stuck voice, duplicate trigger, or wrong boundary | Piano roll screenshot and short recording if wrong |
| B3 | Select each of the ten effect presets in turn | Browser and accepted preset name update; exactly six macro controls show the active preset's labels and mappings | Screenshot of each selection or a screen recording |
| B4 | Move each macro, then automate one macro from a host automation clip | Displayed native-accepted value follows the edit/automation and the sound changes; no stale value after preset change | Automation lane, macro display, and short audio capture |
| B5 | Save project, close FL Studio, reopen it | Selected factory preset and six macro values restore; Basic plan remains intact | Before/after project and screenshots |
| B6 | Switch Basic → Advanced → Basic | Advanced begins with its independent one-whole-sample plan and allows manual boundary edits; returning to Basic preserves its auto plan and FX state | Screenshots of both plans before and after |
| B7 | Play the first, middle and last occupied Slice Keyboard slots with mouse, computer keys and MIDI; also try an empty slot | Only notes present in the Basic plan trigger their actual mapped slices; active highlight follows mouse/computer/MIDI playback; empty slots stay silent | MIDI notes, slice plan, screen capture and short recording on mismatch |
| B8 | Hold a Basic note, then release it; repeat with nonzero Attack/Decay/Sustain/Release and with the same MIDI note triggered twice | Default Gate starts immediately and stops the matching note at Note Off; configured envelope changes only that voice; repeated note release does not release the older trigger | Envelope values, MIDI event sequence, screen capture and audio capture |
| B9 | Open Envelope, change all four controls, save project, close and reopen; use Reset to Gate | Values restore from host state and Reset returns to 0 ms / 0 ms / 100% / 0 ms | Before/after values and project file |
| B10 | Select each of the ten effect presets, then select `Initial`; repeat Initial and switch back to an effect preset | Initial displays true dry bypass, disables factory macros, removes old FX tails after the transition and persists across project reopen; existing preset IDs/names remain unchanged | Preset names, state before/after, short audio capture if wet tail remains |
| B11 | Set a mapped intensity control to zero (including Delay Feedback and any mapped Mix), then raise it again | Zero mapped wet/feedback intensity is exactly neutral for that mapping; increasing the control restores the effect; this does not imply the whole FX chain is bypassed | Macro label/value, preset, audio captures and parameter state |
| B12 | Trigger two to sixteen overlapping slices with equal and different velocities and pan, then test repeated-note voice stealing | Each voice retains its own velocity/pan/envelope; summing does not attenuate existing voices; peak remains clean at the selected working levels and no stuck voices occur | MIDI clip, gain/pan settings, peak meter and audio capture |

### Conditional plan application and Advanced protection

The C.24 checklist describes the existing internal C++ request path for selecting the saved Conditional plan; it is not a new UI control. Use the supported test/debug request prepared for the current build, record its request/revision IDs, and do not manually drag a file into an unsupported console.

| ID | Action | Expected result / pass condition | Failure evidence to save |
|---|---|---|---|
| A1 | With `mel-03.wav`, record Baseline, then request the saved Conditional plan | The plan switches atomically from 1 to 7 slices; waveform, list and MIDI use the same revision, with no partial intermediate set | Before/after screenshot and request/revision log |
| A2 | Play several slices and a MIDI pattern, then return to Baseline and reapply Conditional | Audio follows the currently published complete plan each time | MIDI pattern, screenshots and short recording for mismatch |
| A3 | Start a background Conditional request; before completion manually move an Advanced boundary | A late result is rejected as stale and does not overwrite the user's edit | Revision/request IDs and before/after boundary screenshot |
| A4 | Repeat A3 but import another sample before the result arrives | Old-sample result is rejected and cannot change the new sample | Sample identity plus request/revision log |
| A5 | Start two requests quickly and let the older result complete last | Only the latest valid request may apply | Both IDs/revisions and final plan screenshot |

### Stability and logs

| ID | Action | Expected result / pass condition | Failure evidence to save |
|---|---|---|---|
| S1 | Repeat Basic playback, Play/Stop, preset switches, and plan changes with `dru-04.wav`, `voc-01.wav`, and `water-bowl-12b.wav` | No hang, partial plan, unexpected playback cut/artifact, or new plug-in/DAW error; Water Bowl remains one slice | Exact steps, FL/plugin logs, screen recording and short capture for audible artifact |
| S2 | Close and reopen the saved project once more | No crash; preset, macro, slices and MIDI behavior remain consistent | Project file and log excerpt |
| S3 | While a note is active, switch Basic → Advanced → Basic repeatedly | Active playback remains safe, new notes use the newly active workspace's snapshot, both plans remain independent, and no UI error appears | Mode screenshots, MIDI event log/recording and plugin logs |

Do not treat a screen appearance alone as sound-quality approval. This acceptance run checks implementation and integration; it does not replace a broader preset listening evaluation.

## Current acceptance status

- **Automated:** See the dated FX-7.2.1 release validation report for the latest local results. The earlier FX-7 run counts below are historical and are superseded by that report.
- **Host smoke test:** Not tested in this FX-7 pass. No compatible host application was present in the searched local application locations. The prior AudioPluginHost check reported no sample loaded and is not evidence of this release's sound path.
- **FL Studio manual acceptance:** Current Windows artifact is available; waiting for the user's FL Studio run.
- **FX-7:** Incomplete. The current Windows build and artifact are available; actual VST3 host checks, automation/state recall, MIDI and manual Basic/Advanced acceptance remain open. C.24 also remains open until the user confirms the current VST3 in FL Studio.

## FX-7.2 feedback acceptance additions

The current local FX-7.2 source includes the Basic/Advanced revision-domain fix, additive voice mixing, per-trigger MIDI Note Off, the `Initial` true bypass, zero endpoints for mapped mix/feedback intensity controls, Slice Keyboard, and the Basic Gate Envelope. Local macOS Release targets, 13/13 CTest, 29/29 UI tests, TypeScript strict check and production WebView build passed. The local diff has not been published, so there is no Windows artifact containing these changes. The rows B7–B12 and S3 above are **Waiting for user** and must be run only with a Windows artifact built from the eventual FX-7.2 revision. Do not mark the earlier RC or macOS build as having passed these DAW checks.

The rebuilt local macOS VST3 bundle contains an arm64 executable and generated `moduleinfo.json`. The bundled Steinberg SDK documents this file as JSON5-compatible, and its `ModuleInfoLib` parser accepts the fresh metadata. The earlier strict RFC JSON parse failure was a parser mismatch. `codesign --verify --deep --strict` also passes for the local ad-hoc signature. These checks are not a full VST3 binary validator and do not validate the Windows bundle; see the FX-7.2.1 report for exact paths and results.

Specific observations to record during that run:

- Confirm whether phase-aligned layering clips at the chosen output level; the engine now sums voices without automatic per-voice attenuation.
- Confirm that a Basic envelope Note Off stops its source voice while global Delay/Space tails continue. Offline coverage now verifies this combined source-voice/global-tail path; real host behavior still needs confirmation.
- Verify envelope parameter save/restore and host automation in a real project session.

## FX-7.2.1 Windows Release Candidate update

Run [#32](https://github.com/strnbeats/creative_sampler/actions/runs/47297684500) succeeded on `fx7-release-candidate` at commit `9c310df3d4041ee7d0cdc0bcf35eba8768f114b2`. Windows x64 VST3 and Standalone builds completed, `CreativeSamplerTests` built, CTest passed 15/15, bundle validation passed, and the `CreativeSampler-Windows-x64-VST3` artifact was uploaded. See [FX-7.2.1 Release Validation](FX7_2_1_RELEASE_VALIDATION.md) for all checks, artifact digest and remaining FL Studio acceptance steps.

The artifact's Actions page reports SHA-256 `c306855c7460caa3a8af95afce3e1ba04794833e26e682b3c6617d6c4911c637` and size 4,408,328 bytes. Browser download was attempted but timed out; the Windows workflow itself verified the x64 PE binary and `moduleinfo.json` before upload. This is build/package acceptance evidence, not a local extraction check or host smoke test. The user still needs to install and exercise it in FL Studio.
