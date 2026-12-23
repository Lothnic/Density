import { Alert, Linking, Platform } from 'react-native';
import { Album, requestPermissionsAsync } from 'expo-media-library';
import type { Shot } from '../film/roll';
import LumenCore from '../modules/lumen-core/src';

const ALBUM = 'Lumen';
const shotsText = (n: number) => (n === 1 ? '1 shot' : `${n} shots`);
const reason = (e: unknown) => (e instanceof Error ? e.message : String(e));

/** A yes/no question. Back, a tap outside and "no" all mean no. */
const ask = (title: string, message: string, yes: string, style: 'default' | 'destructive' = 'default') =>
  new Promise<boolean>(answer => Alert.alert(title, message, [
    { text: 'Cancel', style: 'cancel', onPress: () => answer(false) },
    { text: yes, style, onPress: () => answer(true) },
  ], { cancelable: true, onDismiss: () => answer(false) }));

/**
 * Copies shots into the phone's gallery (Pictures/Lumen). Failures are shown; the shots stay in the roll either way.
 * Returns what to tell the user, or null if nothing was saved.
 */
export async function saveToGallery(shots: Shot[], onProgress: (text: string) => void): Promise<string | null> {
  try {
    // From Android 11 an app may add its own photos without a permission. Before that it needs storage access.
    if (Number(Platform.Version) < 30) {
      const { granted, canAskAgain } = await requestPermissionsAsync(true);
      if (!granted) {
        const open = !canAskAgain && await ask('Lumen cannot save yet', 'Allow storage for Lumen in the phone settings, then save again.', 'Open settings');
        if (open) await Linking.openSettings();
        return null;
      }
    }
    let error: unknown;
    let saved = 0;
    for (const [i, shot] of shots.entries()) {
      if (shots.length > 1) onProgress(`Saving ${i + 1} of ${shots.length}…`);
      try {
        await Album.create(ALBUM, [shot.uri]); // adds to the album if it is already there
        saved++;
      } catch (e) {
        error = e;
      }
    }
    if (saved < shots.length)
      Alert.alert(`${shotsText(shots.length - saved)} not saved`, `${reason(error)}\n\nNothing was lost: every shot is still in the Film Roll.`);
    return saved ? `Saved ${shotsText(saved)} to your gallery, album ${ALBUM}` : null;
  } catch (e) {
    Alert.alert('Not saved', reason(e));
    return null;
  }
}

/** Opens Android's share sheet, one for all the shots. */
export async function share(shots: Shot[]) {
  try {
    LumenCore.share(shots.map(x => x.uri));
  } catch (e) {
    Alert.alert('Not shared', reason(e));
  }
}

/** Asks, then deletes. Returns whether anything was deleted. */
export async function deleteShots(shots: Shot[]): Promise<boolean> {
  const them = shots.length === 1 ? 'It is' : 'They are';
  if (!await ask(`Delete ${shotsText(shots.length)}?`,
    `${them} removed from the Film Roll for good. Copies saved to your gallery stay.`, `Delete ${shotsText(shots.length)}`, 'destructive')) return false;
  let error: unknown;
  let left = 0;
  for (const { file } of shots) {
    try {
      if (file.exists) file.delete();
    } catch (e) {
      error = e;
      left++;
    }
  }
  if (left) Alert.alert(`${shotsText(left)} not deleted`, reason(error));
  return left < shots.length;
}
