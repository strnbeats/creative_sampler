# State Persistence & Drag-and-Drop DAW Checklist

Status: not yet run. This checklist is for the current Windows x64 Release VST3 after its CI artifact is verified.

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

Record each line as Pass/Fail with FL Studio version, plugin artifact SHA-256, Windows version and a short note. Do not mark the checklist complete based on CI or AudioPluginHost alone.
