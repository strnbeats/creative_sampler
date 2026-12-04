import type { RotaryMaterial } from '../../shared/rotary/RotaryArtwork';
import type { FactoryMacroDto, FactoryFxDto } from '../bridge/protocol';

export const factoryPresetCatalog = [
  { id: 'pink-meltdown', name: 'Pink Meltdown', tint: '#b35142' },
  { id: 'glass-vocal', name: 'Glass Vocal', tint: '#668f8d' },
  { id: 'dreamsick', name: 'Dreamsick', tint: '#77698f' },
  { id: 'broken-cd', name: 'Broken CD', tint: '#596984' },
  { id: 'tape-memories', name: 'Tape Memories', tint: '#a4673c' },
  { id: 'liquid-motion', name: 'Liquid Motion', tint: '#42877e' },
  { id: 'chrome-tears', name: 'Chrome Tears', tint: '#7596a2' },
  { id: 'infinite-space', name: 'Infinite Space', tint: '#6a6a98' },
  { id: 'digital-heartbeat', name: 'Digital Heartbeat', tint: '#a04a56' },
  { id: 'angel-exe', name: 'Angel.exe', tint: '#9a6d92' },
  { id: 'initial', name: 'Initial', tint: '#b7a48a' },
] as const;

export const rotaryMaterials = ['heat', 'crush', 'grain', 'motion', 'space', 'chaos', 'air', 'prism',
  'echo', 'chrome', 'energy', 'film'] as const satisfies readonly RotaryMaterial[];

export function activeFactoryPreset(factory: FactoryFxDto) {
  return factoryPresetCatalog.find(preset => preset.id === factory.presetId) ?? null;
}

export type FactoryMacroView = Omit<FactoryMacroDto, 'material'> & { material: RotaryMaterial };

export function factoryMacroViews(factory: FactoryFxDto): readonly FactoryMacroView[] | null {
  if (!factory.macrosEnabled) return null;
  if (!activeFactoryPreset(factory) || factory.macros.length !== 6) return null;
  if (factory.macros.some(macro => !rotaryMaterials.includes(macro.material as RotaryMaterial)
    || !Number.isFinite(macro.value) || !Number.isFinite(macro.initialValue))) return null;
  return factory.macros as readonly FactoryMacroView[];
}

export function macroKeyboardValue(key: string, value: number, shift = false, initial = 0): number | undefined {
  const step = shift ? 5 : 1;
  const next = key === 'ArrowUp' || key === 'ArrowRight' ? value + step
    : key === 'ArrowDown' || key === 'ArrowLeft' ? value - step
    : key === 'PageUp' ? value + 10 : key === 'PageDown' ? value - 10
    : key === 'Home' ? 0 : key === 'End' ? 100 : key === 'Enter' ? initial : undefined;
  return next === undefined ? undefined : Math.round(Math.min(100, Math.max(0, next)));
}
