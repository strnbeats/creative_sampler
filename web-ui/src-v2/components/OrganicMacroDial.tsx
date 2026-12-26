import { useId, type KeyboardEvent } from 'react';
import { RotaryArtwork, type RotaryMaterial } from '../../shared/rotary/RotaryArtwork';
import { useRotaryDrag } from '../../shared/rotary/useRotaryDrag';
import { macroKeyboardValue } from '../app/factoryMacroModel';

export type OrganicMacroDialProps = {
  material: RotaryMaterial;
  tint: string;
  label: string;
  hint: string;
  value: number;
  defaultValue: number;
  targets: readonly string[];
  disabled: boolean;
  onChange: (value: number) => void;
};

const clampPercent = (value: number) => Math.round(Math.min(100, Math.max(0, value)));

export function OrganicMacroDial({ material, tint, label, hint, value, defaultValue, targets, disabled, onChange }: OrganicMacroDialProps) {
  const { handlers, dragging } = useRotaryDrag(value / 100,
    next => onChange(clampPercent(next * 100)), { travel: 100 / .65, fineTravel: 500, incremental: true, disabled });
  const hintId = useId();
  function handleKey(event: KeyboardEvent<HTMLDivElement>) {
    const next = macroKeyboardValue(event.key, value, event.shiftKey, defaultValue);
    if (next === undefined) return;
    event.preventDefault();
    onChange(next);
  }

  return <section className={`organic-macro${dragging ? ' is-dragging' : ''}`} title={hint}>
    <div className="organic-macro-hit" role="slider" tabIndex={disabled ? -1 : 0}
      aria-label={label} aria-describedby={hintId} aria-disabled={disabled}
      aria-orientation="vertical" aria-valuemin={0} aria-valuemax={100}
      aria-valuenow={value} aria-valuetext={`${value} percent`}
      {...handlers}
      onDoubleClick={() => { if (!disabled) onChange(clampPercent(defaultValue)); }}
      onKeyDown={event => { if (!disabled) handleKey(event); }}>
      <RotaryArtwork mineral material={material} tint={tint} fraction={value / 100} />
    </div>
    <div className="organic-macro-reading">
      <h3 title={label}>{label}</h3>
      <span className="organic-macro-value">{value.toString().padStart(2, '0')}<small>%</small></span>
    </div>
    <p id={hintId} className="organic-macro-targets" title={targets.join(' · ')}>
      {targets.length ? targets.join(' · ') : 'No active mapping'}
    </p>
  </section>;
}
