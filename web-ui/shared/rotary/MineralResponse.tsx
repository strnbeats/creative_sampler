import type { RotaryMaterial } from './RotaryArtwork';

const tau = 2 * Math.PI;
const particles = Array.from({ length: 28 }, (_, i) => ({
  phase: i * 2.39996, depth: (i * 37 % 29) / 29, drift: 1 + (i % 5) * .27,
}));

// Only these three silhouettes consist entirely of absolute coordinate pairs.
// Deform the clip, rim and skirt together, leaving the calibrated scale fixed.
export function contour(path: string, material: RotaryMaterial, amount: number) {
  if (material !== 'chaos' && material !== 'chrome' && material !== 'motion') return path;
  const lobes = material === 'chaos' ? 7 : material === 'chrome' ? 3 : 4;
  return path.replace(/(\d+) (\d+)/g, (_, x, y) => {
    const dx = Number(x) - 84, dy = Number(y) - 80;
    const angle = Math.atan2(dy, dx);
    const wave = Math.sin(lobes * angle + amount * tau) * .7
      + Math.cos((lobes + 2) * angle - amount * 9) * .3;
    const scale = .96 + wave * (material === 'chaos' ? .13 : .095);
    return `${(84 + dx * scale).toFixed(2)} ${(80 + dy * scale).toFixed(2)}`;
  });
}

export function MineralResponse({ material, amount, id, ink }: {
  material: RotaryMaterial; amount: number; id: string; ink: string;
}) {
  const t = amount * tau;
  const glow = `url(#${id}-bloom)`;
  const bubble = `url(#${id}-bubble)`;
  const color = material === 'heat' ? '#ff4a0c' : material === 'energy' ? '#8740ff' : ink;
  const liquid = material === 'air' || material === 'motion' || material === 'chrome';
  return <>
    <defs>
      <radialGradient id={`${id}-bloom`}>
        <stop stopColor="#fff9ce"/><stop offset=".23" stopColor={ink} stopOpacity=".87"/>
        <stop offset=".54" stopColor={color} stopOpacity=".58"/><stop offset="1" stopColor={color} stopOpacity="0"/>
      </radialGradient>
      <radialGradient id={`${id}-bubble`} cx=".65" cy=".72" r=".75">
        <stop stopColor={ink} stopOpacity=".88"/><stop offset=".37" stopColor={ink} stopOpacity=".17"/>
        <stop offset=".8" stopColor="#081530" stopOpacity=".84"/><stop offset="1" stopColor={ink} stopOpacity=".9"/>
      </radialGradient>
    </defs>
    {liquid && particles.slice(0, 15).map(({ phase, depth, drift }, i) => {
      const r = i < 3 ? 10 - i * 2 : 1 + depth * 3;
      const x = 84 + 35 * Math.cos(phase) + 10 * Math.sin(t * drift + phase);
      const y = material === 'air' ? 108 - amount * (30 + depth * 42) + 19 * Math.sin(phase)
        : 80 + 34 * Math.sin(phase) + 13 * Math.cos(phase - t * drift);
      return <g key={i} className="mineral-bead" style={{
        transform: `translate(${x}px,${y}px) scale(${r * (.9 + .17 * Math.sin(phase + t))})`,
        transitionDuration: `${120 + Math.round(300 * depth)}ms`,
      }}>
        <circle r="1" fill={bubble} stroke={ink} strokeWidth=".055" />
        <ellipse cx="-.38" cy="-.56" rx=".23" ry=".11" fill="white" transform="rotate(-32 -.38 -.56)" />
        <circle cx="-.68" cy="-.23" r=".07" fill="white" />
      </g>;
    })}
    {(material === 'heat' || material === 'energy' || material === 'film') &&
      <g className="mineral-light" style={{ opacity: `calc(${.1 + amount * .72} + .32 * var(--activity))` }}>
        {particles.slice(0, 4).map(({phase, drift}, i) =>
          <ellipse key={i} cx={84 + 36 * Math.sin(phase + t * .6)}
            cy={material === 'heat' ? 114 - 59 * amount + 13 * Math.sin(t * drift) : 80 + 32 * Math.cos(t + phase)}
            rx={material === 'film' ? 9 : 17 + amount * 18} ry={material === 'film' ? 79 : 14 + i * 6} fill={glow}/>)}
      </g>}
    {(material === 'grain' || material === 'space' || material === 'heat') &&
      particles.map(({phase, depth, drift}, i) => {
        const a = phase + t * drift * .55;
        const radius = 11 + depth * (21 + amount * 31);
        const x = 84 + Math.cos(a) * radius;
        const y = material === 'heat' ? 126 - amount * 77 + Math.sin(phase) * 23
          : 80 + Math.sin(a) * radius * (material === 'space' ? .48 : 1);
        return <circle key={i} cx={x} cy={y} r={i % 6 === 0 ? 6 : .65 + depth}
          fill={i % 6 === 0 ? glow : ink} opacity={.62 + .35 * Math.sin(a * 2)} />;
      })}
    {material === 'echo' && [0, 1, 2, 3].map(i => {
      const progress = (amount * 1.65 + i / 4) % 1;
      return <circle key={i} cx="76" cy="84" r={5 + 58 * progress} fill="none" stroke={ink}
        strokeWidth={2 - progress} opacity={.67 * Math.sin(progress * Math.PI)} />;
    })}
  </>;
}
