# State Persistence Fixes & Performance UX Redesign

## Scope and baseline

This change continues the state-persistence and drag-and-drop implementation on `codex/persistence-performance-fixes`. The pre-existing C.12–C.19 untracked documents, fixtures, and scripts were left untouched and are excluded from this change. FX DSP modules, Auto Slicing thresholds, and Basic/Advanced plan ownership were not changed.

## Findings and fixes

### Factory preset recall

The saved factory ID and chain were serialized separately from the APVTS `fx_preset` choice. The state writer and restore path overrode APVTS's `value` with `convertTo0to1(choiceIndex)`, but JUCE serializes that choice as its denormalised index. On restore, values could therefore become a different selection (and the final `Initial` index was especially vulnerable). Serialization now writes the actual choice index in both directions. Runtime reads continue to use APVTS's denormalised raw choice value; the shared helper makes that interpretation explicit in host preparation, polling, and UI status reporting.

The persistence regression constructs state for every registered factory ID, including `Initial`, assigns six distinct macro values, restores it, and saves it again. It checks the restored factory ID/name, macro values, and chain node count. The existing factory-state reader still validates the separate legacy mirror; old APVTS IDs and the `legacy-basic-v0` path are unchanged.

Factory DSP parameters are represented by the saved chain plus the six serialized macro values and stable mappings. Runtime values are reconstructed from those values when the snapshot is prepared; they are not duplicated into a second competing parameter store.

### Zero-macro output

Factory snapshots now detect the all-zero macro state and return the input bit-for-bit. During that state, each module receives silence and its output is discarded, allowing delay, space, modulation, stutter, and granular state to drain without buffer allocation, locks, or large buffer clears in the callback. This is separate from selecting `Initial`, which remains an empty factory chain.

Offline runtime tests cover all eleven registered factory definitions at 44.1, 48, and 96 kHz, mono and stereo, exact dry output, and active-to-zero tail suppression. The test measures runtime output; it does not assert that every DSP module's internal history reaches mathematical zero within a fixed number of frames. A future transition back to nonzero macros may therefore expose whatever natural decay remains in a long-tail module.

### Basic Slice Keyboard and repeated imports

The former equal-width key row is now a horizontal performance rail of larger, layered Slice Pads with individually varied contours, warm materials, copper edge detail, a playing glow, and darker unavailable slots. It remains driven by the current Basic Slice Plan and real MIDI note assignments. The computer-key and MIDI mapping policies are unchanged; playback state drives the active highlight. `data-midi-note`, `data-slice-id`, and `aria-pressed` expose the same live mapping to UI automation and assistive technology.

The slice ID allocator previously continued increasing when `SliceEngine::setSample` bound a different sample. Because the default MIDI note is derived from the ID, repeated imports could shift notes even though the plan had been cleared. Binding a new sample now starts a fresh deterministic ID sequence; the sample identity still distinguishes snapshots. Slice Engine and workspace tests exercise multi-slice sample A → B → C replacement and verify the clean C4/C#4 mapping in both workspaces.

The asynchronous importer already uses request generations and drops stale decode results. That mechanism was retained. A rapid real-world A → B → C drag sequence and preservation after a failed drop still require host-level confirmation.

### Advanced boundary drag layout

When a boundary moved far enough to create a narrow slice, the waveform conditionally displayed the slice index. Its auto-fit grid had a 25 px minimum column and could contribute a large min-content width to the Advanced workspace. The parent then reflowed while the handle was being dragged. The index now uses a bounded 14-column grid with shrinkable tracks, and the workspace explicitly permits shrinking via `min-width: 0`. This fixes the identified intrinsic-width path without clipping the page or assigning a fixed page width.

No automated browser drag/resize run was available in this pass. Edge drags, dense plans, window resizing, and Basic/Advanced reopen behavior remain in the DAW checklist.

## Verification

| Check | Result |
|---|---|
| `CreativeSamplerTests` and `Fx7PluginStateTests` Release targets | Exit 0 |
| Focused FX chain runtime test | Exit 0; all presets dry across tested rates/layouts |
| Full CTest | Exit 0; 15/15 |
| Python Auto Slicing suite | Exit 0; 97 tests |
| TypeScript strict (`npm run typecheck:v2`) | Exit 0 |
| UI/bridge tests | Exit 0; 29/29 |
| Production WebView build (`npm run build:v2`) | Exit 0 |
| Release VST3 and Standalone build | Exit 0 |
| `git diff --check` | Exit 0 after final implementation and documentation edits |
| Windows x64 Actions / artifact | Pending release commit and workflow dispatch |
| FL Studio acceptance | Not tested; awaiting user installation and review |

The macOS VST3 build printed JUCE's ad-hoc signing/resource message and regenerated `moduleinfo.json`; the target completed successfully. This build output alone is not Windows packaging validation or host acceptance.

## Files changed

The code change is limited to preset-choice interpretation, zero-macro output routing, fresh-sample slice ID allocation, their C++ tests, and Basic/Advanced layout and keyboard presentation. No C.12–C.19 user material is staged by this task.

## DAW acceptance remains open

Use the updated [State Persistence & Drag-and-Drop DAW Checklist](STATE_PERSISTENCE_DRAG_DROP_DAW_CHECKLIST.md) with the new Windows artifact. Check each item in FL Studio and record the plugin SHA-256. FX-7 and C.24 remain open pending the user's DAW confirmation.
