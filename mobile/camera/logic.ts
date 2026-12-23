// The camera screen's pure parts: no native imports, so `node camera/logic.check.mts` can run them.

export type Flash = 'off' | 'auto' | 'on';
export const FLASHES: Flash[] = ['off', 'auto', 'on'];
export const TIMERS = [0, 3, 10]; // seconds
export const EV = 1; // the second control. Stored in tenths, -20..20 (±2.0 stops); the others are 0..100 %
export const range = (control: number) => (control === EV ? [-20, 20] : [0, 100]) as [number, number];

export type Saved = {
  look: string;
  /** Per look id, only the looks whose controls were moved. */
  values: Record<string, number[]>;
  /** Look ids, last shot first. */
  recent: string[];
  flash: Flash;
  timer: number;
  grid: boolean;
  /** The selfie camera. */
  front: boolean;
};

/** Reads the saved file. Anything missing, damaged or from another version falls back to its default. */
export function parseSaved(text: string, ids: string[]): Saved {
  let raw: any;
  try { raw = JSON.parse(text); } catch { /* first run, or half a file */ }
  raw ??= {};
  const known = (id: unknown): id is string => ids.includes(id as string);
  const inRange = (v: unknown, k: number) => Number.isInteger(v) && (v as number) >= range(k)[0] && (v as number) <= range(k)[1];
  return {
    look: known(raw.look) ? raw.look : ids[0],
    values: Object.fromEntries(Object.entries(raw.values ?? {}).filter(([id, v]) => known(id) && Array.isArray(v) && v.length === 4 && v.every(inRange))) as Record<string, number[]>,
    recent: Array.isArray(raw.recent) ? raw.recent.filter(known) : [],
    flash: FLASHES.includes(raw.flash) ? raw.flash : 'off',
    timer: TIMERS.includes(raw.timer) ? raw.timer : 0,
    grid: raw.grid === true,
    front: raw.front === true,
  };
}

/** The item after (or before) `x`, going round at the ends. */
export function after<T>(list: readonly T[], x: T, step = 1): T {
  return list[(list.indexOf(x) + step + list.length) % list.length];
}

// The swatch: a 16 x 10 pixel landscape with a person in it, so skin, sky, leaves, a strong red,
// greys and highlights all show what a film does to them. Each letter is one colour.
const SCENE = [
  'aaaaaaaaaaaaaaaa',
  'aaawwaaaaaaaaaaa',
  'bbwwwwbbbbbhhhbb',
  'bbbbbbbbmbbhffbb',
  'cccccccmmmchffcc',
  'cccrrcmmnmmcfccc',
  'ccrrrrmnnnnRRRcc',
  'ggwdwwglllgRRRRg',
  'ggwdwwgllllRRRRl',
  'kkkkggglllkRRRRk',
];
const INK: Record<string, [number, number, number]> = {
  a: [74, 132, 196], b: [126, 176, 220], c: [214, 218, 206], w: [246, 240, 226], h: [66, 44, 32], f: [224, 172, 140],
  m: [128, 134, 146], n: [92, 98, 110], r: [176, 84, 58], R: [206, 48, 52], d: [70, 58, 52], g: [104, 146, 66], l: [58, 100, 50], k: [34, 40, 30],
};
const CELL = 8; // drawn large, so the phone's smoothing doesn't blur the pixels
export const SWATCH = { width: SCENE[0].length * CELL, height: SCENE.length * CELL };

/** The scene through a film's 33 x 1089 RGBA table (red across, then green, then blue: film/instant.ts), as RGBA. */
export function swatchPixels(table: Uint8Array): Uint8Array {
  const out = new Uint8Array(SWATCH.width * SWATCH.height * 4);
  const graded = Object.fromEntries(Object.entries(INK).map(([k, rgb]) => {
    const [r, g, b] = rgb.map(v => Math.round((v / 255) * 32)); // nearest entry: enough for a swatch
    const at = ((b * 33 + g) * 33 + r) * 4;
    return [k, table.subarray(at, at + 4)];
  }));
  for (let y = 0, o = 0; y < SWATCH.height; y++)
    for (let x = 0; x < SWATCH.width; x++, o += 4) out.set(graded[SCENE[Math.floor(y / CELL)][Math.floor(x / CELL)]], o);
  return out;
}
