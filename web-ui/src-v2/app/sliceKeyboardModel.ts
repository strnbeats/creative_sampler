export type SliceKeyboardSlice = { id: string; midiNote: number; index: number };

export type SliceKeyboardSlot = {
  midiNote: number;
  slices: readonly SliceKeyboardSlice[];
  computerKey: string | null;
};

const computerKeys = ['a', 'w', 's', 'e', 'd', 'f', 't', 'g', 'y', 'h', 'u', 'j'];

export function buildSliceKeyboardSlots(slices: readonly SliceKeyboardSlice[]): SliceKeyboardSlot[] {
  const valid = slices.filter(slice => Number.isInteger(slice.midiNote)
    && slice.midiNote >= 0 && slice.midiNote <= 127);
  if (valid.length === 0) return [];
  const first = Math.min(60, ...valid.map(slice => slice.midiNote));
  const last = Math.max(71, ...valid.map(slice => slice.midiNote));
  const grouped = new Map<number, SliceKeyboardSlice[]>();
  valid.forEach(slice => grouped.set(slice.midiNote, [...(grouped.get(slice.midiNote) ?? []), slice]));
  return Array.from({ length: last - first + 1 }, (_, index) => {
    const midiNote = first + index;
    return { midiNote, slices: grouped.get(midiNote) ?? [],
      computerKey: midiNote >= 60 && midiNote <= 71 ? computerKeys[midiNote - 60] : null };
  });
}

export function sliceKeyboardNoteForKey(key: string): number | null {
  const index = computerKeys.indexOf(key.toLowerCase());
  return index < 0 ? null : 60 + index;
}

export function isSliceKeyboardNoteMapped(slices: readonly { midiNote: number }[], midiNote: number): boolean {
  return slices.some(slice => slice.midiNote === midiNote);
}
