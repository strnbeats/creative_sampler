import assert from 'node:assert/strict';
import { test } from 'node:test';
import { buildSliceKeyboardSlots, isSliceKeyboardNoteMapped, sliceKeyboardNoteForKey } from '../app/sliceKeyboardModel.ts';

test('slice keyboard exposes real plan MIDI notes, empty slots, grouped assignments, and computer keys', () => {
  const slots = buildSliceKeyboardSlots([
    { id: 'a', midiNote: 60, index: 0 },
    { id: 'b', midiNote: 63, index: 1 },
    { id: 'c', midiNote: 63, index: 2 },
    { id: 'd', midiNote: 76, index: 3 },
  ]);
  assert.equal(slots[0].midiNote, 60);
  assert.deepEqual(slots[0].slices.map(slice => slice.id), ['a']);
  assert.equal(slots.find(slot => slot.midiNote === 61)?.slices.length, 0);
  assert.deepEqual(slots.find(slot => slot.midiNote === 63)?.slices.map(slice => slice.id), ['b', 'c']);
  assert.deepEqual(slots.at(-1)?.slices.map(slice => slice.id), ['d']);
  assert.equal(slots.find(slot => slot.midiNote === 60)?.computerKey, 'a');
  assert.equal(sliceKeyboardNoteForKey('A'), 60);
  assert.equal(sliceKeyboardNoteForKey('j'), 71);
  assert.equal(sliceKeyboardNoteForKey('z'), null);
  assert.equal(isSliceKeyboardNoteMapped(slots.flatMap(slot => slot.slices), 60), true);
  assert.equal(isSliceKeyboardNoteMapped(slots.flatMap(slot => slot.slices), 61), false);
});

test('empty plans do not create decorative or playable keyboard slots', () => {
  assert.deepEqual(buildSliceKeyboardSlots([]), []);
});
