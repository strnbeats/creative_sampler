import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { nativeBridge } from '../bridge/nativeBridge';
import type { SliceId, TransportAction } from '../bridge/protocol';
import { Inspector } from './Inspector';
import { FxPanel } from './FxPanel';
import { FactoryFxPanel } from './FactoryFxPanel';
import { SliceEditControls } from './SliceEditControls';
import { SourceHeader } from './SourceHeader';
import { Transport } from './Transport';
import { Waveform, type AmplitudeMode } from './Waveform';
import { useSamplerState } from './useSamplerState';
import { resolveSlice } from './sliceInteraction';
import { SliceParameterQueue, type SliceParameterValues } from './sliceParameterQueue';
import { buildSliceKeyboardSlots, isSliceKeyboardNoteMapped, sliceKeyboardNoteForKey } from './sliceKeyboardModel';
import './app.css';

export function App() {
  const integration = useSamplerState();
  const snapshot = integration.snapshot;
  const loading = snapshot?.app.status === 'loading';
  const sample = loading ? null : snapshot?.sample ?? null;
  const sampleId = sample?.id;
  const sampleCount = sample?.sampleCount ?? 0;
  const analysis = sample && snapshot?.analysis?.sampleId === sampleId ? snapshot?.analysis ?? null : null;
  const [mode, setMode] = useState<AmplitudeMode>('linear');
  const [importError, setImportError] = useState<string | null>(null);
  const [workspaceModeError, setWorkspaceModeError] = useState<string | null>(null);
  const [transportBusy, setTransportBusy] = useState(false);
  const [transportError, setTransportError] = useState<string | null>(null);
  const activeSampleId = useRef(sampleId ?? null);
  activeSampleId.current = sampleId ?? null;
  useEffect(() => {
    setTransportError(null);
    setTransportBusy(false);
  }, [sampleId]);

  const slices = useMemo(() => {
    if (!sampleId || !snapshot?.slices) return [];
    return snapshot.slices.filter(slice => slice.endSample <= sampleCount)
      .sort((left, right) => left.startSample - right.startSample);
  }, [sampleId, sampleCount, snapshot?.slices]);

  const transientData = analysis?.status === 'completed' ? analysis.transients : null;
  const waveform = sample && integration.waveform?.sampleId === sampleId ? integration.waveform : null;
  const transport = sample
    ? integration.transport?.sampleId === sampleId ? integration.transport : snapshot?.sampleTransport ?? null
    : null;
  const bridgeUnavailable = integration.connection !== 'connected';
  const viewMode = snapshot?.app.workspaceMode ?? 'basic';
  const importDisabled = bridgeUnavailable || loading;
  const nativeImportError = snapshot?.app.status === 'error' ? snapshot.app.message : null;
  const message = workspaceModeError ?? importError ?? nativeImportError ?? (bridgeUnavailable ? integration.error : null);

  const importSample = async () => {
    setImportError(null);
    try {
      await nativeBridge.importSample();
    } catch (error) {
      setImportError(error instanceof Error ? error.message : String(error));
    }
  };
  const onImport = () => void importSample();
  const setViewMode = (nextMode: 'basic' | 'advanced') => {
    setWorkspaceModeError(null);
    void nativeBridge.setWorkspaceMode(nextMode).then(integration.acceptSnapshot).catch(error => {
      setWorkspaceModeError(error instanceof Error ? error.message : String(error));
      integration.refreshSnapshot();
    });
  };
  const onTransportAction = async (action: TransportAction) => {
    if (!sample || transportBusy) return;
    const requestedSampleId = sample.id;
    setTransportBusy(true);
    setTransportError(null);
    try {
      await nativeBridge.controlTransport(action, requestedSampleId);
      integration.refreshSnapshot();
    } catch (error) {
      if (activeSampleId.current === requestedSampleId)
        setTransportError(error instanceof Error ? error.message : String(error));
      integration.refreshSnapshot();
    } finally {
      if (activeSampleId.current === requestedSampleId) setTransportBusy(false);
    }
  };

  return <main className={sample ? 'lithic' : 'lithic is-empty'}>
    <SourceHeader sample={sample} analysis={analysis} loading={loading} onImport={onImport}
      importDisabled={importDisabled} message={message} onRetry={bridgeUnavailable && message ? integration.retry : undefined}
      mode={viewMode} setMode={setViewMode} autoSlicing={snapshot?.app.autoSlicing ?? { status: 'idle', message: 'No sample loaded.', sliceCount: 0 }} />

    {sample ? <SampleWorkspace key={sample.id} sample={sample} waveform={waveform} slices={slices}
      transients={transientData} transport={transport} mode={mode} setMode={setMode}
      waveformError={!waveform && integration.connection === 'connected' ? integration.error : null}
      snapshot={snapshot!} acceptSnapshot={integration.acceptSnapshot} refreshSnapshot={integration.refreshSnapshot}
      viewMode={viewMode} />
      : <section className="plate empty-plate" aria-label="Source waveform">
        <div className="plate-head"><span className="plate-label"><i className="copper-notch" />Source waveform</span></div>
        <div className="empty-source">
          <span className="empty-marker" aria-hidden="true" />
          <strong>{loading ? 'Preparing sample' : 'No sample loaded'}</strong>
          <p>{loading ? 'Reading audio and building the waveform…'
            : bridgeUnavailable ? 'Waiting for the sampler engine.' : 'Import an audio file to begin.'}</p>
          {!importDisabled && <button className="import-action" onClick={onImport}>Import sample</button>}
        </div>
      </section>}

    <Transport sample={sample} transport={transport} busy={transportBusy} error={transportError}
      onAction={onTransportAction} />
  </main>;
}

// Both the waveform and the inspector use the same resolved ID. A new sample mounts a new workspace.
type WorkspaceProps = Omit<React.ComponentProps<typeof Waveform>, 'selected' | 'select'> & {
  snapshot: NonNullable<ReturnType<typeof useSamplerState>['snapshot']>;
  acceptSnapshot: ReturnType<typeof useSamplerState>['acceptSnapshot'];
  refreshSnapshot: ReturnType<typeof useSamplerState>['refreshSnapshot'];
  viewMode: 'basic' | 'advanced';
};

function SampleWorkspace({ snapshot, acceptSnapshot, refreshSnapshot, ...props }: WorkspaceProps) {
  const [selection, setSelection] = useState<SliceId | null>(null);
  const [pendingValues, setPendingValues] = useState<SliceParameterValues>({});
  const [pendingContext, setPendingContext] = useState<string | null>(null);
  const [parameterError, setParameterError] = useState<string | null>(null);
  const [boundaryError, setBoundaryError] = useState<string | null>(null);
  const selected = resolveSlice(props.slices, selection);
  const contextKey = `${snapshot.sample?.id ?? ''}:${selected?.id ?? ''}`;
  const visiblePending = pendingContext === contextKey ? pendingValues : {};
  if (selection !== null && selection !== selected?.id) setSelection(null);

  const queue = useMemo(() => new SliceParameterQueue({
    send: command => nativeBridge.setSliceParameter(command),
    acceptSnapshot,
    refresh: refreshSnapshot,
    onPending: setPendingValues,
    onError: setParameterError,
  }), [acceptSnapshot, refreshSnapshot]);

  useEffect(() => {
    setParameterError(null);
    queue.setContext(selected && snapshot.sliceRevision !== null
      ? { sampleId: snapshot.sample!.id, sliceId: selected.id, revision: snapshot.sliceRevision }
      : null);
    return () => queue.dispose();
  }, [queue, snapshot.sample?.id, selected?.id]);
  useEffect(() => {
    queue.syncSnapshot(snapshot);
  }, [queue, snapshot]);

  const select = useCallback((id: SliceId) => setSelection(id), []);
  const moveBoundary = useCallback(async (sliceId: SliceId, frame: number) => {
    if (!snapshot.sample || snapshot.sliceRevision === null) return;
    setBoundaryError(null);
    try {
      const updated = await nativeBridge.editSlices({ sampleId: snapshot.sample.id,
        revision: snapshot.sliceRevision, sliceId, action: 'moveEnd', frame });
      acceptSnapshot(updated);
    } catch (reason) {
      setBoundaryError(reason instanceof Error ? reason.message : String(reason));
      refreshSnapshot();
    }
  }, [snapshot.sample?.id, snapshot.sliceRevision, acceptSnapshot, refreshSnapshot]);
  if (props.viewMode === 'basic') return <BasicWorkspace sample={props.sample} slices={props.slices}
    autoSlicing={snapshot.app.autoSlicing} fx={snapshot.fx} envelope={snapshot.app.basicEnvelope
      ?? { attackSeconds: 0, decaySeconds: 0, sustainLevel: 1, releaseSeconds: 0 }}
    activeVoices={snapshot.activeVoices ?? []} acceptSnapshot={acceptSnapshot} refresh={refreshSnapshot} />;
  const waveformProps: Omit<React.ComponentProps<typeof Waveform>, 'selected' | 'select'> = {
    sample: props.sample, waveform: props.waveform, slices: props.slices,
    transients: props.transients, transport: props.transport, mode: props.mode,
    setMode: props.setMode, waveformError: props.waveformError,
    editable: true, moveBoundary,
  };
  return <section className="advanced-workspace" aria-label="Advanced slice editor">
    <SliceEditControls sample={props.sample} slice={selected} slices={props.slices}
      revision={snapshot.sliceRevision} acceptSnapshot={acceptSnapshot} refresh={refreshSnapshot} />
    <Waveform {...waveformProps} selected={selected} select={select} />
    {boundaryError && <p className="edit-error" role="alert">Boundary was not moved: {boundaryError}</p>}
    <div className="advanced-bottom">
      <Inspector key={selected?.id} slice={selected} pendingValues={visiblePending}
        onParameterChange={(parameter, value) => {
          setPendingContext(contextKey);
          queue.enqueue(parameter, value);
        }} error={parameterError} />
      <FxPanel fx={snapshot.fx} advanced acceptSnapshot={acceptSnapshot} refresh={refreshSnapshot} />
    </div>
  </section>;
}

function BasicWorkspace({ sample, slices, autoSlicing, fx, envelope, activeVoices, acceptSnapshot, refresh }: {
  sample: NonNullable<ReturnType<typeof useSamplerState>['snapshot']>['sample'];
  slices: readonly NonNullable<ReturnType<typeof useSamplerState>['snapshot']>['slices'][number][];
  autoSlicing: NonNullable<ReturnType<typeof useSamplerState>['snapshot']>['app']['autoSlicing'];
  fx: NonNullable<ReturnType<typeof useSamplerState>['snapshot']>['fx'];
  envelope: { attackSeconds: number; decaySeconds: number; sustainLevel: number; releaseSeconds: number };
  activeVoices: readonly number[];
  acceptSnapshot: ReturnType<typeof useSamplerState>['acceptSnapshot'];
  refresh: ReturnType<typeof useSamplerState>['refreshSnapshot'];
}) {
  if (!sample) return null;
  return <section className="basic-workspace" aria-label="Basic performance workspace">
    <div className="basic-performance-top">
      <FactoryFxPanel factory={fx.factory} acceptSnapshot={acceptSnapshot} refresh={refresh} />
      <BasicEnvelope envelope={envelope} acceptSnapshot={acceptSnapshot} refresh={refresh} />
    </div>
    <p className={`basic-slice-status is-${autoSlicing.status}`} role="status">
      {autoSlicing.message} · {slices.length} playable {slices.length === 1 ? 'slice' : 'slices'}
    </p>
    <SliceKeyboard slices={slices} sampleRate={sample.sampleRate} activeVoices={activeVoices} />
  </section>;
}

const midiNoteName = (note: number) => {
  const names = ['C', 'C♯', 'D', 'D♯', 'E', 'F', 'F♯', 'G', 'G♯', 'A', 'A♯', 'B'];
  return `${names[note % 12]}${Math.floor(note / 12) - 1}`;
};

const computerKeys = ['a', 'w', 's', 'e', 'd', 'f', 't', 'g', 'y', 'h', 'u', 'j'];

function SliceKeyboard({ slices, sampleRate, activeVoices }: {
  slices: readonly NonNullable<ReturnType<typeof useSamplerState>['snapshot']>['slices'][number][];
  sampleRate: number;
  activeVoices: readonly number[];
}) {
  const held = useRef(new Set<number>());
  const mappedSlices = useRef(slices);
  mappedSlices.current = slices;
  const trigger = (note: number, action: 'on' | 'off') => {
    void nativeBridge.playSliceNote(note, 100, action).catch(() => undefined);
  };
  useEffect(() => {
    const keyIndex = (event: KeyboardEvent) => {
      if (event.target instanceof HTMLElement && /^(INPUT|BUTTON|SELECT|TEXTAREA)$/.test(event.target.tagName)) return -1;
      const note = sliceKeyboardNoteForKey(event.key);
      return note === null ? -1 : note - 60;
    };
    const down = (event: KeyboardEvent) => {
      const index = keyIndex(event);
      if (index < 0 || event.repeat) return;
      const note = 60 + index;
      if (!isSliceKeyboardNoteMapped(mappedSlices.current, note)) return;
      event.preventDefault();
      held.current.add(note);
      trigger(note, 'on');
    };
    const up = (event: KeyboardEvent) => {
      const index = keyIndex(event);
      if (index < 0) return;
      const note = 60 + index;
      if (held.current.delete(note)) trigger(note, 'off');
    };
    window.addEventListener('keydown', down);
    window.addEventListener('keyup', up);
    return () => {
      window.removeEventListener('keydown', down);
      window.removeEventListener('keyup', up);
      held.current.forEach(note => trigger(note, 'off'));
      held.current.clear();
    };
  }, []);
  const byNote = new Map(slices.map((slice, index) => [slice.midiNote, { slice, index }] as const));
  const slots = buildSliceKeyboardSlots(slices.map((slice, index) => ({ id: slice.id, midiNote: slice.midiNote, index })));
  return <section className="slice-keyboard" aria-label="Slice keyboard">
    <div className="slice-keyboard-heading"><div><span>SLICE KEYBOARD</span><small>MIDI or A W S E D F T G Y H U J</small></div>
      <small>{slices.length} mapped</small></div>
    <div className="slice-keyboard-keys">{slots.map(slot => {
      const note = slot.midiNote;
      const mapped = byNote.get(note);
      const slice = mapped?.slice;
      const assigned = slot.slices.length;
      return <button key={note} type="button"
        className={`slice-key ${assigned ? 'is-mapped' : 'is-empty'} ${activeVoices.includes(note) ? 'is-playing' : ''}`}
        data-midi-note={note} data-slice-id={slice?.id ?? undefined}
        disabled={!assigned}
        aria-pressed={assigned ? activeVoices.includes(note) : undefined}
        aria-label={assigned ? `MIDI ${note} plays ${assigned} assigned ${assigned === 1 ? 'slice' : 'slices'}${slice ? `, beginning with slice ${mapped.index + 1}, ${((slice.endSample - slice.startSample) / sampleRate * 1000).toFixed(0)} milliseconds` : ''}` : `MIDI ${note}, no slice assigned`}
        onPointerDown={event => { if (!assigned) return; event.currentTarget.setPointerCapture(event.pointerId); trigger(note, 'on'); }}
        onPointerUp={() => assigned && trigger(note, 'off')}
        onPointerCancel={() => assigned && trigger(note, 'off')}
        onKeyDown={event => { if ((event.key === ' ' || event.key === 'Enter') && !event.repeat && assigned) { event.preventDefault(); trigger(note, 'on'); } }}
        onKeyUp={event => { if ((event.key === ' ' || event.key === 'Enter') && assigned) { event.preventDefault(); trigger(note, 'off'); } }}
        onBlur={() => assigned && trigger(note, 'off')}>
        <strong>{slice ? `${String(mapped.index + 1).padStart(2, '0')}${assigned > 1 ? `+${assigned - 1}` : ''}` : '—'}</strong>
        <span>{midiNoteName(note)}</span><small>{slot.computerKey?.toUpperCase() ?? ''}</small>
      </button>;
    })}</div>
  </section>;
}

function BasicEnvelope({ envelope, acceptSnapshot, refresh }: {
  envelope: { attackSeconds: number; decaySeconds: number; sustainLevel: number; releaseSeconds: number };
  acceptSnapshot: ReturnType<typeof useSamplerState>['acceptSnapshot'];
  refresh: ReturnType<typeof useSamplerState>['refreshSnapshot'];
}) {
  const reset = () => {
    void nativeBridge.setBasicEnvelope('attack', 0).then(acceptSnapshot)
      .then(() => nativeBridge.setBasicEnvelope('decay', 0)).then(acceptSnapshot)
      .then(() => nativeBridge.setBasicEnvelope('sustain', 1)).then(acceptSnapshot)
      .then(() => nativeBridge.setBasicEnvelope('release', 0)).then(acceptSnapshot).catch(refresh);
  };
  const controls = [
    { key: 'attack' as const, label: 'Attack', value: envelope.attackSeconds },
    { key: 'decay' as const, label: 'Decay', value: envelope.decaySeconds },
    { key: 'sustain' as const, label: 'Sustain', value: envelope.sustainLevel },
    { key: 'release' as const, label: 'Release', value: envelope.releaseSeconds },
  ];
  const attackWidth = Math.max(0, envelope.attackSeconds);
  const decayWidth = Math.max(0, envelope.decaySeconds);
  const sustainWidth = 0.35;
  const releaseWidth = Math.max(0, envelope.releaseSeconds);
  const totalWidth = Math.max(0.35, attackWidth + decayWidth + sustainWidth + releaseWidth);
  const ax = attackWidth / totalWidth * 100;
  const dx = (attackWidth + decayWidth) / totalWidth * 100;
  const sx = (attackWidth + decayWidth + sustainWidth) / totalWidth * 100;
  const rx = 100;
  const sustainY = 30 - Math.max(0, Math.min(1, envelope.sustainLevel)) * 25;
  const path = `M 0 30 L ${ax} 5 L ${dx} ${sustainY} L ${sx} ${sustainY} L ${rx} 30`;
  return <details className="basic-envelope">
    <summary>ENVELOPE <span>Gate</span></summary>
    <div className="basic-envelope-body">
      <svg className="basic-envelope-graph" viewBox="0 0 100 34" role="img"
        aria-label={`Amplitude envelope: attack ${Math.round(envelope.attackSeconds * 1000)} ms, decay ${Math.round(envelope.decaySeconds * 1000)} ms, sustain ${Math.round(envelope.sustainLevel * 100)} percent, release ${Math.round(envelope.releaseSeconds * 1000)} ms`}>
        <path d="M 0 31 H 100" className="basic-envelope-axis" />
        <path d={path} className="basic-envelope-curve" />
      </svg>
      {controls.map(item => <label key={item.key}>{item.label}
        <input type="range" min="0" max="1" step="0.001" value={item.value}
          onChange={event => void nativeBridge.setBasicEnvelope(item.key, Number(event.currentTarget.value))
            .then(acceptSnapshot).catch(refresh)} />
        <output>{item.key === 'sustain' ? `${Math.round(item.value * 100)}%` : `${Math.round(item.value * 1000)} ms`}</output>
      </label>)}
      <button type="button" onClick={reset}>Reset to Gate</button>
    </div>
  </details>;
}
