import { useRef, useState } from 'react';
import { nativeBridge } from '../bridge/nativeBridge';
import type { NativeSnapshot } from '../bridge/protocol';
import { RotaryControl } from '../components/RotaryControl';

const presets = [
  { id: 'clean', label: 'Clean' }, { id: 'warm', label: 'Warm Tape' },
  { id: 'dream', label: 'Soft Space' }, { id: 'crush', label: 'Crushed' },
] as const;
const controls = [
  { id: 'tone', label: 'TONE', hint: 'Low-pass color', accent: 'amber' as const },
  { id: 'drive', label: 'DRIVE', hint: 'Soft saturation', accent: 'violet' as const },
  { id: 'echo', label: 'ECHO', hint: 'Feedback echo', accent: 'mint' as const },
  { id: 'blend', label: 'BLEND', hint: 'Processed signal', accent: 'amber' as const },
] as const;

export function FxPanel({ fx, advanced = false, acceptSnapshot, refresh }: {
  fx: NativeSnapshot['fx']; advanced?: boolean;
  acceptSnapshot: (snapshot: NativeSnapshot) => NativeSnapshot; refresh: () => void;
}) {
  const [pending, setPending] = useState<Partial<NativeSnapshot['fx']>>({});
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const changeSerial = useRef<Record<string, number>>({});
  const values = { ...fx, ...pending };

  const change = (parameter: 'tone' | 'drive' | 'echo' | 'blend', value: number) => {
    const serial = (changeSerial.current[parameter] ?? 0) + 1;
    changeSerial.current[parameter] = serial;
    setPending(previous => ({ ...previous, [parameter]: value }));
    setError(null);
    void nativeBridge.setFxParameter(parameter, value).then(snapshot => {
      acceptSnapshot(snapshot);
      if (changeSerial.current[parameter] !== serial) return;
      setPending(previous => {
        const next = { ...previous };
        delete next[parameter];
        return next;
      });
    }).catch(reason => {
      if (changeSerial.current[parameter] !== serial) return;
      setError(reason instanceof Error ? reason.message : String(reason));
      setPending({});
      refresh();
    });
  };

  const choosePreset = (presetId: string) => {
    setBusy(true);
    for (const control of controls) changeSerial.current[control.id] = (changeSerial.current[control.id] ?? 0) + 1;
    setError(null);
    void nativeBridge.applyFxPreset(presetId).then(snapshot => {
      acceptSnapshot(snapshot);
      setPending({});
    }).catch(reason => {
      setError(reason instanceof Error ? reason.message : String(reason));
      refresh();
    }).finally(() => setBusy(false));
  };

  return <section className={`fx-panel${advanced ? ' is-advanced' : ''}`} aria-label="Effects">
    <div className="fx-panel-heading">
      <div><p>{advanced ? 'OUTPUT PROCESSING' : 'SHAPE THE SOUND'}</p><h2>FX Preset</h2></div>
      <label className="preset-select-label" htmlFor={advanced ? 'fx-preset-advanced' : 'fx-preset-basic'}>Preset</label>
      <select id={advanced ? 'fx-preset-advanced' : 'fx-preset-basic'} value={presets.some(item => item.label === fx.presetName) ? presets.find(item => item.label === fx.presetName)!.id : 'custom'}
        disabled={busy} onChange={event => choosePreset(event.target.value)} aria-label="FX preset">
        <option value="custom" disabled>Custom</option>
        {presets.map(preset => <option key={preset.id} value={preset.id}>{preset.label}</option>)}
      </select>
    </div>
    <div className="fx-macros">
      {controls.map(control => <div className="fx-macro" key={control.id} title={control.hint}>
        <RotaryControl label={control.label} parameter={control.id === 'drive' ? 'pitch' : control.id === 'echo' ? 'release' : 'volume'}
          value={values[control.id]} min={0} max={1} step={0.01} accent={control.accent}
          disabled={busy}
          formatValue={value => `${Math.round(value * 100)}%`}
          onChange={value => change(control.id, value)} />
        <small>{control.hint}</small>
      </div>)}
    </div>
    {error && <p className="fx-error" role="alert">FX change was not applied: {error}</p>}
    {advanced && <p className="fx-disclosure">Tone: 400 Hz–18 kHz low-pass · Drive: soft saturation · Echo: 280 ms feedback · Blend: dry/processed level. Values are saved as host-automatable plug-in parameters.</p>}
  </section>;
}
