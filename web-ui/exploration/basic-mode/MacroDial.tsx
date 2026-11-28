import { useId, type KeyboardEvent } from 'react';

import { RotaryArtwork, type RotaryMaterial } from '../../shared/rotary/RotaryArtwork';
import { useRotaryDrag } from '../../shared/rotary/useRotaryDrag';

type Props = {
  material: RotaryMaterial;
  tint: string;
  label: string;
  value: number;
  defaultValue: number;
  mapping: readonly [string, string];
  disabled: boolean;
  onChange: (value: number) => void;
};

const clamp = (value: number) => Math.round(Math.min(100, Math.max(0, value)));

export function MacroDial({ material, tint, label, value, defaultValue, mapping, disabled, onChange }: Props) {
  const { handlers, dragging } = useRotaryDrag(value / 100, next => onChange(clamp(next * 100)),
    { travel: 100 / .65, fineTravel: 500, disabled });
  const hintId = useId();

  function handleKey(event: KeyboardEvent<HTMLDivElement>) {
    let next: number;
    const step = event.shiftKey ? 5 : 1;
    switch (event.key) {
      case 'ArrowUp': case 'ArrowRight': next = value + step; break;
      case 'ArrowDown': case 'ArrowLeft': next = value - step; break;
      case 'PageUp': next = value + 10; break;
      case 'PageDown': next = value - 10; break;
      case 'Home': next = 0; break;
      case 'End': next = 100; break;
      case 'Enter': next = defaultValue; break;
      default: return;
    }
    event.preventDefault();
    onChange(clamp(next));
  }

  return <section className={`macro ${dragging ? 'is-dragging' : ''}`}>
    <div className="macro-hit" role="slider" tabIndex={disabled ? -1 : 0}
      aria-label={label} aria-describedby={hintId} aria-disabled={disabled}
      aria-orientation="vertical" aria-valuemin={0} aria-valuemax={100}
      aria-valuenow={value} aria-valuetext={`${value} percent`}
      {...handlers}
      onDoubleClick={() => { if (!disabled) onChange(defaultValue); }}
      onKeyDown={event => { if (!disabled) handleKey(event); }}>
      <RotaryArtwork material={material} tint={tint} fraction={value / 100} />
    </div>
    <div className="macro-reading">
      <h3 title={label}>{label}</h3>
      <span className="macro-value">{value.toString().padStart(2, '0')}<small>%</small></span>
    </div>
    <p id={hintId} className="macro-mapping" title={mapping.join(' · ')}
      aria-label={`Maps to ${mapping.join(' and ')}. Enter resets to ${defaultValue} percent.`}>
      {mapping[0]} <span aria-hidden="true">·</span> {mapping[1]}
    </p>
  </section>;
}
