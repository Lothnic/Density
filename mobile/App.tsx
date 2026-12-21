import { useEffect, useRef, useState } from 'react';
import { Alert, Image, Linking, Pressable, StyleSheet, Text, View } from 'react-native';
import { SafeAreaProvider, SafeAreaView } from 'react-native-safe-area-context';
import { StatusBar } from 'expo-status-bar';
import Slider from '@react-native-community/slider';
import { useSharedValue } from 'react-native-reanimated';
import { FilterMode, ImageFormat, MipmapMode, Skia, TileMode, useImage } from '@shopify/react-native-skia';
import { useCameraPermission } from 'react-native-vision-camera';
import { SkiaCamera, type SkiaCameraRef } from 'react-native-vision-camera-skia';
import { INSTANT_SKSL } from './film/instant';
import { PHYSICAL_SKSL } from './film/physical';
import { drawTube, uniformArray as uniforms } from './film/tube';
import { addToRoll, listRoll } from './film/roll';
import FilmRoll from './FilmRoll';

// Ported from LumenCamera 0.3.0 MainActivity. Same processes, controls and defaults.
const GOLD = '#ffbe55', WHITE = '#f1f0ea', GRAY = '#afb6b7', BG = '#101313';
const LOOKS = ['Instant · Daylight', 'Instant · Proof', 'Physical · Gold 200', 'Tube · Colour'];
const FILM = ['Intensity', 'EV', 'Grain', 'Halo'], TUBE = ['Traps', 'EV', 'Beam', 'Fatigue'];
const FILM_DEFAULT = [100, 0, 32, 15], TUBE_DEFAULT = [65, 0, 40, 40];
const defaults = (look: number) => [...(look === 3 ? TUBE_DEFAULT : FILM_DEFAULT)];
const EV = 1; // EV is stored in tenths, -20..20 (±2.0 stops); the others are 0..100 %

function compile(name: string, src: string) {
  const effect = Skia.RuntimeEffect.Make(src);
  if (!effect) throw new Error(`${name} film shader failed to compile`);
  return effect;
}
const instant = compile('Instant', INSTANT_SKSL);
const physical = compile('Physical', PHYSICAL_SKSL);

export default function App() {
  const cam = useRef<SkiaCameraRef>(null);
  const { hasPermission, canRequestPermission, requestPermission } = useCameraPermission();
  const gold = useImage(require('./film/gold.png'));
  const proof = useImage(require('./film/proof.png'));
  const [look, setLook] = useState(1);
  const [settings, setSettings] = useState([0, 1, 2, 3].map(defaults)); // per process, this session only
  const [active, setActive] = useState(0);
  const [original, setOriginal] = useState(false);
  const [front, setFront] = useState(false);
  const [busy, setBusy] = useState(false);
  const [roll, setRoll] = useState(false);
  const [last, setLast] = useState(() => listRoll()[0]?.uri ?? null);
  const [status, setStatus] = useState('');

  const controls = look === 3 ? TUBE : FILM;
  const values = settings[look];
  // Same mapping as MainActivity.grade(): Original keeps EV and drops the process.
  const grade = useSharedValue({ look, amount: 1, exposure: 0, grain: 0.32, halo: 0.15 });
  useEffect(() => {
    grade.value = {
      look: original ? 0 : look,
      amount: original ? 0 : values[0] / 100,
      exposure: values[EV] / 10,
      grain: values[2] / 100,
      halo: values[3] / 100,
    };
  }, [look, values, original, grade]);

  useEffect(() => { if (!hasPermission && canRequestPermission) requestPermission(); }, [hasPermission, canRequestPermission, requestPermission]);

  if (roll) return <FilmRoll onClose={() => { setRoll(false); setLast(listRoll()[0]?.uri ?? null); }} />;

  if (!hasPermission)
    return (
      <SafeAreaProvider>
        <SafeAreaView style={[s.root, s.center]}>
          <Text style={s.gold}>L U M E N</Text>
          <Text style={[s.gray, { margin: 24 }]}>Lumen needs the camera for the viewfinder.</Text>
          <Pressable onPress={canRequestPermission ? requestPermission : Linking.openSettings} style={s.pill}>
            <Text style={s.white}>{canRequestPermission ? 'Allow camera' : 'Open settings'}</Text>
          </Pressable>
        </SafeAreaView>
      </SafeAreaProvider>
    );

  const setValue = (v: number) =>
    setSettings(all => all.map((vals, i) => (i === look ? vals.map((x, j) => (j === active ? v : x)) : vals)));
  const label = (k: number) => (k === EV ? `${values[EV] >= 0 ? '+' : ''}${(values[EV] / 10).toFixed(1)}` : `${values[k]}%`);

  const pickLook = () =>
    Alert.alert('Camera process', undefined, [
      ...LOOKS.map((name, i) => ({ text: (i === look ? '● ' : '') + name, onPress: () => { setLook(i); setOriginal(false); setActive(0); } })),
      { text: 'Cancel', style: 'cancel' as const },
    ]);

  // The snapshot is the graded preview frame (preview-sized, like 0.3.0's 1080 × 1440 JPEG).
  const capture = async () => {
    const shot = cam.current?.takeSnapshot();
    if (!shot) return setStatus('No frame yet');
    setBusy(true);
    try {
      const jpeg = shot.encodeToBytes(ImageFormat.JPEG, 95);
      await addToRoll(jpeg, original ? 'Original' : LOOKS[look]);
      setLast(listRoll()[0]?.uri ?? null);
      setStatus('Added to Film Roll');
    } catch (e) {
      setStatus(`Not saved: ${(e as Error).message}`);
    } finally {
      shot.dispose();
      setBusy(false);
    }
  };

  return (
    <SafeAreaProvider>
      <SafeAreaView style={s.root}>
        <StatusBar style="light" />
        <View style={[s.row, { height: 46 }]}>
          <Text style={[s.gold, { flex: 1.15, fontSize: 15 }]}>L U M E N</Text>
          <Pressable style={{ flex: 1.65, opacity: original ? 0.48 : 1 }} onPress={pickLook}
            accessibilityLabel={`${LOOKS[look]}. Choose a camera process`}>
            <Text style={[s.gold, { fontSize: 13 }]}>{LOOKS[look].replace(' · ', '  ▾\n')}</Text>
          </Pressable>
          <View style={{ flex: 1 }} />
        </View>

        <View style={s.stage}>
          <SkiaCamera ref={cam} style={{ width: '100%', aspectRatio: 3 / 4, maxHeight: '100%' }}
            device={front ? 'front' : 'back'} isActive enablePreviewSizedOutputBuffers
            onFrame={(frame, render) => {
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
                if (g.look === 3) {
                  drawTube(canvas, frameTexture, { ...p, dt }, tube);
                  tube.fresh = false;
                  return;
                }
                tube.fresh = true; // leaving Tube clears target history, as in 0.3.0
                const lut = g.look === 1 ? proof : gold;
                const src = frameTexture.makeShaderOptions(TileMode.Clamp, TileMode.Clamp, FilterMode.Linear, MipmapMode.None);
                const paint = Skia.Paint();
                if (g.look === 2) paint.setShader(physical.makeShaderWithChildren(uniforms(physical, p), [src]));
                else if (lut) paint.setShader(instant.makeShaderWithChildren(uniforms(instant, p),
                  [src, lut.makeShaderOptions(TileMode.Clamp, TileMode.Clamp, FilterMode.Linear, MipmapMode.None)]));
                else paint.setShader(src); // LUT still loading
                canvas.drawRect(Skia.XYWHRect(0, 0, w, h), paint);
              });
              frame.dispose();
            }} />
          <Pressable style={[s.pill, s.compare]} onPress={() => setOriginal(o => !o)}>
            <Text style={[s.white, { fontSize: 12 }]}>{original ? 'Processed' : 'Original'}</Text>
          </Pressable>
        </View>

        <Text style={[s.gray, { height: 32, lineHeight: 32, fontSize: 12 }]} numberOfLines={1}>{status}</Text>

        <View style={[s.row, { height: 38 }]}>
          {controls.map((c, k) => (
            <Pressable key={c} style={{ flex: 1 }} onPress={() => setActive(k)}>
              <Text style={k === active ? s.gold : s.gray}>{c}</Text>
            </Pressable>
          ))}
        </View>

        <View style={[s.row, { height: 42, paddingLeft: 14, paddingRight: 8 }]}>
          <Slider style={{ flex: 4 }} minimumValue={active === EV ? -20 : 0} maximumValue={active === EV ? 20 : 100} step={1}
            value={values[active]} onValueChange={setValue} disabled={original && active !== EV}
            minimumTrackTintColor={GOLD} thumbTintColor={GOLD} accessibilityLabel={controls[active]} />
          <Pressable style={{ flex: 1 }} onPress={() => setValue(defaults(look)[active])} accessibilityHint="Reset">
            <Text style={[s.gold, { fontSize: 14 }]}>{label(active)}</Text>
          </Pressable>
        </View>

        <View style={[s.row, { height: 100 }]}>
          <Pressable style={[{ flex: 1 }, s.center]} onPress={() => setRoll(true)} accessibilityLabel="Open Film Roll">
            {last ? <Image source={{ uri: last }} style={s.thumb} /> : <Text style={s.gray}>Film Roll</Text>}
          </Pressable>
          <Pressable onPress={capture} disabled={busy} accessibilityLabel="Take photo"
            style={[s.shutter, { opacity: busy ? 0.4 : 1 }]}>
            <View style={s.shutterInner} />
          </Pressable>
          <Pressable style={{ flex: 1 }} onPress={() => setFront(f => !f)}>
            <Text style={s.gray}>Flip lens</Text>
          </Pressable>
        </View>
      </SafeAreaView>
    </SafeAreaProvider>
  );
}

const s = StyleSheet.create({
  root: { flex: 1, backgroundColor: BG },
  center: { alignItems: 'center', justifyContent: 'center' },
  row: { flexDirection: 'row', alignItems: 'center' },
  stage: { flex: 1, backgroundColor: '#080a0a', alignItems: 'center', justifyContent: 'center' },
  gold: { color: GOLD, textAlign: 'center', fontWeight: '500', fontSize: 13 },
  gray: { color: GRAY, textAlign: 'center', fontWeight: '500', fontSize: 13 },
  white: { color: WHITE, textAlign: 'center', fontWeight: '500' },
  pill: { backgroundColor: '#17191ac2', borderRadius: 18, paddingHorizontal: 16, height: 42, justifyContent: 'center' },
  compare: { position: 'absolute', right: 12, bottom: 10, width: 86 },
  thumb: { width: 52, height: 52, borderRadius: 8, borderWidth: 1, borderColor: GRAY },
  shutter: { width: 68, height: 68, borderRadius: 34, borderWidth: 3, borderColor: WHITE, alignItems: 'center', justifyContent: 'center' },
  shutterInner: { width: 54, height: 54, borderRadius: 27, backgroundColor: WHITE },
});
