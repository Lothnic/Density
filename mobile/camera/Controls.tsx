import { useState } from 'react';
import { Pressable, StyleSheet, Text, View } from 'react-native';
import { GestureDetector, useCompetingGestures, usePanGesture, useTapGesture } from 'react-native-gesture-handler';
import { useSharedValue } from 'react-native-reanimated';
import { scheduleOnRN } from 'react-native-worklets';
import { selectionAsync } from 'expo-haptics';
import { C, PX } from '../theme';
import PixelBox from '../ui/PixelBox';
import PixelButton from '../ui/PixelButton';
import { STRIP } from './FilmStrip';
import { EV, range } from './logic';
import { controlsOf, type Look } from './looks';

const shown = (control: number, v: number) => (control === EV ? `${v > 0 ? '+' : v < 0 ? '−' : ''}${Math.abs(v / 10).toFixed(1)}` : `${v}`);
const spoken = (control: number, v: number) => (control === EV ? `${(v / 10).toFixed(1)} stops` : `${v} percent`);

type Props = { look: Look; values: number[]; active: number | null; original: boolean };

/** The look's four controls, each with its value at all times. One opens its slider in the film strip's place; again closes it. */
export function ControlRow({ look, values, active, original, onActive }: Props & { onActive: (control: number | null) => void }) {
  return (
    <View style={s.row}>
      {controlsOf(look).map(({ name }, k) => {
        const on = k === active, changed = values[k] !== look.initial[k], off = original && k !== EV;
        return (
          <Pressable key={name} style={[s.chip, off && { opacity: 0.45 }]} disabled={off} onPress={() => onActive(on ? null : k)}
            accessibilityRole="button" accessibilityLabel={`${name}, ${spoken(k, values[k])}${changed ? ', changed' : ''}`}
            accessibilityHint={on ? 'Closes the slider' : 'Opens the slider'} accessibilityState={{ expanded: on, disabled: off }}>
            <PixelBox style={StyleSheet.absoluteFill} color={on ? C.accentSoft : C.raised} border={on ? C.accent : C.line} />
            <Text style={[s.name, on && { color: C.accentInk }]} numberOfLines={1} maxFontSizeMultiplier={1.15}>{name}</Text>
            <Text style={s.value} numberOfLines={1} maxFontSizeMultiplier={1.15}>{shown(k, values[k])}</Text>
            {changed && <View style={s.dot} />}
          </Pressable>
        );
      })}
    </View>
  );
}

/** The open control: what it does, a slider and Reset. */
export function ControlSlider({ look, values, active, onChange, onClose }: { look: Look; values: number[]; active: number; onChange: (v: number) => void; onClose: () => void }) {
  const { name, hint } = controlsOf(look)[active];
  const value = values[active], initial = look.initial[active];
  return (
    <View style={s.panel}>
      <View style={s.head}>
        <Text style={s.hint} numberOfLines={1} maxFontSizeMultiplier={1.15}>{hint}</Text>
        <Text style={s.live} maxFontSizeMultiplier={1.15}>{shown(active, value)}{active === EV ? ' stops' : ' %'}</Text>
      </View>
      <View style={{ flexDirection: 'row', alignItems: 'center', gap: 4 }}>
        <PixelButton icon="undo" kind="bare" disabled={value === initial} onPress={() => onChange(initial)} style={s.end}
          accessibilityLabel={`Reset ${name} to ${spoken(active, initial)}`} />
        <Slider key={active} control={active} name={name} value={value} initial={initial} onChange={onChange} />
        <PixelButton icon="check" kind="bare" onPress={onClose} style={s.end} accessibilityLabel="Done, back to films" />
      </View>
    </View>
  );
}

const HANDLE = 16;

// The desktop's slider: a stepped groove with a square handle. EV fills from its middle, and a notch marks the look's own value.
// The gesture set-up follows Latent's Slider (github.com/MatheoPoyot/latent, MIT, © 2026 Mathéo Poyot).
function Slider({ control, name, value, initial, onChange }: { control: number; name: string; value: number; initial: number; onChange: (v: number) => void }) {
  const [min, max] = range(control);
  const [width, setWidth] = useState(0);
  const w = useSharedValue(1);
  const last = useSharedValue(value);

  const change = (v: number) => {
    if (v === initial) selectionAsync().catch(() => {}); // a click under the finger at the look's own value
    onChange(v);
  };
  const follow = (x: number) => {
    'worklet';
    const v = Math.round(min + Math.min(1, Math.max(0, (x - HANDLE / 2) / (w.get() - HANDLE))) * (max - min));
    if (v === last.get()) return;
    last.set(v);
    scheduleOnRN(change, v);
  };
  const pan = usePanGesture({
    activeOffsetX: [-4, 4],
    onActivate: e => { 'worklet'; last.set(NaN); follow(e.x); },
    onUpdate: e => { 'worklet'; follow(e.x); },
  });
  const tap = useTapGesture({ onActivate: e => { 'worklet'; last.set(NaN); follow(e.x); } });

  const at = (v: number) => Math.round(((v - min) / (max - min)) * (width - HANDLE)); // the handle's left edge
  const from = control === EV ? 0 : min;
  const nudge = (d: number) => onChange(Math.min(max, Math.max(min, value + d)));
  return (
    <GestureDetector gesture={useCompetingGestures(pan, tap)}>
      <View style={s.slider} onLayout={e => { setWidth(e.nativeEvent.layout.width); w.set(e.nativeEvent.layout.width); }}
        accessible accessibilityRole="adjustable" accessibilityLabel={name} accessibilityValue={{ text: spoken(control, value) }}
        accessibilityActions={[{ name: 'increment' }, { name: 'decrement' }]}
        onAccessibilityAction={e => nudge(e.nativeEvent.actionName === 'increment' ? 5 : -5)}>
        {width > 0 && <>
          <PixelBox style={{ height: 8 }} color={C.line} border={null} />
          <View style={[s.fill, { left: at(Math.min(from, value)) + HANDLE / 2, width: Math.abs(at(value) - at(from)) }]} />
          <View style={[s.notch, { left: at(initial) + HANDLE / 2 - PX / 2 }]} />
          <PixelBox style={[s.handle, { left: at(value) }]} color={C.canvas} border={C.text} />
        </>}
      </View>
    </GestureDetector>
  );
}

const s = StyleSheet.create({
  row: { flexDirection: 'row', gap: 6, paddingHorizontal: 12, paddingVertical: 8 },
  chip: { flex: 1, height: 48, alignItems: 'center', justifyContent: 'center' },
  name: { color: C.muted, fontSize: 12, lineHeight: 16 },
  value: { color: C.text, fontSize: 15, lineHeight: 20, fontWeight: '500', fontVariant: ['tabular-nums'] },
  dot: { position: 'absolute', top: PX * 3, right: PX * 3, width: PX * 3, height: PX * 3, backgroundColor: C.secondary },
  panel: { height: STRIP, paddingHorizontal: 8 },
  head: { flexDirection: 'row', justifyContent: 'space-between', gap: 12, height: 28, alignItems: 'center', paddingHorizontal: 8 },
  hint: { color: C.muted, fontSize: 14, flexShrink: 1 },
  live: { color: C.text, fontSize: 15, fontWeight: '500', fontVariant: ['tabular-nums'] },
  end: { width: 48 },
  slider: { flex: 1, height: 48, justifyContent: 'center' },
  fill: { position: 'absolute', top: 20, height: 8, backgroundColor: C.accent },
  notch: { position: 'absolute', top: 14, height: 20, width: PX, backgroundColor: C.faint },
  handle: { position: 'absolute', top: 12, width: HANDLE, height: 24 },
});
