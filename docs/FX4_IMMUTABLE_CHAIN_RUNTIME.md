# FX-4 — Immutable Chain Runtime

## Result

The production audio callback now runs through `FxChainRuntime`. Its normal initial configuration is the existing `legacy-basic` node, so the four APVTS parameters (`fx_tone`, `fx_drive`, `fx_echo`, `fx_blend`) retain their IDs and continue to drive the existing `BasicFxProcessor` implementation through an adapter. A control/worker caller can prepare and publish a validated global chain through the internal C++ entry point on `CreativeSamplerAudioProcessor`.

FX-4 global and per-voice execution are implemented in the current working tree. Global effects continue through `FxChainRuntime`; slice-scoped effects run inside voices using a fixed pool owned by each `SlicePlaybackSnapshot`. Neither chain is enabled by a new UI control in this stage. The initial/default path remains `legacy-basic`.

## Runtime and ownership

- `FxChainSnapshot::prepareSnapshot` validates the schema and runtime capability, constructs real registered modules, prepares all module state and scratch audio off the callback, and totals module latency. The global chain is limited to eight nodes and to 120 frames of compensation capacity.
- Empty chains are supported as transparent snapshots. Unknown, invalid, non-executable and slice-scoped nodes fail before publication.
- `FxChainRuntime::publish` transfers a prepared snapshot through an atomic pending pointer. Revisions must increase monotonically. If multiple requests arrive before the next audio block, the most recent pending snapshot supersedes the older one on the producer thread.
- The audio thread installs a pending graph at a block boundary and uses a 30 ms equal-power crossfade for graph changes. Old and new paths are aligned to the greater reported module latency during the crossfade. TapeSat reports 15 frames; the other currently integrated processors report zero. The runtime sums node latency and exposes the transition/current value to the processor timer, which calls JUCE `setLatencySamples` outside audio processing.
- A completed old graph enters the existing fixed-capacity SPSC retirement queue. If the queue is full, the audio thread retains ownership and defers another install until the control thread drains retirement. No graph or processor is destroyed in `process()`.
- Work buffers, fade gains and alignment rings are prepared before processing. Blocks larger than the prepared maximum are split into bounded chunks. `process()` contains no C++ heap allocation or mutex operation in the tested configurations.
- The default and legacy state path remain `legacy-basic`; this stage does not add FX presets, macro controls, or new parameter IDs. FX chain schema persistence beyond the existing compatibility mirror remains for a later stage.

## Slice-scoped voice pool

- `FxVoicePoolSnapshot` is prepared with each playback snapshot on the control path. It contains exactly 16 voice slots, at most four nodes in each slot, one preallocated stereo one-frame workspace per slot, and private DSP instances/state for every slot/node. The maximum is therefore 64 processor instances per active playback snapshot; a new snapshot is prepared before publication.
- The runtime allowlist is Filter, Bitcrush, Modulation and StutterGate. Each supports at most one instance per voice according to schema limits. TapeSat remains global-only because its measured 15-frame latency is not compensated in the per-voice path. Delay, Space and GranularTexture remain global-only to avoid unbounded per-voice delay/grain state.
- A voice passes its assigned slot into `SlicePlaybackSnapshot::processVoiceFx()`. Processing occurs after per-slice envelope/volume/pan and before voices are summed; the global chain remains post-mix. Global FX is never cloned per voice. Multiple voices playing the same Slice ID use different slots and private state.
- Each snapshot carries an FX revision in addition to sample identity and Slice Plan revision. Publication rejects a lower FX revision for the same sample/plan. Existing engine ownership keeps snapshots used by active voices alive; voices reset only their own slot at note start/end. The existing SPSC retirement queue defers destruction to `reclaimRetired()` on the control side. If retirement is full, installation waits with old and pending snapshots retained.
- Changing the active slice FX chain publishes a new playback snapshot. Existing voices finish on their old snapshot; subsequent voices use the new chain. This avoids mutating DSP state currently used by voices and avoids automatic state transfer between slices or modes. Basic and Advanced Slice Plans remain separate.
- Slice pool latency is explicitly zero: only zero-reported-latency modules are admitted. Global chain latency and TapeSat's 15 frames remain handled by the existing global runtime. This stage does not implement latency compensation for slice effects or multiple simultaneous host latency domains.
- The internal `prepareAndPublishSliceFxChain()` entry point prepares and publishes on the message/control thread because it must capture the currently active immutable playback mapping. The audio callback is not involved in construction. A future asynchronous user-facing editor should copy the immutable model inputs to a worker and publish only after sample, plan and FX revisions are rechecked.

## Runtime capability

| Module | Global runtime | Slice runtime | Reported latency |
|---|---:|---:|---:|
| Filter | Yes | Yes | 0 frames |
| Bitcrush | Yes | Yes | 0 frames |
| TapeSat | Yes | No | 15 frames |
| Delay | Yes | No | 0 frames |
| Space | Yes | No | 0 frames |
| Modulation | Yes | Yes | 0 frames |
| StutterGate | Yes | Yes | 0 frames |
| GranularTexture | Yes | No | 0 frames |
| legacy-basic | Yes | No | 0 frames |

The schema distinguishes a real processor from global-chain execution and slice-chain execution. Schema validation with runtime requirements admits only the slice allowlist above and rejects unsupported/latency-bearing slice nodes before snapshot publication.

The global chain processes the combined sampler output, after sample and slice playback. Per-voice FX is processed before mixdown. MIDI mapping and Basic/Advanced Slice Plan state are unchanged.

## Verification

`FxChainRuntimeTests` covers empty/global chains, actual processing and order sensitivity, legacy parameter passthrough, invalid/stale revisions, repeated pending publication, queue-full backpressure, retirement outside the callback, stereo/sample-rate variation, oversized blocks, split-block determinism and callback allocation counting. `FxVoicePoolTests` covers 16 voices with four nodes, repeated notes sharing one Slice ID, different Slice IDs, voice-state independence/reset/retrigger, mono and stereo source material, 44.1/48 kHz, split-block equivalence, stale FX revisions, snapshot replacement, retirement backpressure and callback allocation counting. A separate 8-node offline run measures the complete global chain.

Observed on this machine: Release, stereo, 48 kHz, 64-frame blocks, eight-node stress chain: **1.6615% of real-time** in the latest local run. Earlier runs varied from 0.95% to 1.49%; this is a rough single-machine measurement, not a minimum-spec or 16-voice budget. The C++ allocation hook observed zero allocations during the tested callback and swap loops. No OS-level lock profiler or hardware diversity run was performed.

Current FX-4 verification: targeted `CreativeSamplerTests --fx-voice-pool-test` exit 0; full CTest 12/12 exit 0; Release `CreativeSamplerTests` target exit 0; Release VST3 target exit 0; Release Standalone target exit 0; full Python suite 97 tests exit 0. Final `git diff --check` exit 0. The VST3 build emitted JUCE's nested make jobserver notice and performed ad-hoc bundle signing; the target completed successfully.

The callback allocation hook recorded **0 allocations** while starting and rendering 16 voices with four slice nodes. One local stereo 48 kHz run of 256 x 64-frame blocks measured **12.7896% of real time** for the full slice voice path (single run on this machine; not a minimum-spec CPU budget). The test exercises 16 distinct slices; another test starts 16 voices on one Slice ID. Static inspection plus the live-snapshot retirement test confirms that DSP objects are not deleted from the callback. No OS-level mutex profiler, cross-hardware CPU budget, or real-host latency-change test was run.

## Remaining limitations after this implementation

1. The slice allowlist has no latency compensation; TapeSat is intentionally not slice-enabled until that exists.
2. Slice FX chain preparation currently runs on the message/control thread through the internal API. A user-facing asynchronous editor should prepare copied immutable inputs on a worker and reject stale publication by sample/plan/FX revision.
3. CPU was measured on one development machine only. Set a supported budget from minimum-spec hardware before factory presets use worst-case polyphony.
4. Confirm global host latency changes and audible transitions in a real VST3 host. Slice-scoped latency remains zero and does not change host-reported latency.
5. Add arbitrary chain topology persistence/migration in the later state-contract stage; this runtime stage does not persist user chains.

No UI or user-facing effect strategy was added. The existing Basic/Advanced slice separation and Auto Slicing implementation were not changed by this runtime work.
