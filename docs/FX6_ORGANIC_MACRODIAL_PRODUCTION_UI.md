# FX-6 — Organic MacroDial Production UI

## Audit and source of truth

The production surface is `web-ui/src-v2/app/`, packaged into the JUCE WebView by the `build:v2` step. Before FX-6 it showed four legacy Tone/Drive/Echo/Blend controls and a four-entry legacy preset list. Those controls remain available in Advanced. FX-5 factory definitions and APVTS values existed natively, but the Basic UI had no factory macro path.

The approved UI-2.4D/Organic Depth source is `web-ui/exploration/basic-mode/MacroDial.tsx`, `web-ui/shared/rotary/RotaryArtwork.tsx`, `SurfaceInlay.tsx`, `useRotaryDrag.ts`, `useMaterialMotion.ts`, and `rotary.css`. The exploration's preset chain names, macro assignments, sample, pads, and slice map are fixtures and were not copied as production data. Production now reuses the actual artwork and interaction primitives while sourcing macro labels, hints, materials, starting values, current values, and target descriptions from the accepted FX-5 factory definition and APVTS state.

| Approved source | Production use | Value source |
|---|---|---|
| Twelve organic SVG material archetypes, relief, texture, copper ticks and value marker | `OrganicMacroDial` renders the same shared `RotaryArtwork` and `SurfaceInlay` | Native FX-5 macro value in the accepted plugin snapshot |
| Vertical pointer drag, fine Shift drag, keyboard steps and reset | `OrganicMacroDial` reuses `useRotaryDrag`; keyboard maps to the native macro parameter | `fx_macro_1…6` APVTS parameters |
| Gesture-speed material response and reduced-motion behavior | Shared `useMaterialMotion` / `rotary.css`, event-driven and disabled by `prefers-reduced-motion` | Display-only response follows the same accepted value; it does not feed DSP |
| Preset-specific macro material, label, hint and mapping | Basic factory panel displays native target pairs and preset tint | `factoryMacroDisplaySnapshot()` from the active factory definition |

## Production behavior

Basic now shows the factory preset name, a browser with all ten FX-5 presets, and exactly six Organic MacroDials when a factory preset is active. The browser order matches the stable FX-5 runtime order. Each dial shows the native macro label, normalized value, effect/parameter target pair, and hint. Pointer drag, Shift fine drag, Arrow keys, Shift+Arrow, Page Up/Down, Home/End, Enter reset, and double-click reset are supported. The shared artwork keeps the 17 copper ticks and position marker readable while the material geometry responds to value and gesture velocity. Reduced-motion mode disables the inertia transform and its transition.

The FX-5 default and legacy migration remain `legacy-basic`. For such projects the Basic panel explicitly explains that factory macros are inactive and offers the preset browser; it does not display fake controls over the legacy chain. Selecting a factory preset calls the native factory request, which continues to prepare and publish the immutable chain through the FX-5 worker/runtime. The UI shows pending state and disables conflicting controls during preparation. It changes its accepted preset and six macro definitions from the returned native snapshot, not from a UI-only preset state. Failed preparation is reported from the native snapshot and leaves the previously accepted chain intact.

Macro edits call a typed native bridge command. The message-thread handler writes to the corresponding existing APVTS parameter with host notification; `processBlock()` reads those atomics and the FX-5 runtime maps them to the real parameters in the active immutable DSP chain. The UI uses returned snapshots and native state events for accepted values, including external host parameter updates. Existing state serialization already persists `fx_preset` and `fx_macro_1…6`; FX-6 adds no competing storage. Existing Tone/Drive/Echo/Blend APVTS IDs and Advanced controls remain intact.

Basic and Advanced slice models are unchanged. Only the Basic FX component changed. Advanced keeps its prior controls and slice editor. No waveform or boundary editor was added to Basic.

## Checks

- TypeScript strict check: passed.
- Production WebView Vite build: passed; output embedded by CMake.
- Production bridge and UI model tests: 26/26 passed, including factory list, six native mappings, keyboard behavior and typed preset/macro commands.
- Release `CreativeSamplerTests`, VST3 and Standalone build: exit 0.
- CTest: 13/13 passed.
- Python validation suite: 97 tests passed.
- `git diff --check`: passed.

The FX runtime tests from FX-5 verify that macro changes alter rendered chain output and do not allocate in the tested callback path. FX-6's UI tests verify catalog data, six-slot model and bridge command shape; they do not simulate a real JUCE WebView host, VST3 automation lane, or live worker failure.

## Limitations and next stage

No production-host screenshot was captured because there was no live plugin/WebView session with a native sample state; the exploration screenshots are not presented as production proof. FL Studio/other DAW state recall, host automation, rapid preset switching, and sound quality still require FX-7 host acceptance. The FX-4 constraints remain: TapeSat is global-only due to 15-frame latency, some stateful modules are global-only, per-voice pool preparation still uses the control thread, and no minimum-machine CPU budget has been established. The UI does not claim those constraints are resolved.

**Next Roadmap stage: FX-7 — Release / DAW acceptance.** C.24 remains open until the user tests the current Windows VST3 in FL Studio.

No commit or push was created. All existing C.24–C.26 and FX-1…FX-5 dirty work remains in the working tree.
