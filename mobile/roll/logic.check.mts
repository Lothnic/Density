// Run with: node roll/logic.check.mts
// @ts-nocheck: Node runs this file; the app's TypeScript setup has no Node types.
import assert from 'node:assert/strict';
import { dayName, reach, restPage, toRows } from './logic.ts';

const at = (...a) => new Date(...a).getTime();
const now = at(2026, 0, 2, 9);
assert.equal(dayName(at(2026, 0, 2, 0, 1), now), 'Today');
assert.equal(dayName(at(2026, 0, 1, 23, 59), now), 'Yesterday');
assert.match(dayName(at(2025, 11, 31, 23), now), /2025/);
assert.doesNotMatch(dayName(at(2026, 0, 2), at(2026, 5, 1)), /2026/);

const shot = (time, i) => ({ time, file: { name: `lumen-${time}-${i}.jpg` } });
const shots = [now, now - 1, now - 2, now - 3, at(2026, 0, 1, 12)].map(shot);
const rows = toRows(shots, 3, now);
assert.deepEqual(rows.map(r => ('day' in r ? `${r.day} ${r.count}` : r.shots.length)), ['Today 4', 3, 1, 'Yesterday 1', 1]);
assert.deepEqual(rows.flatMap(r => ('day' in r ? [] : r.shots)), shots); // every shot once, in order
assert.equal(new Set(rows.map(r => r.key)).size, rows.length);
assert.deepEqual(toRows([], 3), []);

// A 3:4 photo in a 360 x 640 view is 360 x 480: nothing to drag until it is larger than the view.
assert.deepEqual(reach(3 / 4, 1, 360, 640), { x: 0, y: 0 });
assert.deepEqual(reach(3 / 4, 2, 360, 640), { x: 180, y: 160 });
assert.deepEqual(reach(4 / 3, 2, 360, 640), { x: 180, y: 0 });
assert.deepEqual(reach(1 / 3, 1, 360, 640), { x: 0, y: 0 });

assert.equal(restPage(2, 2.3, 0, 5), 2);     // let go early: back
assert.equal(restPage(2, 2.6, 0, 5), 3);     // past half: on
assert.equal(restPage(2, 2.1, 900, 5), 3);   // flick
assert.equal(restPage(2, 2.1, -900, 5), 1);
assert.equal(restPage(4, 4.2, 900, 5), 4);   // the ends hold
assert.equal(restPage(0, -0.2, -900, 5), 0);
assert.equal(restPage(2.4, 2.9, 900, 5), 3); // caught while still sliding: one page at most
console.log('roll logic: ok');
