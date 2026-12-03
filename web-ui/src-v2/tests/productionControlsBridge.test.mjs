import assert from 'node:assert/strict';
import { test } from 'node:test';
import { nativeBridge } from '../bridge/nativeBridge.ts';
import { protocolVersion } from '../bridge/protocol.ts';

test('FX macros, built-in presets and slice edits use the production typed bridge', async () => {
  const calls = [];
  const listeners = new Map();
  const backend = {
    emitEvent(event, payload) {
      if (event !== '__juce__invoke') return;
      calls.push(payload);
      const request = payload.params[0];
      queueMicrotask(() => listeners.get('__juce__complete')?.({
        promiseId: payload.resultId,
        result: { protocolVersion, type: 'ack', requestId: request.requestId, ok: true,
          result: { protocolVersion, type: 'snapshot' } },
      }));
    },
    addEventListener(event, callback) { listeners.set(event, callback); return [event, 1]; },
    removeEventListener() {},
  };
  globalThis.window = { __JUCE__: { initialisationData: { __juce__functions: [
    'setUiV2FxParameter', 'applyUiV2FxPreset', 'editUiV2Slices',
  ] }, backend }, setTimeout, clearTimeout };

  await nativeBridge.setFxParameter('drive', 0.73);
  await nativeBridge.applyFxPreset('dream');
  await nativeBridge.editSlices({ sampleId: '44', revision: '9', sliceId: '18', action: 'moveEnd', frame: 23000 });
  assert.deepEqual(calls.map(call => call.name), [
    'setUiV2FxParameter', 'applyUiV2FxPreset', 'editUiV2Slices',
  ]);
  for (const call of calls) {
    assert.equal(call.params[0].protocolVersion, protocolVersion);
    assert.match(call.params[0].requestId, /^ui2-/);
  }
  assert.equal(calls[0].params[0].parameter, 'drive');
  assert.equal(calls[0].params[0].value, 0.73);
  assert.equal(calls[1].params[0].presetId, 'dream');
  assert.equal(calls[2].params[0].action, 'moveEnd');
  assert.equal(calls[2].params[0].frame, 23000);
  delete globalThis.window;
});
