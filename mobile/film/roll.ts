import { Directory, File, Paths } from 'expo-file-system';

// The Film Roll: graded JPEGs in the app's own documents folder, newest first.
// File name carries the capture time and process: lumen-<ms>-<process>.jpg
// ponytail: app-private storage only; add a "save to phone gallery" export if shots need to leave the app.
const dir = new Directory(Paths.document, 'film-roll');

export type Shot = { uri: string; file: File; time: number; process: string };

export function listRoll(): Shot[] {
  if (!dir.exists) return [];
  return dir
    .list()
    .filter((f): f is File => f instanceof File && f.name.endsWith('.jpg'))
    .map(file => {
      const [, ms, ...rest] = file.name.replace(/\.jpg$/, '').split('-');
      return { uri: file.uri, file, time: Number(ms), process: rest.join(' ') };
    })
    .sort((a, b) => b.time - a.time);
}

export async function addToRoll(jpeg: Uint8Array, process: string): Promise<void> {
  if (!dir.exists) dir.create();
  const slug = process.replace(/[^A-Za-z0-9]+/g, ' ').trim().replace(/ +/g, '-');
  const file = new File(dir, `lumen-${Date.now()}-${slug}.jpg`);
  file.create();
  await file.write(jpeg);
}
