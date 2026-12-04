# State Persistence & Drag-and-Drop Import

Status: implementation and automated verification complete for this branch; Windows CI passed and the VST3 artifact was published. FL Studio DAW acceptance is still pending.

## Existing state model and additions

| Data | Before this work | Current implementation |
|---|---|---|
| APVTS parameters | Saved by JUCE, including FX and Basic Gate ADSR parameters | Preserved; legacy parameter IDs and migration remain in place |
| Global FX chain and factory preset | Saved in the custom FX ValueTree | Preserved and restored through the existing FX runtime path |
| Slice-scoped FX chain | Not serialized with project state | Saved in a separate `SLICE_FX_STATE` ValueTree |
| Loaded sample | Only in memory; path was not part of project recall | Metadata and PCM are saved; decoded PCM is embedded when it fits the configured bound |
| Basic/Advanced Slice Plans | In-memory independent `WorkspaceSliceState` | Each plan and its slice IDs, frame bounds, MIDI note, gain, pan, pitch and envelope values are serialized separately |
| Selected workspace | Saved as a root XML attribute | Preserved and applied independently of the two plans |
| Analysis results | Not part of durable state | Re-analysis is scheduled after restore; saved plans are retained rather than regenerated |
| Temporary UI state | Not durable | Remains transient |

## State format and restore behavior

JUCE/APVTS remains the primary serialization mechanism. The versioned `CREATIVE_SAMPLER_STATE` node (schema version 1) supplements it with the sample record and the separate Basic and Advanced plans. Existing FX ValueTree formats are not replaced, and the APVTS IDs are unchanged. Samples shorter than the Slice Engine minimum can be restored with the same valid empty plans they had before saving.

PCM is stored as interleaved float32 in the project when its unencoded payload is at most 48 MiB. The restore parser accepts a state up to 72 MiB; PCM decoding, waveform generation and analysis work occur on the existing import/analysis workers. Embedded PCM is checked for geometry, expected byte length and finite sample values. The saved plan is bounded to 4096 slices and is staged/validated before it is applied.

For samples too large to embed, the state records an `external-reference` and retains the source path. This is a documented fallback, not self-contained recall: if that path is missing or the file geometry no longer matches, restore reports an error and keeps the previous loaded sample. A path-only fallback cannot guarantee the original audio if the source file has been replaced.

Restore is staged. The current sample, plans and parameters are not replaced until the sample decode and plan checks succeed. A newer import invalidates an older restore result. Restoring an empty project cancels pending imports, clears both workspace plans and requests a safe sample handoff; old playback ownership is retired outside the audio callback.

States without `CREATIVE_SAMPLER_STATE` follow the existing APVTS/FX migration path. Missing ADSR parameters retain Gate defaults. Unknown schema versions and invalid FX/sample/plan data are rejected with a visible restore error. Unknown fields inside the supported schema are ignored by the ValueTree reader.

## Drag-and-drop import

The native JUCE editor remains the file-drop target. It accepts one existing file only when its extension is registered by the same `AudioFormatManager` used by `AudioImporter`. The editor shows a restrained native overlay while an eligible file is dragged over it. On drop it calls the existing `importFile` entry point; decode, waveform generation, analysis, Basic auto-slicing, plan validation and workspace application remain on the existing production path.

There is no second browser-side decoder. Failed or unsupported files retain the previously loaded sample and show the existing import error status. Import requests use the existing generation-based stale-result suppression. The editor-side target is implemented in native JUCE, but actual Windows VST3 and DAW file-drag behavior still requires host verification.

Formats are determined at runtime from JUCE's registered basic decoders. WAV and AIFF are covered by the existing import tests. CAF and any other extension are accepted only when the configured JUCE build exposes a decoder for them; an extension alone does not promise that every codec variant can be decoded.

## Automated verification completed locally

- `Fx7PluginStateTests`: pass; Gate default, ADSR state round-trip, old-state migration, WAV/AIFF decoder registration, embedded PCM round-trip, malformed embedded data and independent slice-plan restoration.
- `CreativeSamplerTests`/CTest: 15/15 pass, including the sample-engine explicit clear/retirement test and existing import tests.
- Full Python validation suite: 97/97 pass.
- Web UI v2 TypeScript and production build: pass.
- UI/bridge tests: 29/29 pass.
- Release `CreativeSamplerTests`, VST3 and Standalone targets: build exit 0.
- `git diff --check`: pass at the time of the report; rerun after final edits.

The console test harness cannot dispatch the JUCE asynchronous worker completion loop, so an end-to-end `AudioProcessor::getStateInformation` → embedded worker restore → callback application test is not currently claimed. The PCM codec and plan restoration are tested separately, and the processor integration uses the production worker path. This is an automated-test limitation and remains a release validation item.

## Remaining release checks

- Windows GitHub Actions run [#33](https://github.com/strnbeats/creative_sampler/actions/runs/47318342194) passed on commit `1fb6e77ba56b371d85335389af624a5517beb49e` (`codex/state-persistence-drag-drop`): x64 Release configure, VST3/Standalone/tests build, tests, VST3 bundle validation and artifact upload all succeeded (job exit 0). The run reports one unrelated Node.js 20 deprecation warning for GitHub Actions v4 actions.
- The run published [CreativeSampler-Windows-x64-VST3](https://github.com/strnbeats/creative_sampler/actions/runs/47318342194/artifacts/15832408230), 4.22 MB; GitHub digest: `sha256:6b4b6086eeeef2576e0c6da2ca7114078229864444b2213b3953eb4168e03e8d`. The workflow's Windows x64 VST3 bundle validation step passed. A separate local download/unzip was not completed because unauthenticated artifact retrieval returned HTTP 404; use the authenticated Actions page to download it.
- In FL Studio, verify project close/reopen with embedded and external-reference samples, Basic/Advanced independence, FX/macros/Envelope/MIDI recall, file drop from Explorer and the FL Studio Browser, unsupported/corrupt-file handling, and replacement races.
- FX-7 and C.24 remain open until the user completes DAW acceptance.
