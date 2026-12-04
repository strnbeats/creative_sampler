import assert from 'node:assert/strict';
import { test } from 'node:test';
import { activeFactoryPreset, factoryMacroViews, factoryPresetCatalog, macroKeyboardValue } from '../app/factoryMacroModel.ts';

const expectedNames = [
  'Pink Meltdown', 'Glass Vocal', 'Dreamsick', 'Broken CD', 'Tape Memories',
  'Liquid Motion', 'Chrome Tears', 'Infinite Space', 'Digital Heartbeat', 'Angel.exe',
  'Initial',
];

test('production Basic browser lists the ten FX-5 presets and the appended dry Initial preset', () => {
  assert.deepEqual(factoryPresetCatalog.map(preset => preset.name), expectedNames);
  assert.equal(new Set(factoryPresetCatalog.map(preset => preset.id)).size, 11);
  assert.equal(factoryPresetCatalog.at(-1)?.id, 'initial');
});

test('external native macro values and accepted preset metadata are reflected without UI-owned state', () => {
  const factory = { presetId: 'glass-vocal', presetName: 'Glass Vocal', revision: '9', pending: false, error: '', macrosEnabled: true,
    macros: Array.from({ length: 6 }, (_, index) => ({ label: `Native ${index + 1}`, hint: 'native hint',
      material: 'air', initialValue: .25, value: index / 10, targets: [`Filter · cutoff${index}`, `Space · mix${index}`] })) };
  assert.equal(activeFactoryPreset(factory)?.name, 'Glass Vocal');
  assert.equal(factoryMacroViews(factory)?.[4].value, .4);
  const next = { ...factory, revision: '10', macros: factory.macros.map((macro, index) =>
    index === 4 ? { ...macro, value: .87 } : macro) };
  assert.equal(factoryMacroViews(next)?.[4].value, .87);
});

test('the production macro bank renders exactly six native assignments and hides legacy-only mappings', () => {
  for (const preset of factoryPresetCatalog) {
    const factory = { presetId: preset.id, macrosEnabled: preset.id !== 'initial', macros: Array.from({ length: 6 }, (_, index) => ({
      label: `${preset.name} macro ${index + 1}`, hint: 'native purpose', material: 'heat',
      initialValue: .5, value: .4, targets: [`Fx ${index} parameter`, `Fx ${index} second`],
    })) };
    assert.equal(activeFactoryPreset(factory)?.id, preset.id);
    const macros = factoryMacroViews(factory);
    if (preset.id === 'initial') assert.equal(macros, null);
    else {
      assert.equal(macros?.length, 6);
      assert.equal(macros?.[0].targets[0], 'Fx 0 parameter');
    }
  }
  assert.equal(factoryMacroViews({ presetId: 'legacy-basic-v0', macrosEnabled: false, macros: Array(6).fill({}) }), null);
});

test('macro keyboard interaction preserves fine steps, endpoints and preset reset', () => {
  assert.equal(macroKeyboardValue('ArrowUp', 40), 41);
  assert.equal(macroKeyboardValue('ArrowDown', 40, true), 35);
  assert.equal(macroKeyboardValue('PageUp', 40), 50);
  assert.equal(macroKeyboardValue('Home', 40), 0);
  assert.equal(macroKeyboardValue('End', 40), 100);
  assert.equal(macroKeyboardValue('Enter', 40, false, 63), 63);
  assert.equal(macroKeyboardValue('Tab', 40), undefined);
});
