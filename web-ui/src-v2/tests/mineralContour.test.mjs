import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { test } from 'node:test';
import { contour } from '../../shared/rotary/mineralContour.ts';
import { rotaryMaterials } from '../app/factoryMacroModel.ts';

// Exercise the production SVG paths, including Crush's horizontal and vertical steps.
const artwork = readFileSync(new URL('../../shared/rotary/RotaryArtwork.tsx', import.meta.url), 'utf8');
const paths = new Map(Array.from(artwork.matchAll(/^  (\w+): \{\n    top:.*\n    outline: '([^']+)'/gm),
  ([, material, path]) => [material, path]));

test('all dial contours respond across the full range without discontinuities', () => {
  for (const material of rotaryMaterials) {
    const path = paths.get(material);
    assert.ok(path, material);
    let previous;
    for (let percent = 0; percent <= 100; percent++) {
      const shape = contour(path, material, percent / 100);
      assert.match(shape, /^M[\d. MLCHV]+Z$/);
      const points = shape.match(/[\d.]+/g).map(Number);
      assert.ok(points.every(v => v >= 2 && v <= 162), material);
      if (previous) {
        const delta = Math.max(...points.map((v, i) => Math.abs(v - previous[i])));
        assert.ok(delta > 0 && delta < 1.5, material + ' at ' + percent);
      }
      previous = points;
    }
  }
});
