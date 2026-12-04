# State Persistence & Drag-and-Drop DAW Checklist

Status: manual FL Studio acceptance not yet run. Windows CI run [#33](https://github.com/strnbeats/creative_sampler/actions/runs/47318342194) passed on commit `1fb6e77ba56b371d85335389af624a5517beb49e`; the authenticated Actions page hosts the current 4.22 MB artifact [CreativeSampler-Windows-x64-VST3](https://github.com/strnbeats/creative_sampler/actions/runs/47318342194/artifacts/15832408230) (GitHub digest `sha256:6b4b6086eeeef2576e0c6da2ca7114078229864444b2213b3953eb4168e03e8d`). CI bundle validation passed. Do not mark the checklist complete until the user runs the DAW checks below.

## Save and restore

1. Install the current VST3 artifact and open it in a new FL Studio project.
2. Load a representative WAV and wait for Basic analysis/slicing to finish.
3. In Basic, choose a factory preset, change several macros, and set non-default Attack, Decay, Sustain and Release values.
4. Open Advanced and create or move several manual slice boundaries. Keep the two plans visibly different.
5. Change the MIDI notes for some slices in both workspaces if the current UI permits it.
6. Save the project, close FL Studio completely, then reopen the project.
7. Confirm the sample, selected workspace, Basic plan, Advanced manual plan, MIDI notes, FX preset, macro values and Envelope values are restored.
8. Switch Basic ↔ Advanced repeatedly. Confirm neither plan replaces or edits the other.
9. Repeat with a sample whose original file has been moved. The embedded-size sample should still restore. For a sample larger than the embedding bound, verify the plugin reports a clear missing-source error instead of silently loading an empty sample.
10. Open a project saved by the prior release and confirm its parameters migrate and the default Envelope is Gate.
11. Save separate projects with `Pink Meltdown` and `Initial`; reopen each and confirm neither preset is replaced by the other. Repeat with another factory preset and non-default values on all six macros.
12. Confirm the selected factory preset, macro values, and resulting FX chain remain consistent after repeated save/close/reopen cycles.

## Factory FX neutral state

1. For each factory preset, set all six macros to zero and compare playback with `Initial`/dry behavior using the same sample and notes.
2. Trigger a sample with Delay or Space active, turn all six macros to zero, and confirm the audible output becomes dry without a lingering wet tail.
3. Raise a macro again and check that no unexpectedly loud stale tail returns. Record any long-tail behavior separately from the zero-position result.

## Basic Slice Keyboard

1. Confirm the Basic performance rail shows only slices from the current Basic plan and that empty MIDI positions are visibly unavailable and do not trigger.
2. Play mapped notes from the computer keyboard and an external MIDI keyboard. Check that the corresponding pad highlights during playback, including overlapping voices.
3. Import samples A, B, then C consecutively without closing the plug-in. Confirm the pad count and note labels match C's current Basic plan and do not retain A/B assignments.
4. Cause an unsupported or damaged import after loading C and confirm C remains loaded.

## Advanced boundary layout

1. Open Advanced and drag a boundary left and right, including near both waveform edges.
2. Create many cuts, then drag boundaries that make very short slices so the slice index appears/disappears. Confirm the page, waveform, and panels do not resize or jump.
3. Repeat at small and large plug-in window sizes, resize while idle, then return to Basic and reopen Advanced. Confirm the edited boundaries and playback remain correct.

## File drag-and-drop

1. Drag one WAV from Windows Explorer into the plugin window. Confirm the drop highlight appears and import begins after release.
2. Confirm the imported sample follows the ordinary Basic import and auto-slicing path.
3. Open Advanced and confirm the same source is represented by its independent full-sample plan.
4. Drag a WAV from the FL Studio Browser and confirm a single import occurs.
5. Repeat with AIFF. Try CAF/FLAC only if this build's decoder actually supports that format.
6. Drag a corrupt audio file and an unsupported file. Confirm the prior sample and settings remain loaded and a readable error is shown.
7. Start one import, then quickly drop a second file. Confirm only the latest requested file becomes active.

## Pass criteria

- No missing sample or partial project restore after restart.
- Basic and Advanced plans remain independent across save/restore and mode switches.
- File drop uses the existing import flow and exposes loading/success/error status.
- A failed drop does not destroy the currently working sample or FX settings.
- No duplicate import occurs for a single drop.
- Factory preset IDs (including Initial) and macro values survive project recall without cross-project substitution.
- All-zero macro state is dry for every factory preset.
- Basic pads track current plan/MIDI assignments after consecutive imports.
- Boundary dragging does not reflow the Advanced workspace.

Record each line as Pass/Fail with FL Studio version, plugin artifact SHA-256, Windows version and a short note. Do not mark the checklist complete based on CI or AudioPluginHost alone.
