# Living Rotary Controls

UI-2.4D consolidates the project's rotary artwork and pointer mechanics into a shared renderer and drag hook. The visual direction remains Lithic. Value readouts, established parameter ranges, response curves, mapping queues and preset data remain owned by their existing controls.

## Audit and coverage

The Basic Mode library has ten presets and sixty macro assignments. All ten keep their existing assignment to one of twelve materials: Air, Heat, Motion, Grain, Crush, Film, Chrome, Prism, Energy, Chaos, Space and Echo. Preset-specific values and labels are unchanged.

The interactive React implementations were the Basic Mode macro, the UI-v2 slice inspector, the Lithic refinement study, and the UI-v2 showcase rotary component. The archival Lithic art-direction view also contains three read-only dial indicators. These now use the same artwork at a compact size. The showcase defaults to Volume for compatibility with existing callers and specifies Volume, Pan and Pitch in its three specimens.

The native JUCE slice inspector contains seven more rotary controls. These retain JUCE's rotary drag, keyboard/accessibility behavior, parameter ranges, envelope skew and double-click defaults. Their custom paint now uses parameter-specific silhouettes and engraved inlays that respond to movement. The legacy production UI uses linear HTML ranges for Volume and Pan and has no additional rotary widget. The Expressive direction's fixed level gauge is a meter, not an editable rotary.

## Shared drawing and interaction

`web-ui/shared/rotary/RotaryArtwork.tsx` holds the twelve organic SVG skins, raised silhouette, inlaid material marks, etched scale and copper position pointer. The same skin system has seven compact mappings for slice parameters. The outer hit area remains fixed while the material layers move independently.

`useRotaryDrag.ts` centralizes pointer capture and normalized vertical travel. Each host retains its own established travel, value conversion, keyboard increments, reset behavior and controlled update path. In UI-v2, the inspector still maps Attack, Decay and Release through the logarithmic seconds scale and sends the same parameter commands. The showcase preserves its optional callback and disabled/read-only modes.

`useMaterialMotion.ts` estimates signed movement speed from value updates, briefly animates only the material layers and decays the response over roughly a tenth of a second. The pointer and value stay tied directly to the current value. Animation uses one short requestAnimationFrame sequence per moving control and respects reduced-motion preferences. The JUCE panel uses a short-lived 50 Hz timer on the UI message thread while the dial settles. Neither animation runs on the audio callback.

## Visual review

The following captures show all six macro materials, labels, values and mappings in each preset. The captures were taken from the production-built exploration at 1440 by 900 pixels.

| Preset | Preview |
|---|---|
| Pink Meltdown | ![Pink Meltdown macros](media/living-rotaries/pink-meltdown.png) |
| Glass Vocal | ![Glass Vocal macros](media/living-rotaries/glass-vocal.png) |
| Broken CD | ![Broken CD macros](media/living-rotaries/broken-cd.png) |
| Dreamsick | ![Dreamsick macros](media/living-rotaries/dreamsick.png) |
| Tape Memories | ![Tape Memories macros](media/living-rotaries/tape-memories.png) |
| Chrome Tears | ![Chrome Tears macros](media/living-rotaries/chrome-tears.png) |
| Infinite Space | ![Infinite Space macros](media/living-rotaries/infinite-space.png) |
| Digital Heartbeat | ![Digital Heartbeat macros](media/living-rotaries/digital-heartbeat.png) |
| Liquid Motion | ![Liquid Motion macros](media/living-rotaries/liquid-motion.png) |
| Angel.exe | ![Angel.exe macros](media/living-rotaries/angel-exe.png) |

## Verification

Release build covers Standalone, VST3 and CreativeSamplerTests. The browser check visited every preset at 1440 by 900 and 620 by 663, exercised keyboard changes and reset on every control, pointer hover and drag, repeat interaction, switching between presets, pad and mode interactions, and checked for browser console errors. UI-v2 React tests also exercise the parameter queue. Additional narrow-window review records one existing Empty State height of 665 px in a 663 px viewport. The loaded preset layouts fit both tested sizes.

Windows and JUCE WebView runtime performance were not directly measured in this pass. Release builds confirm the native panel compiles for the configured macOS target.
