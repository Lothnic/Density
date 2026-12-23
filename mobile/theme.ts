// Lumen Desk's dark palette and pixel style (app/qml/Theme.qml), for the phone. The app is dark only.
// Sage marks what is active, salmon is the main action, copper draws headings and the chosen film.
// The area around a photo stays neutral grey, because colour judgement needs it.
export const C = {
  canvas: '#0d0d0d', window: '#0b0a09', panel: '#100e0d', raised: '#1a1715', pressed: '#272220',
  border: '#221d1a', line: '#7a685d',
  text: '#fbf7f4', muted: '#e2cbc4', faint: '#c0a89e',
  accent: '#6c9a8b', accentText: '#13201b', accentSoft: '#16241f', accentInk: '#9dc6b8',
  secondary: '#e8998d', secondaryText: '#2a1712',
  copper: '#c98a55', heading: '#dea374', error: '#f2877b',
} as const;
/** One "pixel" of the pixel style. Corners are stepped, never rounded. */
export const PX = 2;
/** Display only: the wordmark (Silkscreen) and large titles (Pixelify Sans, ligatures off). Everything else is the system font. */
export const FONT = { wordmark: 'Silkscreen', title: 'PixelifySans' } as const;
/** Smallest touch target, dp. */
export const TOUCH = 48;
