# FX-5 — Factory Presets and Macro Runtime

## Scope and compatibility

FX-5 is the Roadmap stage immediately after FX-4: load ten factory definitions and sixty proposed macro mappings; add stable `fx_macro_1…6` and `fx_preset` APVTS parameters; expose native label/hint snapshots; persist versioned factory state; and preserve the existing FX parameter IDs.

The production default remains `legacy-basic`. The preset choice includes a compatibility entry for `Legacy Basic` followed by the ten factory choices. Existing APVTS IDs and normalized ranges for `fx_tone`, `fx_drive`, `fx_echo`, and `fx_blend` are unchanged. Existing projects without `FX_FACTORY_STATE` restore as `legacy-basic-v0`.

This stage does not add MacroDial, preset browser UI, per-slice preset nodes, user presets, XY/LFO modulation, or a new sound design. Basic and Advanced Slice Plans and Auto Slicing are untouched.

## Factory catalog

`src/dsp/FxFactoryPresets.cpp` contains the ten versioned-by-ID factory definitions from `FX_DSP_CONTRACT.md`, in this stable order:

1. Pink Meltdown
2. Glass Vocal
3. Dreamsick
4. Broken CD
5. Tape Memories
6. Liquid Motion
7. Chrome Tears
8. Infinite Space
9. Digital Heartbeat
10. Angel.exe

Each definition owns its actual ordered `ChainState`, six macro labels/hints/material hints, exploration initial values, and two real DSP targets per slot. The mapping catalog therefore contains 60 rows. Targets resolve by effect type and parameter ID against the preset's real chain and the FX schema registry. Unknown/missing targets, unsupported runtime modules, invalid ranges, or a mismatch between preset ID and chain are rejected.

Curves implemented by the shared evaluator are linear, logarithmic for positive endpoints, ease-in, ease-out, integer, and stepped. Macro values are normalized and clamped. Each mapping contributes its offset from the mapping value at that preset's initial macro position; contributions are summed against the preset base and then clamped to the target schema range. Discrete schema steps are quantized after composition. This keeps every macro at its factory initial value equal to the chain's declared base parameters.

## Runtime and threading

`fx_preset` is a host-automatable choice. Selecting a factory preset requests preparation from the control-side timer; `FxChainSnapshot::prepareSnapshot` constructs and prepares the real chain on an async worker. The worker does not access APVTS or the audio buffer. The control side checks that the requested choice is still current, publishes the immutable snapshot using the existing `FxChainRuntime`, and only then acknowledges the preset and exposes its labels/hints. A stale completion is discarded. Preparation/publication errors leave the current chain active and restore the host choice to the last accepted preset.

The six macro slots are stable host-automatable APVTS float parameters. The audio callback loads their atomic values and supplies a fixed six-value array to the chain runtime. A prepared snapshot contains a bounded fixed array of at most twelve resolved target bindings; callback mapping does not allocate, lock, construct strings, or create DSP objects. Values are applied through the existing module parameter inputs, whose DSP implementations own their smoothing and event behavior. The target metadata declares the contract's general 10 ms smoothing and marks grain/window/step targets. The current modules use their existing parameter smoothers, whose actual durations vary by parameter (roughly 5–20 ms); FX-5 does not insert a second, uniform macro smoother. This is a recorded implementation detail to verify against sound targets during FX-7, not a claim of exact 10 ms response for every target. The FX schema still bounds and validates every resulting parameter.

Factory selection uses the existing immutable global-chain publication, crossfade, latency reporting and retirement path. Preset changes do not replace or merge Basic/Advanced Slice Plans. Factory chains use global nodes; existing FX-4 rules still exclude TapeSat from the per-voice pool because of its 15-frame latency and keep Delay, Space, and GranularTexture global-only.

The native `factoryMacroDisplaySnapshot()` reports the last accepted preset ID/name, six labels and hints, accepted revision, pending status and current preparation error. It is a model/API only; no UI control was added.

## State and migration

The APVTS state serializes `fx_preset` and all six macro parameter values under stable IDs. A separate version-1 `FX_FACTORY_STATE` ValueTree stores the stable string preset ID and its executable chain. The existing `FX_ENGINE_STATE` legacy mirror is retained so old compatibility validation remains intact. State loading checks the factory schema, chain executability, ID/chain agreement, and preset choice; malformed state is rejected. Old state without the factory tree migrates to `legacy-basic-v0` and retains the original four host automation parameters.

When a preset is still pending, state save records the last accepted preset choice and factory tree, not an unaccepted worker request.

## Tests and verification

`FxFactoryPresetTests` verifies all ten executable chains, 60 resolved mappings, parameter existence, initial macro neutrality, curve endpoints, value ranges, and versioned factory ValueTree round-trips (including the legacy ID). It also prepares and renders an impulse through each of the ten real chains and confirms finite output. `FxChainRuntimeTests` compares rendered audio with different values of the same factory macro, verifies a factory-chain swap during continuous processing, and uses the existing allocation hook to assert zero allocations while macro values are applied and the chain is replaced.

Verification performed for this implementation:

- Release `CreativeSamplerTests` build: **exit 0**.
- Factory preset targeted unit test: **exit 0** after correcting quantization for schema parameters with integer steps.
- FX chain runtime targeted test: **exit 0**.
- Full CTest: **13/13 passed**.
- Full Python validation suite: **97 tests passed**.
- Release VST3: **exit 0**; JUCE produced its usual nested make jobserver notice and performed ad-hoc bundle signing.
- Release Standalone: **exit 0**.
- The targeted test/build results above are local automated checks, not a real DAW host test.

## Not validated here

- Macro automation, state recall and rapid preset changes in FL Studio or another real VST3 host.
- The asynchronous APVTS choice-to-worker acknowledgement path is not yet exercised by a plugin-host integration test; current tests cover the factory catalog and the runtime behavior it feeds.
- Audio quality or musical suitability of the ten initial factory sounds.
- Windows build/host behavior in this FX-5 pass.
- Minimum-spec CPU budget. The callback allocation test confirms allocation behavior for its tested runtime paths, not a general CPU budget.
- Worker preparation for future per-slice/user chain editing. The existing internal slice-pool preparation entry point remains control-thread-only.
- TapeSat remains global-only until slice-path latency compensation is designed and measured.
- Basic MacroDial and preset browser remain FX-6; DAW and sound acceptance remain FX-7.

No commit or push was created. Existing uncommitted C.24–C.26 and FX-1…FX-4 work was preserved. C.24 remains open until the user confirms the current Windows VST3 in FL Studio.
