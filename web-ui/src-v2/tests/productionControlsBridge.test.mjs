import assert from 'node:assert/strict';
import { test } from 'node:test';
import { nativeBridge } from '../bridge/nativeBridge.ts';
import { protocolVersion } from '../bridge/protocol.ts';

test('workspace selection, FX controls and slice edits use the production typed bridge', async () => {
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
    'setUiV2WorkspaceMode', 'setUiV2FxParameter', 'applyUiV2FxPreset',
    'setUiV2FactoryPreset', 'setUiV2FactoryMacro', 'editUiV2Slices',
    'setUiV2BasicEnvelope', 'playUiV2SliceNote',
  ] }, backend }, setTimeout, clearTimeout };

  await nativeBridge.setWorkspaceMode('advanced');
  await nativeBridge.setFxParameter('drive', 0.73);
  await nativeBridge.applyFxPreset('dream');
  await nativeBridge.setFactoryPreset('glass-vocal');
  await nativeBridge.setFactoryMacro(4, 0.73);
  await nativeBridge.editSlices({ sampleId: '44', revision: '9', sliceId: '18', action: 'moveEnd', frame: 23000 });
  await nativeBridge.setBasicEnvelope('release', 0);
  await nativeBridge.playSliceNote(64, 100, 'on');
  await nativeBridge.playSliceNote(64, 100, 'off');
  assert.deepEqual(calls.map(call => call.name), [
    'setUiV2WorkspaceMode',
    'setUiV2FxParameter', 'applyUiV2FxPreset', 'setUiV2FactoryPreset',
    'setUiV2FactoryMacro', 'editUiV2Slices', 'setUiV2BasicEnvelope', 'playUiV2SliceNote', 'playUiV2SliceNote',
  ]);
  for (const call of calls) {
    assert.equal(call.params[0].protocolVersion, protocolVersion);
    assert.match(call.params[0].requestId, /^ui2-/);
  }
  assert.equal(calls[0].params[0].mode, 'advanced');
  assert.equal(calls[1].params[0].parameter, 'drive');
  assert.equal(calls[1].params[0].value, 0.73);
  assert.equal(calls[2].params[0].presetId, 'dream');
  assert.equal(calls[3].params[0].presetId, 'glass-vocal');
  assert.equal(calls[4].params[0].slot, 4);
  assert.equal(calls[4].params[0].value, 0.73);
  assert.equal(calls[5].params[0].action, 'moveEnd');
  assert.equal(calls[5].params[0].frame, 23000);
  assert.equal(calls[6].params[0].parameter, 'release');
  assert.equal(calls[6].params[0].value, 0);
  assert.equal(calls[7].params[0].note, 64);
  assert.equal(calls[7].params[0].action, 'on');
  assert.equal(calls[8].params[0].action, 'off');
  delete globalThis.window;
});
