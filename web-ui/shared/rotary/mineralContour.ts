import type { RotaryMaterial } from './RotaryArtwork';

// Angular frequency, radial excursion and direction of the travelling wave.
const profiles = {
  heat: [5, .119, -1.32], grain: [8, .104, 1.48], motion: [4, .095, 1],
  space: [2, .116, -.87], chaos: [7, .13, 1], air: [3, .12, -1.19],
  prism: [5, .125, 1.21], echo: [4, .115, -.92], chrome: [3, .095, 1],
  energy: [9, .136, 1.53], film: [2, .105, 1.17],
} satisfies Record<Exclude<RotaryMaterial, 'crush'>, readonly number[]>;

// The face, clipping mask and rim share a contour. The scale stays stationary.
export function contour(path: string, material: RotaryMaterial, amount: number) {
  const phase = amount * 2 * Math.PI;
  if (material === 'crush') {
    // Move each step on its own axis. Keep the closing vertical edge aligned.
    return path.replace(/([HV])(\d+)/g, (_, axis, coordinate) => {
      if (axis === 'H' && coordinate === '36') return 'H36';
      const offset = (axis === 'H' ? 1 : -1) * phase * 1.6;
      return axis + (+coordinate + 3.8 * Math.sin(coordinate * .19 + offset)).toFixed(2);
    });
  }

  const [lobes, strength, speed] = profiles[material];
  return path.replace(/(\d+) (\d+)/g, (_, x, y) => {
    const dx = Number(x) - 84, dy = Number(y) - 80;
    const angle = Math.atan2(dy, dx);
    const wave = Math.sin(lobes * angle + phase * speed) * .7
      + Math.cos((lobes + 2) * angle - amount * 9) * .3;
    const scale = .96 + wave * strength;
    const bend = material === 'film' ? 6 * Math.sin(dy * .066 + phase * 1.4) : 0;
    return `${(84 + dx * scale + bend).toFixed(2)} ${(80 + dy * scale).toFixed(2)}`;
  });
}
