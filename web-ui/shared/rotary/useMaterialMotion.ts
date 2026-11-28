import { useEffect, useLayoutEffect, useRef } from 'react';

// Only the painted layers receive inertia. The marker always reads the controlled value.
export function useMaterialMotion(amount: number) {
  const svg = useRef<SVGSVGElement>(null);
  const previous = useRef(amount);
  const lastChange = useRef(0);
  const frame = useRef(0);
  const velocity = useRef(0);

  useLayoutEffect(() => {
    const delta = amount - previous.current;
    previous.current = amount;
    const now = performance.now();
    const elapsed = Math.max(12, Math.min(150, now - lastChange.current));
    lastChange.current = now;
    if (!delta || !svg.current || window.matchMedia('(prefers-reduced-motion: reduce)').matches) return;
    velocity.current = Math.sign(delta) * Math.min(1, Math.abs(delta) * 400 / elapsed);
    if (frame.current) return;
    let lastFrame = now;
    const tick = (time: number) => {
      const node = svg.current;
      if (!node) return;
      velocity.current *= Math.exp(-Math.max(0, time - lastFrame) / 115);
      lastFrame = time;
      if (Math.abs(velocity.current) < .008) {
        node.style.removeProperty('--turn');
        node.style.removeProperty('--activity');
        frame.current = 0;
        return;
      }
      node.style.setProperty('--turn', velocity.current.toFixed(3));
      node.style.setProperty('--activity', Math.abs(velocity.current).toFixed(3));
      frame.current = requestAnimationFrame(tick);
    };
    frame.current = requestAnimationFrame(tick);
  }, [amount]);

  useEffect(() => () => { cancelAnimationFrame(frame.current); frame.current = 0; }, []);
  return svg;
}
