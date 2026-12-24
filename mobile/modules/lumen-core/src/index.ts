import { requireNativeModule } from 'expo';

/** A built-in film. halation and bloom are the film's own amounts, 0..100. */
export type Film = { key: string; name: string; category: string; iso: number; halation: number; bloom: number };

/** Lumen Desk's C++ render core (repo core/, built by android/CMakeLists.txt). Needs a dev build, not Expo Go. */
type LumenCore = {
  films(): Film[];
  /** The film's colour table as 33 x 1089 RGBA pixels: the `cube` child of film/instant.ts. */
  table(film: string): Uint8Array;
  /**
   * Develops a photo file into an upright sRGB JPEG, one at a time on a background thread.
   * film: a key from films(), or '' for none. grade: the desktop's control ticks (core/controls.inc).
   * raw: the DNG taken together with the photo. It is developed instead, at the photo's size, brightness and
   * orientation; zoom is the camera's when it was taken, because RAW always holds the whole sensor.
   */
  develop(input: string, output: string, film: string, grade: Record<string, number>, maxSide: number, raw?: string, zoom?: number):
    Promise<{ width: number; height: number; ms: number }>;
  /** Opens Android's share sheet for these photo files. */
  share(photos: string[]): void;
};

export default requireNativeModule<LumenCore>('LumenCore');
