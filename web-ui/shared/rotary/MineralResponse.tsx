import type { RotaryMaterial } from './RotaryArtwork';

const tau = 2 * Math.PI;
const particles = Array.from({ length: 28 }, (_, i) => ({
  phase: i * 2.39996, depth: (i * 37 % 29) / 29, drift: 1 + (i % 5) * .27,
}));

// A separate settling time for each inclusion keeps the layers from moving as one.
function driftStyle(x: number, y: number, depth: number, scale = 1) {
  return {
    transform: `translate(${x}px,${y}px) scale(${scale})`,
    transitionDuration: `${110 + Math.round(240 * depth)}ms`,
  };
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
    {(material === 'prism' || material === 'crush') && particles.slice(0, 9).map(({phase, depth, drift}, i) => {
      const stepped = material === 'crush';
      const slide = 13 * Math.sin(t * drift + phase);
      const x = 84 + (i % 3 - 1) * 32 + slide;
      const y = 80 + (Math.floor(i / 3) - 1) * 30 + (stepped ? 0 : 11 * Math.cos(t - phase));
      return <g key={i} className="mineral-inclusion" style={driftStyle(x, y, depth)}>
        {stepped ? <>
          <rect x="-13" y="-6" width="26" height="12" fill="#051d32" opacity=".38" />
          <path d="M-13 6V-6H13" fill="none" stroke={ink} opacity=".68" />
          <rect x="-11" y="-4" width={5 + 16 * depth} height="8" fill={glow} />
        </> : <path d="M-18 17L-4 -21L21 -6Z" fill={i % 2 ? glow : '#130b43'}
          fillOpacity=".42" stroke={ink} strokeOpacity={.36 + .31 * Math.cos(t * drift + phase)} />}
      </g>;
    })}
    {material === 'energy' && [0, 1, 2].map(i => {
      const points = Array.from({length: 12}, (_, j) => {
        const y = 80 + Math.sin(j * .58 + t + i) * 24 + Math.cos(j * 3.7 - t * 3 + i) * (4 + 8 * amount);
        return `${18 + 12 * j},${y}`;
      }).join(' ');
      return <g key={i} fill="none" strokeLinejoin="round" opacity={.8 - i * .23}>
        <polyline points={points} stroke="#b174ff" strokeWidth="5" opacity=".42" />
        <polyline points={points} stroke={ink} strokeWidth="1.1" />
      </g>;
    })}
    {(material === 'heat' || material === 'energy' || material === 'film') &&
      <g className="mineral-light" style={{ opacity: `calc(${.1 + amount * .72} + .32 * var(--activity))` }}>
        {particles.slice(0, 4).map(({phase, drift}, i) =>
          <ellipse key={i} className="mineral-inclusion" style={driftStyle(
            84 + 36 * Math.sin(phase + t * .85),
            material === 'heat' ? 114 - 59 * amount + 13 * Math.sin(t * drift) : 80 + 32 * Math.cos(t + phase),
            i / 4)}
            rx={material === 'film' ? 9 : 17 + amount * 18} ry={material === 'film' ? 79 : 14 + i * 6} fill={glow}/>)}
      </g>}
    {(material === 'grain' || material === 'space' || material === 'heat') &&
      particles.map(({phase, depth, drift}, i) => {
        const a = phase + t * drift * .55;
        const radius = 11 + depth * (21 + amount * 31);
        const x = 84 + Math.cos(a) * radius;
        const y = material === 'heat' ? 126 - amount * 77 + Math.sin(phase) * 23
          : 80 + Math.sin(a) * radius * (material === 'space' ? .48 : 1);
        const large = i % 6 === 0;
        const radiusPx = large ? (material === 'space' ? 8 : 6) : .65 + depth;
        return <circle key={i} className="mineral-inclusion" style={driftStyle(x, y, depth)}
          r={radiusPx} fill={large ? (material === 'space' ? bubble : glow) : ink}
          opacity={.62 + .35 * Math.sin(a * 2)} />;
      })}
    {material === 'echo' && [0, 1, 2, 3].map(i => {
      const progress = (amount * 1.65 + i / 4) % 1;
      return <g key={i} className="mineral-inclusion" style={driftStyle(
        84 + 18 * Math.sin(t + i * .56), 80 + 13 * Math.cos(t * 1.3 + i * .56), i / 4)}
        opacity={.8 * Math.sin(progress * Math.PI)}>
        <circle r={5 + 58 * progress} fill="none" stroke={ink} strokeWidth={2 - progress} />
        <circle cx={5 + 58 * progress} r="7" fill={glow} />
      </g>;
    })}
  </>;
}
