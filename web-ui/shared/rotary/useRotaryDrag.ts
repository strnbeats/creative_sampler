import { useRef, useState, type PointerEvent } from 'react';

const unit = (x: number) => Math.min(1, Math.max(0, x));

type DragOptions = { travel?: number; fineTravel?: number; incremental?: boolean; disabled?: boolean };

// Callers keep their own parameter units, response curves, steps and keyboard shortcuts.
export function useRotaryDrag(fraction: number, change: (next: number) => void, {
  travel = 150, fineTravel = travel, incremental = false, disabled = false,
}: DragOptions = {}) {
  const drag = useRef<{ id: number; y: number; fraction: number } | null>(null);
  const [dragging, setDragging] = useState(false);
  const finish = (event: PointerEvent<HTMLElement>) => {
    if (drag.current?.id !== event.pointerId) return;
    drag.current = null;
    setDragging(false);
    if (event.currentTarget.hasPointerCapture(event.pointerId))
      event.currentTarget.releasePointerCapture(event.pointerId);
  };
  return { dragging, handlers: {
    onPointerDown(event: PointerEvent<HTMLElement>) {
      if (disabled || event.button !== 0 || drag.current) return;
      event.preventDefault();
      event.currentTarget.focus({ preventScroll: true });
      event.currentTarget.setPointerCapture(event.pointerId);
      drag.current = { id: event.pointerId, y: event.clientY, fraction: unit(fraction) };
      setDragging(true);
    },
    onPointerMove(event: PointerEvent<HTMLElement>) {
      const start = drag.current;
      if (disabled || !start || start.id !== event.pointerId) return;
      const next = unit(start.fraction + (start.y - event.clientY) / (event.shiftKey ? fineTravel : travel));
      if (incremental) {
        start.y = event.clientY;
        start.fraction = next;
      }
      change(next);
    },
    onPointerUp: finish, onPointerCancel: finish, onLostPointerCapture: finish,
  } };
}
