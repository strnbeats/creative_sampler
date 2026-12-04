import { useRef, useState } from 'react';
import { nativeBridge } from '../bridge/nativeBridge';
import type { FactoryFxDto, NativeSnapshot } from '../bridge/protocol';
import { OrganicMacroDial } from '../components/OrganicMacroDial';
import { activeFactoryPreset, factoryMacroViews, factoryPresetCatalog } from './factoryMacroModel';

export function FactoryFxPanel({ factory, acceptSnapshot, refresh }: {
  factory: FactoryFxDto;
  acceptSnapshot: (snapshot: NativeSnapshot) => NativeSnapshot;
  refresh: () => void;
}) {
  const [pendingValues, setPendingValues] = useState<Record<number, number>>({});
  const [requestingPreset, setRequestingPreset] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const serials = useRef<number[]>(Array(6).fill(0));
  const browser = useRef<HTMLDetailsElement>(null);
  const preset = activeFactoryPreset(factory);
  const macros = factoryMacroViews(factory);
  const tint = preset?.tint ?? '#9a704f';
  const busy = requestingPreset || factory.pending;

  const choosePreset = (presetId: string) => {
    setRequestingPreset(true);
    setError(null);
    void nativeBridge.setFactoryPreset(presetId).then(snapshot => {
      acceptSnapshot(snapshot);
      browser.current?.removeAttribute('open');
    }).catch(reason => {
      setError(reason instanceof Error ? reason.message : String(reason));
      refresh();
    }).finally(() => setRequestingPreset(false));
  };

  const changeMacro = (slot: number, percent: number) => {
    const serial = ++serials.current[slot];
    const value = Math.max(0, Math.min(1, percent / 100));
    setPendingValues(previous => ({ ...previous, [slot]: value }));
    setError(null);
    void nativeBridge.setFactoryMacro(slot, value).then(snapshot => {
      acceptSnapshot(snapshot);
      if (serials.current[slot] !== serial) return;
      setPendingValues(previous => {
        const next = { ...previous };
        delete next[slot];
        return next;
      });
    }).catch(reason => {
      if (serials.current[slot] !== serial) return;
      setError(reason instanceof Error ? reason.message : String(reason));
      setPendingValues({});
      refresh();
    });
  };

  return <section className="factory-fx-panel" aria-label="Factory effects and macros">
    <header className="factory-fx-heading">
      <div><p>SHAPE THE SOUND</p><h2>{factory.presetName}</h2></div>
      <details className="factory-preset-browser" ref={browser}>
        <summary aria-label="Browse factory presets">Browse presets</summary>
        <ul className="factory-preset-list" aria-label="Factory presets">
          {factoryPresetCatalog.map(item => <li key={item.id}><button type="button"
            aria-current={factory.presetId === item.id ? 'true' : undefined}
            disabled={busy} onClick={() => choosePreset(item.id)}>{item.name}</button></li>)}
        </ul>
      </details>
    </header>

    {factory.pending && <p className="factory-fx-status" role="status" aria-live="polite">Preparing {factory.presetName === 'Legacy Basic' ? 'factory preset' : 'new preset'}…</p>}
    {factory.error && <p className="factory-fx-error" role="alert">Preset was not applied: {factory.error}</p>}
    {error && <p className="factory-fx-error" role="alert">Control change was not applied: {error}</p>}

    {factory.macrosEnabled && macros ? <div className="organic-macro-bank" aria-label="Six preset macro controls">
      {macros.map((macro, slot) => {
        const percent = Math.round((pendingValues[slot] ?? macro.value) * 100);
        return <OrganicMacroDial key={`${factory.presetId}-${factory.revision}-${slot}`}
          material={macro.material} tint={tint} label={macro.label} hint={macro.hint} value={percent}
          defaultValue={Math.round(macro.initialValue * 100)} targets={macro.targets}
          disabled={busy} onChange={next => changeMacro(slot, next)} />;
      })}
    </div> : <div className="factory-legacy-notice" role="status">
      {factory.presetId === 'initial'
        ? <p>Initial is a true dry bypass. No FX modules are active.</p>
        : <><p>The current project is using Legacy Basic processing.</p>
          <p>Choose a factory preset to enable its six DSP macros.</p>
          <button type="button" onClick={() => browser.current?.setAttribute('open', '')}>Browse factory presets</button></>}
    </div>}
    <p className="factory-fx-footnote">Drag vertically · Shift for fine control · Enter or double-click resets a macro</p>
  </section>;
}
