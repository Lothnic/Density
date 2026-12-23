import { useEffect, useState } from 'react';
import { Image, View } from 'react-native';
import { C, PX } from '../theme';
import PixelBox from '../ui/PixelBox';
import PixelIcon from '../ui/PixelIcon';
import { SWATCH, swatchPixels } from './logic';
import { rgbaImage, tableOf, type Look } from './looks';

const pictures = new Map<string, string>(); // film -> PNG data URI

/** What a look does to one small scene. Made while the app is idle, one film at a time, so scrolling and the first frame don't wait. */
export default function Swatch({ look, width, selected }: { look: Look; width: number; selected: boolean }) {
  const [picture, setPicture] = useState(pictures.get(look.film));
  useEffect(() => {
    if (look.icon || picture) return;
    const id = requestIdleCallback(() => {
      if (!pictures.has(look.film)) {
        const image = rgbaImage(swatchPixels(tableOf(look.film)), SWATCH.width, SWATCH.height);
        if (image) pictures.set(look.film, `data:image/png;base64,${image.encodeToBase64()}`);
        image?.dispose();
      }
      setPicture(pictures.get(look.film));
    });
    return () => cancelIdleCallback(id);
  }, [look, picture]);

  const height = Math.round((width * SWATCH.height) / SWATCH.width);
  return (
    <PixelBox color={C.pressed} border={selected ? C.copper : C.pressed} style={{ width, height, padding: PX }}>
      {look.icon
        ? <View style={{ flex: 1, alignItems: 'center', justifyContent: 'center' }}><PixelIcon name={look.icon} color={selected ? C.heading : C.muted} px={3} /></View>
        : picture && <Image source={{ uri: picture }} style={{ flex: 1 }} resizeMode="stretch" fadeDuration={0} />}
    </PixelBox>
  );
}
