import { useEffect, useLayoutEffect, useRef, useState } from 'react';
import { Image, StyleSheet, Text, useWindowDimensions, View } from 'react-native';
import { GestureDetector, useExclusiveGestures, usePanGesture, usePinchGesture, useSimultaneousGestures, useTapGesture } from 'react-native-gesture-handler';
import Animated, { useAnimatedReaction, useAnimatedStyle, useSharedValue, withDecay, withTiming, type SharedValue } from 'react-native-reanimated';
import { useSafeAreaInsets } from 'react-native-safe-area-context';
import { scheduleOnRN } from 'react-native-worklets';
import { isUndeveloped, type Shot } from '../film/roll';
import { C } from '../theme';
import PixelButton from '../ui/PixelButton';
import { clamp, clock, dayName, reach, restPage } from './logic';

// One photo at a time: swipe between shots, pinch or double-tap to zoom, swipe down to close, tap to hide the controls.
// The ideas are borrowed, the code is not: one strip that every page sits on, moved by one pan that picks its axis when it
// starts (pavelbabenko/react-native-awesome-gallery, MIT); photos stop at their edges and never shrink below fit, as in
// Android's own apps (bluesky-social/social-app's Lightbox, MIT); swipes from the screen's edges are left to the
// system's Back (IacobIonut01/ReFra, Apache-2.0).
const BAR = 64; // each of the two bars, without the phone's own insets
const GAP = 16, MAX_ZOOM = 6, TAP_ZOOM = 2.5, EDGE = 20;
const PAGE = 0, CLOSE = 1, PHOTO = 2; // what the current drag moves
const quick = { duration: 220 };

/** The photo's place: between the two bars, so they never cover a photo that is not zoomed. */
type Stage = { width: number; height: number; top: number; offset: SharedValue<number>; drop: SharedValue<number> };
type PageProps = {
  shot: Shot; index: number; pages: number; active: boolean; stage: Stage; label: string;
  onPage: (page: number) => void; onTap: () => void; onClose: () => void;
};

function Page({ shot, index, pages, active, stage, label, onPage, onTap, onClose }: PageProps) {
  const { width, height, top, offset, drop } = stage;
  const step = width + GAP, middle = top + height / 2;
  const aspect = useSharedValue(3 / 4); // until the photo has loaded
  const zoom = useSharedValue(1), x = useSharedValue(0), y = useSharedValue(0);
  const from = useSharedValue({ zoom: 1, x: 0, y: 0, offset: 0, moves: PAGE, atEdge: false });
  const [zoomed, setZoomed] = useState(false);
  useAnimatedReaction(() => zoom.value > 1.01, (now, before) => { if (before !== null && now !== before) scheduleOnRN(setZoomed, now); });

  useEffect(() => {
    if (active) return;
    zoom.value = withTiming(1, quick); x.value = withTiming(0, quick); y.value = withTiming(0, quick);
  }, [active, zoom, x, y]);

  const pan = usePanGesture({
    maxPointers: 1,
    minDistance: 10,
    hitSlop: { horizontal: -EDGE },
    onActivate: e => {
      'worklet';
      const max = reach(aspect.value, zoom.value, width, height).x;
      const moves = zoom.value > 1.01 ? PHOTO : Math.abs(e.translationX) >= Math.abs(e.translationY) ? PAGE : CLOSE;
      from.value = { zoom: 1, x: x.value, y: y.value, offset: offset.value, moves, atEdge: Math.abs(x.value) >= max - 1 };
    },
    onUpdate: e => {
      'worklet';
      const f = from.value;
      if (f.moves === CLOSE) {
        drop.value = e.translationY > 0 ? e.translationY : e.translationY / 4;
        return;
      }
      let pull = e.translationX; // what is left to move the strip with
      if (f.moves === PHOTO) {
        const max = reach(aspect.value, zoom.value, width, height);
        x.value = clamp(f.x + e.translationX, -max.x, max.x);
        y.value = clamp(f.y + e.translationY, -max.y, max.y);
        pull = f.atEdge ? f.x + e.translationX - x.value : 0; // a drag from inside the photo stops at its edge
      }
      const to = f.offset - pull, end = clamp(to, 0, (pages - 1) * step);
      offset.value = end + (to - end) / 4;
    },
    onDeactivate: e => {
      'worklet';
      const f = from.value;
      if (f.moves === CLOSE) {
        const close = !e.canceled && e.translationY > 0 && (e.translationY > height * 0.18 || e.velocityY > 900);
        drop.value = withTiming(close ? height : 0, quick, () => { if (close) scheduleOnRN(onClose); });
        return;
      }
      const turning = f.moves === PAGE || Math.abs(offset.value - index * step) > 1;
      if (turning) {
        const page = restPage(index, offset.value / step, e.canceled ? 0 : -e.velocityX, pages);
        offset.value = withTiming(page * step, quick);
        scheduleOnRN(onPage, page);
      } else if (!e.canceled) {
        const max = reach(aspect.value, zoom.value, width, height);
        x.value = withDecay({ velocity: e.velocityX, clamp: [-max.x, max.x] });
        y.value = withDecay({ velocity: e.velocityY, clamp: [-max.y, max.y] });
      }
    },
  });

  // Zooms to `to`, keeping the point of the photo that was under (px, py) under it. Points are measured from the centre.
  const zoomAbout = (px: number, py: number, f: { zoom: number; x: number; y: number }, to: number) => {
    'worklet';
    const max = reach(aspect.value, to, width, height);
    return { x: clamp(px - ((px - f.x) / f.zoom) * to, -max.x, max.x), y: clamp(py - ((py - f.y) / f.zoom) * to, -max.y, max.y) };
  };

  const focus = useSharedValue({ x: 0, y: 0 });
  const pinch = usePinchGesture({
    onActivate: e => {
      'worklet';
      from.value = { ...from.value, zoom: zoom.value, x: x.value, y: y.value };
      focus.value = { x: e.focalX - width / 2, y: e.focalY - middle };
    },
    onUpdate: e => {
      'worklet';
      const to = clamp(from.value.zoom * e.scale, 1, MAX_ZOOM);
      const at = zoomAbout(focus.value.x, focus.value.y, from.value, to);
      const max = reach(aspect.value, to, width, height);
      zoom.value = to;
      x.value = clamp(at.x + e.focalX - width / 2 - focus.value.x, -max.x, max.x); // two fingers also drag
      y.value = clamp(at.y + e.focalY - middle - focus.value.y, -max.y, max.y);
    },
  });

  const doubleTap = useTapGesture({
    numberOfTaps: 2,
    maxDelay: 250,
    onDeactivate: e => {
      'worklet';
      if (e.canceled) return;
      const to = zoom.value > 1.01 ? 1 : TAP_ZOOM;
      const at = zoomAbout(e.x - width / 2, e.y - middle, { zoom: zoom.value, x: x.value, y: y.value }, to);
      zoom.value = withTiming(to, quick); x.value = withTiming(at.x, quick); y.value = withTiming(at.y, quick);
    },
  });
  const tap = useTapGesture({ onDeactivate: e => { 'worklet'; if (!e.canceled) scheduleOnRN(onTap); } });
  const gesture = useSimultaneousGestures(pinch, pan, useExclusiveGestures(doubleTap, tap));

  const moved = useAnimatedStyle(() => ({ transform: [{ translateX: x.value }, { translateY: y.value }, { scale: zoom.value }] }));
  return (
    <GestureDetector gesture={gesture}>
      <View collapsable={false} style={{ position: 'absolute', left: index * step, top: 0, bottom: 0, width }}
        accessible={active} importantForAccessibility={active ? 'yes' : 'no-hide-descendants'}
        accessibilityRole="adjustable" accessibilityLabel={label}
        accessibilityActions={[{ name: 'increment', label: 'Next shot' }, { name: 'decrement', label: 'Previous shot' }, { name: 'activate', label: 'Show or hide the controls' }]}
        onAccessibilityAction={({ nativeEvent: { actionName } }) => {
          if (actionName === 'activate') return onTap();
          const page = clamp(index + (actionName === 'increment' ? 1 : -1), 0, pages - 1);
          offset.value = page * step;
          onPage(page);
        }}>
        <Animated.View style={[{ position: 'absolute', left: 0, top, width, height }, moved]}>
          {/* Decoded at screen size; the full 5 MP is loaded over it only while zoomed. */}
          <Image source={{ uri: shot.uri }} style={StyleSheet.absoluteFill} resizeMode="contain" resizeMethod="resize" fadeDuration={0}
            onLoad={({ nativeEvent: { source } }) => { if (source.width && source.height) aspect.value = source.width / source.height; }} />
          {zoomed && <Image source={{ uri: shot.uri }} style={StyleSheet.absoluteFill} resizeMode="contain" resizeMethod="none" fadeDuration={0} />}
        </Animated.View>
      </View>
    </GestureDetector>
  );
}

type Props = {
  shots: Shot[]; start: Shot; busy: boolean;
  /** `last` is the shot that was in view, if any is left. */
  onClose: (last?: Shot) => void; onSave: (shot: Shot) => void; onShare: (shot: Shot) => void; onDelete: (shot: Shot) => void; onDevelop: (shot: Shot) => void;
};

export default function Viewer({ shots, start, busy, onClose, onSave, onShare, onDelete, onDevelop }: Props) {
  const insets = useSafeAreaInsets();
  const [{ width, height }, setSize] = useState<{ width: number; height: number }>(useWindowDimensions());
  const step = width + GAP;
  // The shots as they were on opening, less deleted ones: a shot that finishes developing must not move the one in view.
  const opened = useRef(shots).current;
  const left = new Set(shots.map(x => x.uri));
  const list = opened.filter(x => left.has(x.uri));
  const [page, setPage] = useState(() => opened.findIndex(x => x.uri === start.uri));
  const [chrome, setChrome] = useState(true);
  const index = Math.min(page, list.length - 1);
  const offset = useSharedValue(index * step), drop = useSharedValue(0);
  useLayoutEffect(() => { offset.value = index * step; }, [list.length, step]); // a swipe moves it itself

  const strip = useAnimatedStyle(() => ({ transform: [{ translateX: -offset.value }, { translateY: drop.value }] }));
  const fade = useAnimatedStyle(() => ({ opacity: 1 - clamp(Math.abs(drop.value) / (height * 0.6), 0, 1) }));

  const top = insets.top + BAR;
  const stage = { width, height: Math.max(1, height - top - insets.bottom - BAR), top, offset, drop };
  const shot = list[index];
  const empty = !shot; // the last one was deleted
  useEffect(() => { if (empty) onClose(); }, [empty, onClose]);
  if (!shot) return null;
  const when = `${dayName(shot.time)}, ${clock(shot.time)}`;
  const bar = { paddingLeft: 8 + insets.left, paddingRight: 8 + insets.right };
  return (
    <View style={StyleSheet.absoluteFill} accessibilityViewIsModal onLayout={e => setSize(e.nativeEvent.layout)}>
      <Animated.View style={[StyleSheet.absoluteFill, { backgroundColor: C.canvas }, fade]} />
      <Animated.View style={[StyleSheet.absoluteFill, strip]}>
        {list.map((x, i) => Math.abs(i - index) <= 1 && (
          <Page key={x.uri} shot={x} index={i} pages={list.length} active={i === index} stage={stage}
            label={`${x.process}, ${dayName(x.time)}, ${clock(x.time)}. Shot ${i + 1} of ${list.length}`}
            onPage={setPage} onTap={() => setChrome(c => !c)} onClose={() => onClose(shot)} />
        ))}
      </Animated.View>
      {chrome && (
        <Animated.View style={[StyleSheet.absoluteFill, { justifyContent: 'space-between' }, fade]} pointerEvents="box-none">
          <View style={[s.top, bar, { paddingTop: insets.top, height: top }]}>
            <PixelButton kind="bare" icon="left" accessibilityLabel="Back to the Film Roll" onPress={() => onClose(shot)} />
            <View style={{ flex: 1 }}>
              <Text style={s.film} numberOfLines={1}>{shot.process}</Text>
              <Text style={s.when} numberOfLines={1}>{when}</Text>
            </View>
            <Text style={[s.when, { paddingRight: 8 }]}>{index + 1} / {list.length}</Text>
          </View>
          <View style={[s.bottom, bar, { height: BAR + insets.bottom }]}>
            <Actions busy={busy} onDevelop={isUndeveloped(shot) ? () => onDevelop(shot) : undefined}
              onSave={() => onSave(shot)} onShare={() => onShare(shot)} onDelete={() => onDelete(shot)} />
          </View>
        </Animated.View>
      )}
    </View>
  );
}

type ActionProps = { busy: boolean; onDevelop?: () => void; onSave: () => void; onShare: () => void; onDelete: () => void };

/** Save, Share and Delete, the same for the shot in view and for a selection. With Develop first, they shrink to icons. */
export function Actions({ busy, onDevelop, onSave, onShare, onDelete }: ActionProps) {
  const button = (icon: 'save' | 'export' | 'trash', name: string, onPress: () => void, hint?: string) => (
    <PixelButton style={onDevelop ? { width: 48 } : { flex: 1 }} kind={icon === 'save' && !onDevelop ? 'primary' : 'plain'} icon={icon}
      label={onDevelop ? undefined : name} accessibilityLabel={name} accessibilityHint={hint} disabled={busy} onPress={onPress} />
  );
  return (
    <View style={{ flexDirection: 'row', gap: 8 }}>
      {onDevelop && <PixelButton style={{ flex: 1 }} kind="primary" label="Develop…" accessibilityHint="Choose a film for this shot" disabled={busy} onPress={onDevelop} />}
      {button('save', 'Save', onSave, "Copies to your phone's gallery")}
      {button('export', 'Share', onShare)}
      {button('trash', 'Delete', onDelete)}
    </View>
  );
}

const s = StyleSheet.create({
  top: { flexDirection: 'row', alignItems: 'center', gap: 4, backgroundColor: C.canvas },
  film: { color: C.text, fontSize: 16, fontWeight: '500' },
  when: { color: C.faint, fontSize: 13 },
  bottom: { paddingTop: 8, backgroundColor: C.canvas },
});
