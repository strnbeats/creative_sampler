import type { KeyboardEvent } from 'react';
import { ParameterArtwork, type RotaryParameter } from '../../shared/rotary/RotaryArtwork';
import { useRotaryDrag } from '../../shared/rotary/useRotaryDrag';
import { Label, Value } from './Typography';

export type RotaryControlProps = {
  label: string;
  parameter?: RotaryParameter;
  value: number;
  min: number;
  max: number;
  step?: number;
  accent?: 'violet' | 'mint' | 'amber';
  formatValue?: (value: number) => string;
  onChange?: (value: number) => void;
  disabled?: boolean;
  readOnly?: boolean;
};

const clamp = (value: number, min: number, max: number) => Math.min(max, Math.max(min, value));

export function RotaryControl({ label, parameter = 'volume', value, min, max, step = 0.01, accent = 'violet', formatValue,
  onChange, disabled = false, readOnly = false }: RotaryControlProps) {
  const fraction = max > min ? clamp((value - min) / (max - min), 0, 1) : 0;
  const formatted = formatValue?.(value) ?? value.toFixed(2);

  const { handlers, dragging } = useRotaryDrag(fraction,
    next => onChange?.(clamp(Math.round((min + next * (max - min)) / step) * step, min, max)),
    { incremental: true, disabled: disabled || readOnly || !onChange });

  const handleKeyDown = (event: KeyboardEvent<HTMLButtonElement>) => {
    if (!onChange || disabled || readOnly) return;
    const increments: Record<string, number> = { ArrowUp: step, ArrowRight: step, ArrowDown: -step, ArrowLeft: -step,
      PageUp: step * 10, PageDown: -step * 10, Home: min - value, End: max - value };
    const increment = increments[event.key];
    if (increment === undefined) return;
    event.preventDefault();
    onChange(clamp(Math.round((value + increment) / step) * step, min, max));
  };

  return <div className={`cs-rotary cs-rotary--${accent}${disabled ? ' is-disabled' : ''}${readOnly ? ' is-readonly' : ''}`}>
    <button className={`cs-rotary__face${dragging ? ' is-dragging' : ''}`} type="button" role="slider"
      aria-label={label} aria-valuemin={min} aria-valuemax={max} aria-valuenow={value}
      aria-valuetext={formatted} aria-disabled={disabled} aria-readonly={readOnly} disabled={disabled}
      {...handlers} onKeyDown={handleKeyDown}>
      <ParameterArtwork parameter={parameter} fraction={fraction} bipolar={min < 0 && max === -min} />
    </button>
    <Value className="cs-rotary__value">{formatted}</Value>
    <Label className="cs-rotary__label">{label}</Label>
  </div>;
}
