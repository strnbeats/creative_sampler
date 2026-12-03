import { useEffect, useState } from 'react';
import { nativeBridge } from '../bridge/nativeBridge';
import type { NativeSnapshot, SampleMetadataDto, SliceDto } from '../bridge/protocol';

const minFrames = 64;

export function SliceEditControls({ sample, slice, slices, revision, acceptSnapshot, refresh }: {
  sample: SampleMetadataDto; slice: SliceDto | null; slices: readonly SliceDto[]; revision: string | null;
  acceptSnapshot: (snapshot: NativeSnapshot) => NativeSnapshot; refresh: () => void;
}) {
  const [milliseconds, setMilliseconds] = useState('');
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const index = slice ? slices.findIndex(item => item.id === slice.id) : -1;
  const next = index >= 0 ? slices[index + 1] : undefined;
  const maxFrame = slice ? next
    ? (next.startSample === slice.endSample ? next.endSample - minFrames : next.startSample)
    : slice.endSample : 0;
  const minFrame = slice ? slice.startSample + minFrames : 0;

  useEffect(() => {
    setMilliseconds(slice ? (slice.endSample / sample.sampleRate * 1000).toFixed(2) : '');
    setError(null);
  }, [sample.id, slice?.id, slice?.endSample, sample.sampleRate]);

  const send = async (action: 'split' | 'deleteBoundary' | 'moveEnd', frame?: number) => {
    if (!slice || revision === null || busy) return;
    setBusy(true);
    setError(null);
    try {
      const snapshot = await nativeBridge.editSlices({ sampleId: sample.id, revision, sliceId: slice.id, action, frame });
      acceptSnapshot(snapshot);
    } catch (reason) {
      setError(reason instanceof Error ? reason.message : String(reason));
      refresh();
    } finally { setBusy(false); }
  };

  const frame = Math.round(Number(milliseconds) * sample.sampleRate / 1000);
  const canMove = slice !== null && Number.isFinite(frame) && frame >= minFrame && frame <= maxFrame && frame !== slice.endSample;
  return <section className="slice-edit-tools" aria-label="Manual slice editing">
    <div><p>SLICE EDITOR</p><h2>{slice ? `Slice ${index + 1}` : 'Select a slice'}</h2></div>
    <div className="slice-edit-actions">
      <button type="button" disabled={!slice || busy || slice.endSample - slice.startSample < minFrames * 2}
        onClick={() => void send('split')}>Split at midpoint</button>
      <button type="button" disabled={!slice || busy || slices.length <= 1}
        onClick={() => void send('deleteBoundary')}>Remove adjacent boundary</button>
      <label>Right edge (ms)
        <input aria-label="Right edge in milliseconds" type="number" min={minFrame / sample.sampleRate * 1000}
          max={maxFrame / sample.sampleRate * 1000} step="0.01" value={milliseconds}
          disabled={!slice || busy} onChange={event => setMilliseconds(event.target.value)} />
      </label>
      <button type="button" disabled={!canMove || busy} onClick={() => void send('moveEnd', frame)}>Move boundary</button>
    </div>
    {slice && <small className="edit-range-hint">Allowed edge: {(minFrame / sample.sampleRate * 1000).toFixed(2)}–{(maxFrame / sample.sampleRate * 1000).toFixed(2)} ms · edits keep the adjacent slice boundary paired.</small>}
    {error && <p className="edit-error" role="alert">Edit was not applied: {error}</p>}
  </section>;
}
