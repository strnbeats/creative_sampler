# FX-7.2.1 — Release Validation, Host State & Windows Artifact

## Scope and current state

This is a release-validation and stabilization pass for FX-7.2. It does not change the approved Basic Mode composition or add features. Work continued on local branch `fx7-release-candidate`, based on `9fd8c7bb3da95707d2a5f8a90d62698348bee1e2`. Existing C.24–C.26 and FX-1–FX-7 work was preserved. The working tree also contains earlier untracked C.12–C.19 documents, scripts, fixtures and local cache files; they are not part of this release commit and remain untouched.

The local release checks now pass, and a project-state restore defect was corrected. A current Windows artifact still requires a CI run on the committed FX-7.2.1 revision. FL Studio acceptance remains a user test.

## Findings and corrections

### Envelope and plug-in project state

Basic Envelope is represented by APVTS parameters `basic_env_attack`, `basic_env_decay`, `basic_env_sustain` and `basic_env_release`, with defaults `0, 0, 1, 0` (Gate). These are host-visible parameters, so host automation is supported by the parameter model. The actual host automation lane and saved-project round-trip still need verification in FL Studio.

A new processor-level test saves a plugin state containing nonzero ADSR values, restores it into another processor and checks all four values. It also checks the Gate defaults for a new project, toggles Basic → Advanced → Basic without losing Envelope settings, and restores a pre-Envelope state with all four ADSR parameter entries removed.

That test exposed a production restore bug. XML attributes produced by JUCE are strings, but the FX state reader accepted only native boolean and numeric `var` types. An FX node such as `enabled="1"` therefore caused the complete FX tree to be rejected before APVTS state could be restored. `FxEngineSchema` now reads the serialized `true`/`false` and `1`/`0` forms and strictly parses finite numeric strings. The new save/restore test passes. This parsing fix does not change FX parameter values, ranges or DSP.

### Note Off, FX tails and voice ownership

The playback suite verifies repeated Note On for the same key, same key on different MIDI channels, Note Off limited to the newest matching trigger, and a 17-note trigger sequence through the 16-slot voice pool. It checks that the oldest voice is stolen, the newest remains active, and Note Off for the stolen key does not release a surviving voice.

With Gate Envelope, Note Off makes the source voice silent immediately. Global Delay and Space continue to render already-fed tails. A second slice voice can start while the earlier tail continues. A separate existing FX runtime regression verifies that switching an active Delay to Initial removes the previous tail. The audio tests check finite PCM; they do not prove the absence of audible clicks in FL Studio.

### Layering and headroom

The deterministic offline polyphony fixture compares the rendered level at 1, 2, 4, 8 and 16 concurrent voices. The expected sum scales with voice count for a low-level source fixture, and the 16-voice peak remains below full scale. There is no automatic attenuation or limiter. This does not mean all inputs are guaranteed not to clip: aligned high-level voices can exceed full scale, so the project leaves headroom management to source levels and the host/master gain.

The existing voice-pool test measures the 16-voice, four-node stereo slice-FX workload at approximately **12.48% of realtime** in one local run (256 blocks × 64 frames at 48 kHz). It also observes **zero heap allocations** in the checked playback callback. This is a single machine/run result, not a minimum-spec CPU guarantee. Existing retirement and queue tests cover snapshot reclamation outside the callback.

### Slice Keyboard and Basic Mode

The current UI/bridge suite passes 29 tests, including the Slice Keyboard model’s real mapped notes and empty slots, production typed bridge contracts, external macro state, and Basic workspace controls. TypeScript strict checking and the production WebView bundle also pass.

No production Basic Mode screenshot is claimed. The available browser tab is explicitly a simulated visual prototype, and the open JUCE AudioPluginHost window displays the older UI 2.0 without a sample loaded. Neither is evidence of the current production WebView at plugin window size. A visual/interaction check in the actual Windows VST3 remains part of FL Studio acceptance.

## VST3 bundle and metadata

Fresh local macOS Release VST3 bundle:

`build/CreativeSampler_artefacts/Release/VST3/Creative Sampler.vst3`

Checked metadata file:

`build/CreativeSampler_artefacts/Release/VST3/Creative Sampler.vst3/Contents/Resources/moduleinfo.json`

The bundle contains `Contents/MacOS/Creative Sampler` (Mach-O 64-bit arm64) and `moduleinfo.json` (1,083 bytes). JUCE emits JSON5-compatible `moduleinfo.json`; the bundled Steinberg SDK explicitly documents this format. Its `ModuleInfoLib` parser passes on the freshly generated file. Therefore the prior strict RFC JSON parse failure was a parser mismatch, not malformed VST3 metadata.

`codesign --verify --deep --strict --verbose=2` returns exit 0 and reports the bundle valid on disk and satisfying its designated requirement. JUCE created/replaced this with an **ad-hoc** signature. This confirms local signature consistency, not vendor signing or Windows bundle validity. No standalone `moduleinfotool` executable or complete SDK VST3 binary validator was available in the local SDK tree. The metadata parser and signature check are reported separately and are not represented as a full VST3 validator result.

## Automated checks

| Check | Result |
|---|---|
| CMake configure (`BUILD_TESTING=ON`, local JUCE source) | Exit 0 |
| Release `Fx7PluginStateTests` and `CreativeSamplerTests` build | Exit 0 |
| Focused plugin state round-trip test | Exit 0 |
| Focused Slice Playback suite, including Gate + Delay/Space tails and 16-voice steal | Exit 0 |
| Full CTest | Exit 0; **15/15** |
| Python validation suite | Exit 0; **97/97** |
| TypeScript strict (`npm run typecheck:v2`) | Exit 0 |
| UI/bridge tests (`node --test src-v2/tests/*.test.mjs`) | Exit 0; **29/29** |
| Production WebView build (`npm run build:v2`) | Exit 0 |
| Release macOS VST3 build | Exit 0 |
| Release macOS Standalone build | Exit 0 |
| 16-voice, four-node FX callback allocation counter | **0 allocations** in tested callback |
| Local FX-4 CPU measurement | **12.48% realtime**, single local measurement |
| Steinberg VST3 SDK `ModuleInfoLib` parse of fresh metadata | Exit 0 |
| macOS ad-hoc bundle signature verify | Exit 0 |
| `git diff --check` | Exit 0 before final documentation changes; rerun before commit |

An intermediate run of the extended voice-steal test failed because the fixture used simultaneous sample offsets and slices short enough for earlier voices to finish; this was a test-fixture issue. The fixture was corrected to advance the audio frame between triggers and use longer, low-level slices. The focused playback suite and final full CTest then passed.

## Windows RC and artifact

The existing `.github/workflows/windows-build.yml` supports `workflow_dispatch`; the intended Windows run must target the pushed `fx7-release-candidate` commit. The current local source has not yet been pushed in this report. Windows x64 VST3/Standalone, Windows tests/CTest, bundle validation, artifact upload, and artifact SHA-256 are therefore **not yet confirmed**. No prior Windows artifact is substituted for this revision.

After the current revision is committed and pushed, the existing workflow should be dispatched on that branch. The artifact is acceptable only if its run SHA matches that commit and the archive contains a non-empty `Contents/x86_64-win/Creative Sampler.vst3` binary plus `Contents/Resources/moduleinfo.json`.

## Manual acceptance still required

After obtaining the current Windows artifact, install it in FL Studio and verify:

- Basic/Advanced switching while loading and playing a sample, without moving or merging the two Slice Plans.
- Basic automatic chops, Slice Keyboard note mapping/highlighting and computer-key/MIDI playback.
- MacroDial, preset selector and Envelope panel at the actual plugin window size and scaling.
- ADSR host automation, project save/close/reopen, Gate defaults and old-project migration.
- Repeated same-note Note On/Off, MIDI channel isolation, voice stealing and transport stop.
- Delay and Space tails after Note Off; tail clearing on Initial; no audible clicks or stuck voices.
- Layering and headroom/clipping with representative user material.

**Automated:** passed locally as listed above.
**Host smoke test of this revision:** not tested. The visible AudioPluginHost window was an older UI build with no sample loaded.
**FL Studio manual acceptance:** waiting for the user after a verified current Windows artifact is available.

FX-7 and C.24 remain open until the user tests the current Windows VST3 in FL Studio.
