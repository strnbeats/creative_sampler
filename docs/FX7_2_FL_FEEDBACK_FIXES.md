# FX-7.2 — FL Studio Feedback Fixes, Basic Mode Redesign & Envelope

## Scope and source state

This pass continues the local `fx7-release-candidate` tree at `9fd8c7bb3da95707d2a5f8a90d62698348bee1e2`. The branch was tracking `origin/fx7-release-candidate` at the start of the pass. There were already extensive uncommitted C.12–C.26 and FX-1–FX-7 files, including untracked historical validation documents, fixtures and scripts. They were preserved. No commit, push, cleanup, Windows CI run or FL Studio test was performed. The network lookup of the remote head was unavailable in this environment, so remote freshness beyond the local tracking ref is unconfirmed.

## Findings and changes

### Basic / Advanced switch

The failure was in playback snapshot revision rejection. Basic and Advanced maintain independent revision counters, but `SlicePlaybackEngine::publishSnapshot` compared them as if they shared one counter. After Basic had advanced its counter, a valid Advanced snapshot with its own lower revision could be rejected as stale.

Snapshots now carry a revision domain (`shared`, `basic` or `advanced`). Stale-revision checks are scoped to that domain, and the domain is checked again when a pending snapshot is installed. `PluginProcessor` publishes snapshots with the active workspace's domain; Auto Slice results publish into Basic. Switching workspaces selects the already independent Slice Engine and publishes its snapshot. The new playback regression exercises Basic → Advanced → Basic at independent revision values and confirms that note mapping changes with the selected plan. CTest also retains the existing workspace plan isolation tests.

The Basic workspace still receives its automatically prepared plan; Advanced's plan remains separately owned and initialized as the whole sample on sample binding. No slice plan or manual boundary is copied across modes. Cases requiring a live host (sample import timing, incomplete asynchronous analysis and UI error presentation) still need DAW confirmation.

### Layering and MIDI voice ownership

The mixer had divided the sum by the number of active voices plus the optional base sample. That made a voice quieter as additional voices were layered. The per-layer attenuation was removed: active voices now sum at their own velocity, slice gain and pan. Mono output is the average of the rendered stereo pair. There is intentionally no automatic per-voice gain reduction. Sixteen-voice tests verify finite output and levels for their bounded fixture signals; they do not prove that every full-scale, phase-aligned 16-voice sum remains below 0 dBFS. The host/master headroom and clipping behavior need testing with representative levels in FL Studio.

Each triggered MIDI note now has a channel and trigger ID. Note Off releases the newest matching trigger on that channel, including all regions created by that one trigger, rather than releasing every repeated instance of the same key. UI audition uses a bounded 64-event queue, and the UI receives active note numbers derived from rendered voice state for key highlighting. The queue is fixed-capacity; a full queue rejects the new event rather than allocating or blocking.

### Initial and zero-valued intensity controls

`Initial` is appended as an eleventh factory choice, preserving the existing ten preset order and IDs and the APVTS IDs. It resolves to an empty FX chain, disables the six factory dials, round-trips through factory state, and renders exactly dry in the preset test. A runtime test first confirms a real Delay tail, then replaces that chain with Initial and confirms that the outgoing tail is no longer rendered after the transition. `legacy-basic` remains choice zero and is not changed.

The mapping audit found nonzero minima on user-facing intensity targets. Space/Filter/Delay mix and Delay feedback targets that are controlled by an intensity macro now reach exactly zero at macro zero. A factory mapping regression checks these endpoints. Zero feedback can still permit the already-written initial delay tap; zero macro on an unrelated control does not globally turn off every effect. `Initial` is the explicit whole-engine bypass. Macro-zero states are not claimed to be equivalent to Initial.

### Basic Slice Keyboard, MacroDial and Envelope

The former `Playable Kit` information card is replaced by a horizontal Slice Keyboard built from the current Basic Slice Plan's real MIDI-note assignments. Empty notes are disabled, duplicate note assignments are summarized, computer keys A/W/S/E/D/F/T/G/H/Y/U/J map to the existing C4–B4 range, and mouse/keyboard auditions use the native bounded note queue. Playback highlighting follows active voice notes, including MIDI-triggered notes. The FX preset browser remains at the top and includes Initial; the existing six Organic MacroDials remain the principal center area. The Basic layout keeps the waveform editor out of this workspace.

Basic receives an independent, host-parameter-backed voice envelope with Gate defaults: Attack 0 ms, Decay 0 ms, Sustain 100%, Release 0 ms. An optional panel exposes these four values and Reset to Gate. The Basic envelope is copied into its immutable playback snapshot; Advanced continues to use the Advanced slice's own envelope. A zero-release Basic Gate skips the existing automatic slice-end safety fade so a held note is not faded before Note Off. FX is processed after voice summing in the plug-in callback, so the envelope applies to source voices before global FX; continued tail behavior is covered in the FX runtime test only for the Initial transition, not yet as an explicit Note Off + Delay tail integration test.

The UI bridge updates APVTS parameters through native code and snapshots report authoritative envelope values. The APVTS state mechanism persists these new parameters. Automated checks cover bridge command construction, keyboard slot model and Basic gate voice behavior; a dedicated plug-in state save/restore test for the new envelope parameters and an in-host automation round-trip remain outstanding.

## Automated verification in this pass

| Check | Result |
|---|---|
| Release build: `CreativeSamplerTests`, VST3, Standalone | Exit 0 |
| Focused factory preset tests (Initial, macro endpoints and render) | Exit 0 |
| Focused FX chain runtime tests (including Delay → Initial tail transition) | Exit 0 |
| Focused Slice Playback tests (workspace switch, layering, gate, repeated Note Off and retirement backpressure) | Exit 0 |
| Full CTest | Exit 0; 13/13 |
| TypeScript strict check (`npm run typecheck:v2`) | Exit 0 |
| UI/bridge tests (`node --test src-v2/tests/*.test.mjs`) | Exit 0; 29/29 |
| Production WebView build (`npm run build:v2`) | Exit 0 |
| `git diff --check` | Exit 0 after implementation and documentation edits |
| Python validation suite | Not run; Auto Slicing and its Python validation files were not edited in this pass |
| Windows x64 build / Actions artifact | Not run; FX-7.2 remains uncommitted and an Actions run on the old RC would not test these changes |
| FL Studio / DAW acceptance | Not tested; requires the user to install a Windows artifact containing this revision |

The macOS VST3 packaging step printed JUCE's code-signature/resource warning and replaced the signature with an ad-hoc signature; the VST3 target completed successfully. The bundle contains an arm64 Mach-O executable and `moduleinfo.json`, but an independent strict JSON parse of that generated metadata failed on trailing commas. No VST3 validator executable was found locally, so metadata compliance is **not confirmed**. Standalone also completed successfully. A local macOS build is not Windows packaging verification or a DAW smoke test.

## Remaining acceptance work

- Build and publish a new Windows x64 RC containing this exact FX-7.2 source; the existing RC/artifact does not include these uncommitted changes.
- Validate JUCE-generated `moduleinfo.json` with the VST3 SDK's validator or confirm that JUCE's trailing-comma format is accepted by the target hosts; strict JSON parsing failed locally.
- In FL Studio, verify the workspace switch while importing and while voices are active, Basic/Advanced plan independence, key mapping and active-note feedback, gate/envelope behavior, FX tails after Note Off, Initial tail clearing, host automation, project save/restore, repeated-note release, and layered headroom/clipping.
- Confirm the Basic layout in the actual plug-in WebView size and test mouse/keyboard operation at the FL Studio scaling setting.
- Run Python validation if the eventual release revision changes any Auto Slicing files; no claim is made here that the previously reported Python suite was rerun.

FX-7 and C.24 remain open until a current Windows VST3 is tested by the user in FL Studio.

## FX-7.2.1 release validation addendum

The follow-up validation found and fixed an actual project-state restore defect. JUCE writes FX node `enabled`, `mix` and numeric parameter properties into XML attributes; on restore, those attributes arrive as strings. The FX schema reader accepted only native `bool` and numeric `var` values, so it rejected the FX tree and caused APVTS state replacement—including the new Envelope ADSR values—to be skipped. The reader now accepts strict `true`/`false` and `1`/`0` booleans and fully parsed finite numeric strings. A dedicated processor state test now covers Gate defaults, nonzero ADSR round-trip, workspace switching, and a pre-Envelope state with the ADSR parameters removed. The test passes.

The Slice Playback suite now additionally covers Note Off after repeated notes, channel isolation, a full 16-slot voice-steal sequence, Gate Note Off with continuing global Delay and Space tails, and four-voice layering. The source voice is verified silent after Note Off while the wet global effect continues. Existing FX runtime tests verify that changing an active Delay chain to Initial removes its outgoing tail. These are offline tests; they are not DAW acceptance.

VST3 metadata was rechecked against the bundled Steinberg VST3 SDK. The SDK states that `moduleinfo.json` uses JSON5-compatible syntax, and the SDK `ModuleInfoLib` parser accepts the freshly generated file. The earlier strict RFC JSON failure was a false positive, not evidence of malformed VST3 metadata. The current macOS bundle also passes `codesign --verify --deep --strict`; it is ad-hoc signed, not vendor-signed. No standalone `moduleinfotool`/binary VST3 validator was present, so this is metadata parsing and bundle-signature verification, not a complete platform-independent VST3 validator.

For fresh check results, Windows RC/artifact status, and remaining manual FL Studio checks, see [FX-7.2.1 Release Validation](FX7_2_1_RELEASE_VALIDATION.md).
