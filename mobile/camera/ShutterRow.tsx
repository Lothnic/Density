import { useEffect, useRef, useState, type ComponentProps, type ReactNode } from 'react';
import { Image, Pressable, StyleSheet, Text, View } from 'react-native';
import { useReducedMotion } from 'react-native-reanimated';
import { C, PX } from '../theme';
import PixelBox from '../ui/PixelBox';
import PixelIcon, { type IconName } from '../ui/PixelIcon';

type Props = {
  last: string | null; developing: number; busy: boolean; counting: boolean; original: boolean;
  onRoll: () => void; onFilms: () => void; onShoot: () => void; onOriginal: (on: boolean) => void; onFlip: () => void;
};

/** Everything a thumb needs: the roll, the films, the shutter, the original and the other camera. */
export default function ShutterRow({ last, developing, busy, counting, original, onRoll, onFilms, onShoot, onOriginal, onFlip }: Props) {
  const held = useRef(false);
  const roll = developing ? `Developing${developing > 1 ? ` ${developing}` : ''}` : 'Roll';
  return (
    <View style={s.row}>
      <Slot label={roll} active={developing > 0} disabled={busy || counting} onPress={onRoll}
        accessibilityLabel={developing ? `Film Roll, developing ${developing} ${developing > 1 ? 'shots' : 'shot'}` : 'Film Roll'}>
        <PixelBox color={C.raised} border={developing ? C.accent : C.line} style={{ width: 48, height: 48, padding: PX }}>
          {last ? <Image source={{ uri: last }} style={{ flex: 1 }} /> : <View style={s.empty}><PixelIcon name="folder" color={C.muted} /></View>}
          {developing > 0 && <Working />}
        </PixelBox>
      </Slot>
      <Slot icon="list" label="Films" onPress={onFilms} accessibilityLabel="All films" />

      <Pressable onPress={onShoot} disabled={busy} accessibilityRole="button" accessibilityLabel={counting ? 'Stop the timer' : 'Take photo'}
        accessibilityState={{ busy, disabled: busy }} style={{ opacity: busy ? 0.45 : 1 }}>
        {({ pressed }) => (
          <View style={s.shutter}>
            <Disc cells={19} color={C.text} />
            <Disc cells={16} color={C.canvas} />
            <Disc cells={pressed ? 12 : 14} color={C.secondary} />
            {counting && <PixelIcon name="close" color={C.secondaryText} px={3} />}
          </View>
        )}
      </Pressable>

      <Slot icon="eye" label="Original" active={original} accessibilityLabel="Original, without the film" accessibilityState={{ selected: original }}
        accessibilityHint="Tap to switch, or hold to compare"
        onPress={() => onOriginal(!original)} onLongPress={() => { held.current = true; onOriginal(true); }}
        onPressOut={() => { if (held.current) onOriginal(false); held.current = false; }} />
      <Slot icon="flip" label="Flip" disabled={busy} onPress={onFlip} accessibilityLabel="Switch camera" />
    </View>
  );
}

type SlotProps = Omit<ComponentProps<typeof Pressable>, 'children' | 'style'> & { icon?: IconName; label: string; active?: boolean; children?: ReactNode };
function Slot({ icon, label, active, children, disabled, ...press }: SlotProps) {
  return (
    <Pressable accessibilityRole="button" disabled={disabled} delayLongPress={200} style={[s.slot, disabled && { opacity: 0.45 }]} {...press}>
      {({ pressed }) => <>
        {children ?? (
          <PixelBox color={active ? C.accentSoft : pressed ? C.pressed : C.raised} border={active ? C.accent : C.line} style={s.button}>
            <PixelIcon name={icon!} color={active ? C.accentInk : C.text} />
          </PixelBox>
        )}
        <Text style={[s.label, active && { color: C.accentInk }]} numberOfLines={1} maxFontSizeMultiplier={1.15}>{label}</Text>
      </>}
    </Pressable>
  );
}

/** Four cells filling in turn: the core doesn't report how far along it is. */
function Working() {
  const still = useReducedMotion();
  const [n, setN] = useState(4);
  useEffect(() => {
    if (still) return setN(4);
    const id = setInterval(() => setN(x => (x + 1) % 5), 250);
    return () => clearInterval(id);
  }, [still]);
  return (
    <View style={s.working}>
      {[0, 1, 2, 3].map(i => <View key={i} style={{ width: 8, height: 6, backgroundColor: i < n ? C.accentInk : C.line }} />)}
    </View>
  );
}

const CELL = 4;
/** A round button in 4 dp pixels. */
function Disc({ cells, color }: { cells: number; color: string }) {
  const r = cells / 2;
  return (
    <View style={s.disc} pointerEvents="none">
      {Array.from({ length: cells }, (_, y) => {
        const half = Math.sqrt(r * r - (y + 0.5 - r) ** 2);
        return <View key={y} style={{ width: (Math.round(half - (r % 1)) + (r % 1)) * 2 * CELL, height: CELL, backgroundColor: color }} />;
      })}
    </View>
  );
}

const s = StyleSheet.create({
  row: { flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between', paddingHorizontal: 8, paddingTop: 4, paddingBottom: 8 },
  slot: { width: 66, minHeight: 68, alignItems: 'center', justifyContent: 'center', gap: 4 },
  button: { width: 48, height: 48, alignItems: 'center', justifyContent: 'center' },
  label: { color: C.muted, fontSize: 12, lineHeight: 16 },
  empty: { flex: 1, alignItems: 'center', justifyContent: 'center' },
  working: { position: 'absolute', left: PX, right: PX, bottom: PX, height: 12, flexDirection: 'row', gap: 2, alignItems: 'center', justifyContent: 'center', backgroundColor: C.accentSoft },
  shutter: { width: 76, height: 76, alignItems: 'center', justifyContent: 'center' },
  disc: { position: 'absolute', top: 0, left: 0, right: 0, bottom: 0, alignItems: 'center', justifyContent: 'center' },
});
