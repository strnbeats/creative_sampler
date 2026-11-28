import type { RotaryMaterial } from './RotaryArtwork';

// Engraved ribbons catch the stationary key light as the material underneath moves.
// Paired strokes describe the wall of the cut and its polished lip.
const cuts: Record<RotaryMaterial, string> = {
  air: 'M13 111C39 123 43 57 76 62S122 91 156 27',
  heat: 'M12 128C45 90 65 105 64 77S88 78 98 58S122 55 152 29',
  motion: 'M4 68C29 31 46 46 66 80S102 119 118 82S143 58 161 68',
  grain: 'M20 112Q53 114 77 76T150 52',
  crush: 'M17 96H48V84H66V71H91V79H112V61H151',
  film: 'M12 108C51 88 90 101 157 52',
  chrome: 'M10 104C42 119 56 45 81 54S91 110 121 83S143 46 158 58',
  prism: 'M17 104L54 75L80 40L103 91L149 62',
  energy: 'M13 89H47L61 69L71 97L82 48L95 89H113L124 71L135 84H154',
  chaos: 'M11 102L59 82L52 70L87 57L84 81L115 61L112 73L153 50',
  space: 'M20 107C33 75 118 24 141 47C158 68 62 133 37 116C14 99 83 56 109 60',
  echo: 'M29 101L50 65L77 78L56 114ZM74 83L92 54L115 65L97 94ZM110 69L124 48L142 56L129 77Z',
};

export function SurfaceInlay({ material, ink, amount }: { material: RotaryMaterial; ink: string; amount: number }) {
  const stippled = material === 'grain' || material === 'film';
  return <g className="inlay" fill="none" strokeLinejoin="round" strokeLinecap="round">
    <g transform={`rotate(${(amount - .5) * 10} 84 80)`}>
      {[0, 1, 2, 3, 4].map(i => <g key={i}
        transform={`translate(0 ${(i - 2) * (2.4 + amount * 2)})`}
        strokeDasharray={stippled ? (material === 'grain' ? '.6 4 1.2 3' : '8 2 1 4') : undefined}>
        <path d={cuts[material]} stroke="#201b21" strokeWidth={i === 2 ? 3 : 1.4} opacity=".56" />
        <path d={cuts[material]} transform="translate(0 -.85)" stroke={ink}
          strokeWidth={i === 2 ? 1.8 : .8} opacity={1 - Math.abs(i - 2) * .16} />
      </g>)}
    </g>
  </g>;
}
