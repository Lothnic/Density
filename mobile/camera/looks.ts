import { AlphaType, ColorType, Skia } from '@shopify/react-native-skia';
import LumenCore from '../modules/lumen-core/src';
import type { IconName } from '../ui/PixelIcon';

// film and physical are developed by the core from a full photo. Daylight and Tube exist only as
// viewfinder shaders (Tube needs the frames before it), so their shots are the viewfinder's own frame.
export type Look = {
  /** Names the look in the saved file. */
  id: string;
  name: string; group: string; detail: string;
  kind: 'film' | 'physical' | 'daylight' | 'tube';
  film: string; bloom: number; initial: number[];
  /** Shown instead of a swatch by looks that have no table. */
  icon?: IconName;
};

export const LOOKS: Look[] = LumenCore.films().map(f => {
  const [group, detail = ''] = f.category.split(' · ');
  return { id: `film:${f.key}`, name: f.name, group, detail, kind: 'film', film: f.key, bloom: f.bloom, initial: [100, 0, 32, f.halation] };
});
const harvest = LOOKS.find(l => l.film === 'GOLD_200')!;
LOOKS.push(
  { ...harvest, id: 'physical', name: `${harvest.name} · Physical`, group: 'Special', detail: 'physical film model', kind: 'physical' },
  { id: 'daylight', name: 'Daylight', group: 'Special', detail: 'viewfinder size', kind: 'daylight', film: '', bloom: 0, initial: [100, 0, 32, 15], icon: 'sun' },
  { id: 'tube', name: 'Tube · Colour', group: 'Special', detail: 'video camera, viewfinder size', kind: 'tube', film: '', bloom: 0, initial: [65, 0, 40, 40], icon: 'tube' },
);
export const GROUPS = [...new Set(LOOKS.map(l => l.group))].map(title => ({ title, looks: LOOKS.filter(l => l.group === title) }));

// Controls and defaults from LumenCamera 0.3.0.
type Control = { name: string; hint: string };
const EXPOSURE = { name: 'EV', hint: 'Darker or brighter' };
const FILM: Control[] = [
  { name: 'Intensity', hint: 'How much of the film’s colour' }, EXPOSURE,
  { name: 'Grain', hint: 'Texture of the film' }, { name: 'Halo', hint: 'Glow around bright lights' },
];
const TUBE: Control[] = [
  { name: 'Traps', hint: 'How long light trails stay' }, EXPOSURE,
  { name: 'Beam', hint: 'Low: bright light smears' }, { name: 'Fatigue', hint: 'Bright light leaves a stain' },
];
export const controlsOf = (look: Look) => (look.kind === 'tube' ? TUBE : FILM);

const tables = new Map<string, Uint8Array>();
/** A film's 33 x 1089 RGBA table. The core parses a file for it, so each is read once, when first needed. */
export function tableOf(film: string) {
  let t = tables.get(film);
  if (!t) tables.set(film, (t = LumenCore.table(film)));
  return t;
}

export function rgbaImage(pixels: Uint8Array, width: number, height: number) {
  return Skia.Image.MakeImage({ width, height, colorType: ColorType.RGBA_8888, alphaType: AlphaType.Opaque }, Skia.Data.fromBytes(pixels), width * 4);
}
