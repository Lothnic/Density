import type { ReactNode } from 'react';
import { StyleSheet, View, type StyleProp, type ViewStyle } from 'react-native';
import { C, PX } from '../theme';

/** Fills its parent with a colour, one pixel cut from each corner. Three strips that never overlap, so a translucent colour stays even. */
function Notched({ color, inset = 0 }: { color: string; inset?: number }) {
  return (
    <View pointerEvents="none" style={{ position: 'absolute', top: inset, left: inset, right: inset, bottom: inset }}>
      <View style={{ height: PX, marginHorizontal: PX, backgroundColor: color }} />
      <View style={{ flex: 1, backgroundColor: color }} />
      <View style={{ height: PX, marginHorizontal: PX, backgroundColor: color }} />
    </View>
  );
}

type Props = {
  children?: ReactNode;
  /** Fill. Use an opaque colour when there is a border: the border is drawn under it. */
  color?: string;
  /** Border colour, or null for none. */
  border?: string | null;
  /** Hard shadow, down and right by one pixel. */
  shadow?: boolean;
  style?: StyleProp<ViewStyle>;
};

/** The desktop's PixelBox: stepped corners, a crisp 2 dp border, an optional hard shadow. Lay out children with `style`. */
export default function PixelBox({ children, color = C.raised, border = C.line, shadow = false, style }: Props) {
  return (
    <View style={style}>
      {shadow && <View pointerEvents="none" style={[StyleSheet.absoluteFill, { transform: [{ translateX: PX }, { translateY: PX }] }]}><Notched color="#000000" /></View>}
      {border && <Notched color={border} />}
      <Notched color={color} inset={border ? PX : 0} />
      {children}
    </View>
  );
}
