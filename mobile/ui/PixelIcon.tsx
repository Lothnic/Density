import { View } from 'react-native';
import { C, PX } from '../theme';

// 8 x 8 icons, `#` is a filled cell. The first block is app/qml/PixelIcon.qml's own set.
const GLYPHS = {
  undo: '..#..... .##..... ######.. .##...#. ..#...#. ......#. ..####.. ........',
  more: '........ ........ ........ ##.##.## ##.##.## ........ ........ ........',
  right: '..#..... ..##.... ...##... ....##.. ...##... ..##.... ..#..... ........',
  down: '........ #......# ##....## .##..##. ..####.. ...##... ........ ........',
  up: '........ ...##... ..####.. .##..##. ##....## #......# ........ ........',
  eye: '........ ..####.. .#....#. #..##..# #..##..# .#....#. ..####.. ........',
  export: '...##... ..####.. .#.##.#. ...##... ...##... #......# #......# ########',
  folder: '........ ###..... #..####. #......# #......# #......# ######## ........',
  check: '........ ......## .....##. #...##.. ##.##... .###.... ..#..... ........',

  left: '.....#.. ....##.. ...##... ..##.... ...##... ....##.. .....#.. ........',
  close: '##....## ###..### .######. ..####.. ..####.. .######. ###..### ##....##',
  flash: '....##.. ...##... ..##.... .######. ....##.. ...##... ..##.... ..#.....',
  timer: '..####.. ...##... ..####.. .#.#..#. #..#...# #..##..# .#....#. ..####..',
  grid: '..#..#.. ..#..#.. ######## ..#..#.. ..#..#.. ######## ..#..#.. ..#..#..',
  flip: '..#..... .######. ..#....# #......# #......# #....#.. .######. .....#..',
  list: '##.##### ##.##### ........ ##.##### ##.##### ........ ##.##### ##.#####',
  star: '...##... ...##... ######## .######. ..####.. ..####.. .##..##. .#....#.',
  camera: '..####.. ######## #......# #..##..# #.#..#.# #..##..# #......# ########',
  save: '...##... ...##... ...##... .######. ..####.. ...##... #......# ########',
  trash: '..####.. ######## ........ .######. .#.##.#. .#.##.#. .#.##.#. .######.',
  sun: '...##... #......# ..####.. #.####.# #.####.# ..####.. #......# ...##...',
  tube: '.#....#. ..#..#.. ######## #......# #......# #......# #......# ########',
  info: '...##... ...##... ........ ..###... ...##... ...##... ..####.. ........',
} as const;
export type IconName = keyof typeof GLYPHS;

// Each row as runs of filled cells, so an icon is about a dozen views.
const runs = Object.fromEntries(Object.entries(GLYPHS).map(([name, g]) => [name,
  g.split(' ').flatMap((row, y) => [...row.matchAll(/#+/g)].map(m => ({ x: m.index, y, n: m[0].length })))])) as Record<IconName, { x: number; y: number; n: number }[]>;

/** A decorative icon, 16 dp at the default size. The control around it carries the accessibility label. */
export default function PixelIcon({ name, color = C.text, px = PX }: { name: IconName; color?: string; px?: number }) {
  return (
    <View style={{ width: 8 * px, height: 8 * px }} pointerEvents="none" importantForAccessibility="no-hide-descendants">
      {runs[name].map(({ x, y, n }) => (
        <View key={`${x}.${y}`} style={{ position: 'absolute', left: x * px, top: y * px, width: n * px, height: px, backgroundColor: color }} />
      ))}
    </View>
  );
}
