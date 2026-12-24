import { Directory, File, Paths } from 'expo-file-system';
import LumenCore, { type Film } from '../modules/lumen-core/src';

// The Film Roll: graded JPEGs in the app's own documents folder, newest first.
// File name carries the capture time and process: lumen-<ms>-<process>.jpg
// App-private: roll/export.ts copies shots to the phone's gallery or to other apps.
const dir = new Directory(Paths.document, 'film-roll');
// Camera originals waiting for the core: a JPEG, and beside it the DNG (about 25 MB) if the camera takes RAW.
// They are deleted only once the developed JPEG is in the roll.
const undeveloped = new Directory(Paths.document, 'undeveloped');
const MAX_SIDE = 2592; // ponytail: 5 MP; the core needs about 1 GB for 12 MP, which phones may not have to spare

/** Lumen Desk's grain scale. Its looks use 4, which is coarse on a phone screen: about 7 pixels a grain. */
export const GRAIN_SIZE = 2;

export type Shot = { uri: string; file: File; time: number; process: string };

function shotsIn(d: Directory): Shot[] {
  if (!d.exists) return [];
  return d
    .list()
    .filter((f): f is File => f instanceof File && f.name.endsWith('.jpg'))
    .map(file => {
      const [, ms, ...rest] = file.name.replace(/\.jpg$/, '').split('-');
      return { uri: file.uri, file, time: Number(ms), process: rest.join(' ') };
    })
    .sort((a, b) => b.time - a.time);
}

export const listRoll = () => shotsIn(dir);

/** The `count` newest camera originals still waiting for the core, to show while they develop. Read only. */
export const listDeveloping = (count: number) => shotsIn(undeveloped).slice(0, count);

/** What `keep` names a shot whose development failed. */
export const isUndeveloped = (shot: Shot) => shot.process === 'Undeveloped';

function shotName(process: string, time = Date.now()) {
  const slug = process.replace(/[^A-Za-z0-9]+/g, ' ').trim().replace(/ +/g, '-');
  return `lumen-${time}-${slug}.jpg`;
}

export async function addToRoll(jpeg: Uint8Array, process: string): Promise<void> {
  if (!dir.exists) dir.create();
  const file = new File(dir, shotName(process));
  file.create();
  await file.write(jpeg);
}

/**
 * Develops a camera photo with the C++ core. A DNG is developed from its RAW data, and from the JPEG beside it if that
 * can't be read. If nothing works, the camera's JPEG goes into the roll as it is. zoom: the camera's for this photo.
 */
export async function developToRoll(path: string, process: string, film: string, grade: Record<string, number>, zoom: number) {
  for (const d of [dir, undeveloped]) if (!d.exists) d.create();
  const name = shotName(process);
  const original = new File(undeveloped, name);
  new File(`file://${path.replace(/\.dng$/, '.jpg')}`).moveSync(original); // first: recoverUndeveloped needs it
  let raw: File | null = null;
  if (path.endsWith('.dng')) {
    raw = rawOf(original);
    new File(`file://${path}`).moveSync(raw);
  }
  const develop = (dng?: string) => LumenCore.develop(original.uri, new File(dir, name).uri, film, grade, MAX_SIDE, dng, zoom);
  try {
    const done = await (raw
      ? develop(raw.uri).catch(e => { console.warn('RAW not developed, using the JPEG', e); return develop(); })
      : develop());
    if (raw?.exists) raw.delete();
    original.delete();
    return done;
  } catch (e) {
    keep(original);
    throw e;
  }
}

/** Develops a kept shot with this film at the camera's starting settings, as a new shot beside it. The original stays. Returns the new shot's address. */
export async function developAgain(shot: Shot, film: Film): Promise<string> {
  const grade = { Mix: 100, Exposure: 0, Grain: 32, Size: GRAIN_SIZE, Halation: film.halation, Bloom: film.bloom };
  const { uri } = new File(dir, shotName(film.name, shot.time));
  await LumenCore.develop(shot.uri, uri, film.key, grade, MAX_SIDE);
  return uri;
}

const rawOf = (jpeg: File) => new File(undeveloped, jpeg.name.replace(/\.jpg$/, '.dng'));

function keep(original: File) {
  const raw = rawOf(original);
  if (raw.exists) raw.delete(); // ponytail: the kept JPEG can be developed again, its RAW can't
  original.moveSync(new File(dir, original.name.replace(/^(lumen-\d+)-.*$/, '$1-Undeveloped.jpg')));
}

/** Shots the app was closed (or killed) on before they were developed. Call before taking any. */
export function recoverUndeveloped() {
  try {
    if (!undeveloped.exists) return;
    if (!dir.exists) dir.create();
    for (const f of undeveloped.list()) if (f instanceof File && f.name.endsWith('.jpg')) keep(f);
  } catch (e) {
    console.warn('Undeveloped shots are still waiting', e);
  }
}
