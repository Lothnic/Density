// The Film Roll's arithmetic, free of React Native so `node roll/logic.check.mts` can run it.

export type Row<T> = { key: string; day: string; count: number } | { key: string; shots: T[] };

const midnight = (t: number) => new Date(t).setHours(0, 0, 0, 0);

/** Today, Yesterday, then "Wed 16 Dec", with the year once it is not this one. */
export function dayName(time: number, now = Date.now()): string {
  if (midnight(time) === midnight(now)) return 'Today';
  if (midnight(time) === midnight(midnight(now) - 1)) return 'Yesterday';
  const d = new Date(time);
  const year = d.getFullYear() === new Date(now).getFullYear() ? undefined : 'numeric';
  return d.toLocaleDateString(undefined, { weekday: 'short', day: 'numeric', month: 'short', year });
}

export const clock = (time: number) => new Date(time).toLocaleTimeString(undefined, { hour: '2-digit', minute: '2-digit' });

/** Shots (newest first) as a day heading, then strips of `columns` frames. */
export function toRows<T extends { time: number; file: { name: string } }>(shots: T[], columns: number, now = Date.now()): Row<T>[] {
  const rows: Row<T>[] = [];
  for (let i = 0; i < shots.length;) {
    const day = midnight(shots[i].time);
    let end = i + 1; // always past i, even if a file name carries no time
    while (end < shots.length && midnight(shots[end].time) === day) end++;
    rows.push({ key: `day ${day}`, day: dayName(shots[i].time, now), count: end - i });
    for (; i < end; i += columns) rows.push({ key: shots[i].file.name, shots: shots.slice(i, Math.min(i + columns, end)) });
    i = end;
  }
  return rows;
}

export function clamp(v: number, low: number, high: number) {
  'worklet';
  return Math.min(Math.max(v, low), high);
}

/** How far a photo of this shape (width / height), fitted into the view and then zoomed, can be dragged each way. */
export function reach(aspect: number, zoom: number, width: number, height: number) {
  'worklet';
  const w = Math.min(width, height * aspect);
  return { x: Math.max(0, (w * zoom - width) / 2), y: Math.max(0, ((w / aspect) * zoom - height) / 2) };
}

/** The page to rest on after a swipe that began at `from` and was let go at `at` (both in pages), `speed` in dp/s towards the next page. */
export function restPage(from: number, at: number, speed: number, pages: number) {
  'worklet';
  const start = Math.round(from);
  const page = Math.abs(speed) > 400 ? start + Math.sign(speed) : Math.round(at);
  return clamp(clamp(page, start - 1, start + 1), 0, pages - 1);
}
