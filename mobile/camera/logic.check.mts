// Run: node camera/logic.check.mts
// @ts-nocheck: Node runs this file; the app's TypeScript setup has no Node types.
import assert from 'node:assert/strict';
import { after, parseSaved, SWATCH, swatchPixels } from './logic.ts';

const ids = ['film:A', 'film:B', 'tube:'];
const fresh = parseSaved('', ids);
assert.deepEqual(fresh, { look: 'film:A', values: {}, recent: [], flash: 'off', timer: 0, grid: false, front: false });
assert.deepEqual(parseSaved('{"look":"film:A","val', ids), fresh, 'half a file');
assert.deepEqual(parseSaved('null', ids), fresh);
const good = { look: 'tube:', values: { 'film:B': [100, -20, 0, 15] }, recent: ['film:B'], flash: 'auto', timer: 3, grid: true, front: true };
assert.deepEqual(parseSaved(JSON.stringify(good), ids), good, 'round trip');
const bad = parseSaved(JSON.stringify({
  look: 'film:GONE', recent: ['film:GONE', 'film:B'], flash: 'strobe', timer: 5, grid: 'yes', front: 1,
  values: { 'film:GONE': [1, 1, 1, 1], 'film:A': [100, 21, 0, 0], 'film:B': [100, 0, 0], 'tube:': [1, null, 1, 1] },
}), ids);
assert.deepEqual(bad, { ...fresh, recent: ['film:B'] });

assert.equal(after(ids, 'tube:'), 'film:A');
assert.equal(after(ids, 'film:A', -1), 'tube:');

// A table that returns its input must give the scene's own colours, to within half a table step.
const same = new Uint8Array(33 * 1089 * 4).fill(255);
for (let b = 0, o = 0; b < 33; b++) for (let g = 0; g < 33; g++) for (let r = 0; r < 33; r++, o += 4)
  same.set([r, g, b].map(v => Math.round((v / 32) * 255)), o);
const px = swatchPixels(same);
assert.equal(px.length, SWATCH.width * SWATCH.height * 4);
[74, 132, 196, 255].forEach((v, i) => assert.ok(Math.abs(px[i] - v) <= 4, `sky channel ${i}: ${px[i]}`));
console.log('camera logic ok');
