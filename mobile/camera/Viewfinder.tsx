import { useCallback, useEffect, useState, type RefObject } from 'react';
import { Pressable, StyleSheet, Text, View } from 'react-native';
import { GestureDetector, useCompetingGestures, usePanGesture, usePinchGesture, useTapGesture } from 'react-native-gesture-handler';
import Animated, { useAnimatedReaction, useAnimatedStyle, useSharedValue, withTiming, type SharedValue } from 'react-native-reanimated';
import { FilterMode, MipmapMode, Skia, TileMode, type SkImage } from '@shopify/react-native-skia';
import { CommonResolutions, type CameraDevice, type CameraPhotoOutput } from 'react-native-vision-camera';
import { SkiaCamera, type SkiaCameraProps, type SkiaCameraRef } from 'react-native-vision-camera-skia';
import { scheduleOnRN } from 'react-native-worklets';
import { INSTANT_SKSL } from '../film/instant';
import { PHYSICAL_SKSL } from '../film/physical';
import { drawTube, uniformArray as uniforms } from '../film/tube';
import { C, FONT, PX } from '../theme';
import PixelBox from '../ui/PixelBox';
import type { Look } from './looks';

function compile(name: string, src: string) {
  const effect = Skia.RuntimeEffect.Make(src);
  if (!effect) throw new Error(`${name} film shader failed to compile`);
  return effect;
}
const instant = compile('Instant', INSTANT_SKSL);
const physical = compile('Physical', PHYSICAL_SKSL);

export type Grade = { kind: Look['kind']; amount: number; exposure: number; grain: number; halo: number };
export type Message = { title?: string; text: string; error?: boolean };

const MAX_ZOOM = 8; // beyond this a phone only enlarges pixels
const SHADE = '#0d0d0dd9'; // behind text on the photo: cream on it is 12:1 even over pure white

type Props = {
  camera: RefObject<SkiaCameraRef | null>;
  front: boolean;
  device: CameraDevice | undefined;
  outputs: CameraPhotoOutput[];
  grade: SharedValue<Grade>;
  /** The look's colour table, or null until it is loaded. */
  lut: SkImage | null;
  zoom: SharedValue<number>;
  /** 1 while the shutter covers the picture. */
  blink: SharedValue<number>;
  grid: boolean; original: boolean; count: number; message: Message | null; label: string;
  /** The camera stopped working: another app holds it, or the system took it away. */
  onError: (e: Error) => void;
  /** A swipe: 1 for the next look, -1 for the one before. */
  onStep: (step: number) => void;
};

/** The live picture with its gestures: tap to focus, pinch to zoom, swipe to change film. Fills its parent. */
export default function Viewfinder({ camera, front, device, outputs, grade, lut, zoom, blink, grid, original, count, message, label, onError, onStep }: Props) {
  const onFrame = useCallback<SkiaCameraProps['onFrame']>((frame, render) => {
    'worklet';
    const g = grade.value;
    const tube = ((globalThis as any).__lumenTube ??= { surfaces: [null, null], fresh: true, seed: 0, t: 0 });
    tube.seed = (tube.seed + 1) % 4096;
    const t = frame.timestamp;
    // ponytail: Frame.timestamp's unit isn't documented; guess ns / ms / s from the step size.
    const d = t - tube.t;
    const dt = tube.t ? Math.min(Math.max(d > 1e5 ? d / 1e9 : d > 1 ? d / 1e3 : d, 0), 0.1) : 1 / 30;
    tube.t = t;
    render(({ canvas, frameTexture }) => {
      const w = frameTexture.width(), h = frameTexture.height();
      const p = { size: [w, h], amount: g.amount, exposure: g.exposure, grain: g.grain, halo: g.halo, seed: tube.seed };
      if (g.kind === 'tube') {
        drawTube(canvas, frameTexture, { ...p, dt }, tube);
        tube.fresh = false;
        return;
      }
      tube.fresh = true; // leaving Tube clears target history, as in 0.3.0
      const src = frameTexture.makeShaderOptions(TileMode.Clamp, TileMode.Clamp, FilterMode.Linear, MipmapMode.None);
      // Made once per film, not per frame: the paint, and the film's table as a shader.
      if (!tube.paint) tube.paint = Skia.Paint();
      const paint = tube.paint;
      if (lut && tube.lut !== lut) {
        tube.lut = lut;
        tube.table = lut.makeShaderOptions(TileMode.Clamp, TileMode.Clamp, FilterMode.Linear, MipmapMode.None);
      }
      if (g.kind === 'physical') paint.setShader(physical.makeShaderWithChildren(uniforms(physical, p), [src]));
      else if (lut) paint.setShader(instant.makeShaderWithChildren(uniforms(instant, p),
        [src, tube.table]));
      else paint.setShader(src); // LUT still loading
      canvas.drawRect(Skia.XYWHRect(0, 0, w, h), paint);
      paint.setShader(null); // or it holds this camera frame until the next one
    });
    frame.dispose();
  }, [grade, lut]);

  // Zoom stays on the UI thread; React hears about tenths, for the readout. The set-up follows Latent's
  // ZoomControl (github.com/MatheoPoyot/latent, MIT, © 2026 Mathéo Poyot).
  const min = device?.minZoom ?? 1, max = Math.min(MAX_ZOOM, device?.maxZoom ?? 1);
  const [zoomed, setZoomed] = useState(() => zoom.get());
  useAnimatedReaction(() => Math.round(zoom.get() * 10) / 10, (z, was) => { if (z !== was) scheduleOnRN(setZoomed, z); });
  const pinchFrom = useSharedValue(1);
  const pinch = usePinchGesture({
    onActivate: () => { 'worklet'; pinchFrom.set(zoom.get()); },
    onUpdate: e => { 'worklet'; zoom.set(Math.min(max, Math.max(min, Math.round(pinchFrom.get() * e.scale * 10) / 10))); },
  });

  const [focus, setFocus] = useState<{ x: number; y: number } | null>(null);
  const focusOn = (x: number, y: number) => {
    const point = { x, y };
    setFocus(point);
    // Rejected when another tap replaces it, or when this lens can't focus or meter: then don't show that it did.
    camera.current?.focusTo(point).catch(() => setFocus(f => (f === point ? null : f)));
  };
  useEffect(() => {
    if (!focus) return;
    const id = setTimeout(() => setFocus(null), 1200);
    return () => clearTimeout(id);
  }, [focus]);
  const tap = useTapGesture({ onActivate: e => { 'worklet'; scheduleOnRN(focusOn, e.x, e.y); } });

  const swipe = usePanGesture({
    maxPointers: 1, activeOffsetX: [-24, 24], failOffsetY: [-24, 24],
    onDeactivate: e => { 'worklet'; if (!e.canceled && Math.abs(e.translationX) > 48) scheduleOnRN(onStep, e.translationX < 0 ? 1 : -1); },
  });

  const stops = [min < 0.95 ? min : 0, 1, 2, 4].filter(z => z > 0 && z <= max);
  const stop = stops.findLast(z => zoomed >= Math.round(z * 10) / 10) ?? stops[0];
  const blinking = useAnimatedStyle(() => ({ opacity: blink.get() }));

  return (
    <View style={StyleSheet.absoluteFill}>
      {/* 4:3 frames, as the photo is: the default is 16:9, which would show less of the scene than the photo keeps. */}
      <SkiaCamera ref={camera} style={StyleSheet.absoluteFill} device={front ? 'front' : 'back'} isActive zoom={zoom}
        enablePreviewSizedOutputBuffers targetResolution={CommonResolutions.HD_4_3} outputs={outputs} orientationSource="device" onFrame={onFrame}
        // The library also sends the zoom before the camera runs and reports that as cancelled; the camera starts with the right zoom anyway.
        onError={e => { if (!/OperationCanceled/.test(String(e))) onError(e); }} />

      {grid && ['33.33%', '66.67%'].map(at => [
        <View key={`v${at}`} pointerEvents="none" style={[s.line, { left: at, top: 0, bottom: 0, width: 1 }]} />,
        <View key={`h${at}`} pointerEvents="none" style={[s.line, { top: at, left: 0, right: 0, height: 1 }]} />,
      ])}

      <GestureDetector gesture={useCompetingGestures(pinch, swipe, tap)}>
        <View style={StyleSheet.absoluteFill} accessible accessibilityRole="adjustable" accessibilityLabel="Viewfinder" accessibilityValue={{ text: label }}
          accessibilityHint="Swipe up or down to change the film"
          accessibilityActions={[{ name: 'increment' }, { name: 'decrement' }]}
          onAccessibilityAction={e => onStep(e.nativeEvent.actionName === 'increment' ? 1 : -1)} />
      </GestureDetector>

      {focus && <View pointerEvents="none" style={[s.focus, { left: focus.x - 32, top: focus.y - 32 }]}>
        {[{ top: 0, left: 0 }, { top: 0, right: 0 }, { bottom: 0, left: 0 }, { bottom: 0, right: 0 }].map((corner, i) => (
          <View key={i} style={[s.corner, corner]}>
            <View style={[s.edge, { left: 0, right: 0, height: PX }, 'top' in corner ? { top: 0 } : { bottom: 0 }]} />
            <View style={[s.edge, { top: 0, bottom: 0, width: PX }, 'left' in corner ? { left: 0 } : { right: 0 }]} />
          </View>
        ))}
      </View>}

      <View pointerEvents="box-none" style={s.foot}>
        {message ? (
          <PixelBox color={message.error ? C.canvas : SHADE} border={message.error ? C.error : null} style={s.message}>
            {message.title && <Text style={s.title} numberOfLines={1} adjustsFontSizeToFit>{message.title}</Text>}
            <Text style={s.text} accessibilityLiveRegion="polite">{message.text}</Text>
          </PixelBox>
        ) : original && <PixelBox color={SHADE} border={null} style={s.message}><Text style={s.text}>Original, without the film</Text></PixelBox>}
        {stops.length > 1 && (
          <View style={{ flexDirection: 'row' }}>
            {stops.map(z => {
              const on = z === stop, text = `${Math.round((on ? zoomed : z) * 10) / 10}×`;
              return (
                <Pressable key={z} style={s.stop} onPress={() => zoom.set(withTiming(z, { duration: 180 }))}
                  accessibilityRole="button" accessibilityLabel={`Zoom ${text}`} accessibilityState={{ selected: on }}>
                  <PixelBox color={on ? C.accentSoft : SHADE} border={on ? C.accent : null} style={s.stopBox}>
                    <Text style={[s.stopText, on && { color: C.accentInk }]} maxFontSizeMultiplier={1.15}>{text}</Text>
                  </PixelBox>
                </Pressable>
              );
            })}
          </View>
        )}
      </View>

      <Animated.View pointerEvents="none" style={[StyleSheet.absoluteFill, { backgroundColor: '#000' }, blinking]} />
      {count > 0 && (
        <View pointerEvents="none" style={[StyleSheet.absoluteFill, { alignItems: 'center', justifyContent: 'center' }]}>
          <PixelBox color={SHADE} border={null} style={s.count}><Text style={s.number} accessibilityLiveRegion="assertive">{count}</Text></PixelBox>
        </View>
      )}
    </View>
  );
}

const s = StyleSheet.create({
  line: { position: 'absolute', backgroundColor: '#ffffff66' },
  focus: { position: 'absolute', width: 64, height: 64 },
  corner: { position: 'absolute', width: 16, height: 16 },
  edge: { position: 'absolute', backgroundColor: C.text },
  foot: { position: 'absolute', left: 8, right: 8, bottom: 4, alignItems: 'center', gap: 4 },
  stop: { width: 48, height: 48, alignItems: 'center', justifyContent: 'center' },
  stopBox: { minWidth: 40, height: 32, paddingHorizontal: 4, alignItems: 'center', justifyContent: 'center' },
  stopText: { color: C.text, fontSize: 13, fontWeight: '500', fontVariant: ['tabular-nums'] },
  message: { paddingHorizontal: 14, paddingVertical: 8, alignItems: 'center', maxWidth: '100%' },
  title: { fontFamily: FONT.title, fontVariant: ['no-common-ligatures'], fontSize: 24, color: C.text },
  text: { color: C.text, fontSize: 14, textAlign: 'center' },
  count: { width: 128, height: 128, alignItems: 'center', justifyContent: 'center' },
  number: { fontFamily: FONT.title, fontSize: 84, lineHeight: 96, color: C.text },
});
