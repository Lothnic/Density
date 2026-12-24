import { useEffect, useEffectEvent, useMemo, useRef, useState } from 'react';
import { AccessibilityInfo, AppState, BackHandler, Linking, Pressable, StyleSheet, Text, View } from 'react-native';
import { GestureHandlerRootView } from 'react-native-gesture-handler';
import { SafeAreaProvider, SafeAreaView } from 'react-native-safe-area-context';
import { useSharedValue, withSequence, withTiming } from 'react-native-reanimated';
import { StatusBar } from 'expo-status-bar';
import { useFonts } from 'expo-font';
import { File, Paths } from 'expo-file-system';
import * as Haptics from 'expo-haptics';
import { ImageFormat, useImage } from '@shopify/react-native-skia';
import { CommonResolutions, useCameraDevice, useCameraPermission, usePhotoOutput } from 'react-native-vision-camera';
import type { SkiaCameraRef } from 'react-native-vision-camera-skia';
import { ControlRow, ControlSlider } from './camera/Controls';
import FilmList from './camera/FilmList';
import FilmStrip, { STRIP } from './camera/FilmStrip';
import { after, EV, FLASHES, parseSaved, TIMERS } from './camera/logic';
import { LOOKS, rgbaImage, tableOf, type Look } from './camera/looks';
import ShutterRow from './camera/ShutterRow';
import Viewfinder, { type Grade, type Message } from './camera/Viewfinder';
import { GRAIN_SIZE, addToRoll, developToRoll, listRoll, recoverUndeveloped } from './film/roll';
import FilmRoll from './FilmRoll';
import { C, FONT, TOUCH } from './theme';
import PixelBox from './ui/PixelBox';
import PixelButton from './ui/PixelButton';
import PixelIcon, { type IconName } from './ui/PixelIcon';

recoverUndeveloped(); // before the first shot of this run

// The chosen film, its controls and the camera options, kept between launches.
const store = new File(Paths.document, 'camera.json');
function load() {
  let text = '';
  try { if (store.exists) text = store.textSync(); } catch (e) { console.warn('Camera settings not read', e); }
  return parseSaved(text, LOOKS.map(l => l.id));
}
const saved = load();

const STATE = { off: 'Off', auto: 'Auto', on: 'On' };
const newest = () => listRoll()[0]?.uri ?? null;

export default function App() {
  const [loaded, failed] = useFonts({
    [FONT.wordmark]: require('./assets/fonts/Silkscreen-Regular.ttf'),
    [FONT.title]: require('./assets/fonts/PixelifySans.ttf'),
  });
  return (
    <GestureHandlerRootView style={s.root}>
      <SafeAreaProvider>
        <StatusBar style="light" />
        {(loaded || failed) && <Lumen />}
      </SafeAreaProvider>
    </GestureHandlerRootView>
  );
}

function Lumen() {
  const camera = useRef<SkiaCameraRef>(null);
  const { hasPermission, canRequestPermission, requestPermission } = useCameraPermission();
  const daylight = useImage(require('./film/gold.png'));

  const [look, setLook] = useState(() => LOOKS.find(l => l.id === saved.look)!);
  const [settings, setSettings] = useState(saved.values); // per look
  const [recent, setRecent] = useState(saved.recent);
  const [flash, setFlash] = useState(saved.flash);
  const [timer, setTimer] = useState(saved.timer);
  const [grid, setGrid] = useState(saved.grid);

  const [active, setActive] = useState<number | null>(null); // the control whose slider is open
  const [picking, setPicking] = useState(false);
  const [original, setOriginal] = useState(false);
  const [front, setFront] = useState(saved.front);
  const [count, setCount] = useState(0); // seconds left on the self-timer
  const [busy, setBusy] = useState(false);
  const [roll, setRoll] = useState(false);
  const [last, setLast] = useState(newest);
  const [message, setMessage] = useState<Message | null>(null);
  const [developing, setDeveloping] = useState(0);
  const [stage, setStage] = useState({ width: 0, height: 0 });

  const device = useCameraDevice(front ? 'front' : 'back');
  // RAW where the camera has it, else its JPEG. Neither has the phone's noise reduction (patches/).
  const jpeg = usePhotoOutput({ targetResolution: CommonResolutions.QHD_4_3, containerFormat: 'jpeg', quality: 0.95 });
  const raw = usePhotoOutput({ targetResolution: CommonResolutions.HIGHEST_4_3, containerFormat: 'dng' });
  const photo = useMemo(() => (device?.supportsOutput(raw) ? raw : jpeg), [device, raw, jpeg]);
  const outputs = useMemo(() => [photo], [photo]);
  const zoom = useSharedValue(1);
  const blink = useSharedValue(0);
  const values = settings[look.id] ?? look.initial;
  const table = useMemo(() => (look.kind === 'film' ? rgbaImage(tableOf(look.film), 33, 1089) : null), [look]);
  const lut = look.kind === 'film' ? table : daylight;
  // Same mapping as MainActivity.grade(): Original keeps EV and drops the process.
  const grade = useSharedValue<Grade>({ kind: look.kind, amount: 1, exposure: 0, grain: 0.32, halo: 0.15 });
  useEffect(() => {
    grade.value = {
      kind: original ? 'film' : look.kind,
      amount: original ? 0 : values[0] / 100,
      exposure: values[EV] / 10,
      grain: values[2] / 100,
      halo: values[3] / 100,
    };
  }, [look, values, original, grade]);

  useEffect(() => { if (!hasPermission && canRequestPermission) requestPermission(); }, [hasPermission, canRequestPermission, requestPermission]);

  useEffect(() => {
    if (!message) return;
    const id = setTimeout(() => setMessage(null), message.error ? 6000 : 1400);
    return () => clearTimeout(id);
  }, [message]);

  const save = useEffectEvent(() => {
    try {
      store.writeSync(JSON.stringify({ look: look.id, values: settings, recent, flash, timer, grid, front }));
    } catch (e) {
      console.warn('Camera settings not saved', e);
    }
  });
  useEffect(() => {
    const id = setTimeout(() => save(), 500); // once a slider has come to rest
    return () => clearTimeout(id);
  }, [look, settings, recent, flash, timer, grid, front]);

  useEffect(() => {
    const sub = AppState.addEventListener('change', state => {
      if (state === 'active') return;
      setCount(0); // no camera behind another app
      save();
    });
    return () => sub.remove();
  }, []);

  const canBack = !roll && (count > 0 || active !== null);
  useEffect(() => {
    if (!canBack) return;
    const sub = BackHandler.addEventListener('hardwareBackPress', () => { setCount(0); setActive(null); return true; });
    return () => sub.remove();
  }, [canBack]);

  const develop = async (path: string, zoomed: number) => {
    const [Mix, Exposure, Grain, Halation] = values;
    // Lumen Desk's own control names and ticks (core/controls.inc).
    const grade: Record<string, number> = original ? { Exposure } : { Mix, Exposure, Grain, Size: GRAIN_SIZE, Halation, Bloom: look.bloom };
    if (!original && look.kind === 'physical') grade.Renderer = 1;
    setDeveloping(n => n + 1);
    try {
      await developToRoll(path, original ? 'Original' : look.name, original ? '' : look.film, grade, zoomed);
      AccessibilityInfo.announceForAccessibility('Added to Film Roll');
    } catch (e) {
      setMessage({ text: `Kept undeveloped: ${(e as Error).message}`, error: true });
    } finally {
      setDeveloping(n => n - 1);
      setLast(newest());
    }
  };

  // Daylight and Tube are taken from the viewfinder, so the flash can't light them.
  const fullPhoto = original || look.kind === 'film' || look.kind === 'physical';
  const canFlash = fullPhoto && !!device?.hasFlash;
  const shooting = useRef(false); // `busy` for a second tap that comes before the next render
  const capture = async () => {
    if (shooting.current) return;
    shooting.current = true;
    setBusy(true);
    Haptics.impactAsync(Haptics.ImpactFeedbackStyle.Medium).catch(() => {});
    blink.set(withSequence(withTiming(1, { duration: 40 }), withTiming(0, { duration: 220 })));
    if (!original) setRecent(r => [look.id, ...r.filter(id => id !== look.id)].slice(0, 3));
    try {
      if (fullPhoto) {
        const zoomed = zoom.get(); // RAW always holds the whole sensor: the core crops it
        const { filePath } = await photo.capturePhotoToFile({ flashMode: canFlash ? flash : 'off' }, {});
        develop(filePath, zoomed); // not awaited: the next shot can be taken meanwhile, the core queues them
        return;
      }
      const shot = camera.current?.takeSnapshot();
      if (!shot) return setMessage({ text: 'Not saved: no picture from the camera yet', error: true });
      try {
        await addToRoll(shot.encodeToBytes(ImageFormat.JPEG, 95), look.name);
      } finally {
        shot.dispose();
      }
      setLast(newest());
      AccessibilityInfo.announceForAccessibility('Added to Film Roll');
    } catch (e) {
      setMessage({ text: `Not saved: ${(e as Error).message}`, error: true });
    } finally {
      shooting.current = false;
      setBusy(false);
    }
  };
  const captureNow = useEffectEvent(capture); // the look and controls as they are when the timer ends
  useEffect(() => {
    if (!count) return;
    Haptics.selectionAsync().catch(() => {});
    const id = setTimeout(() => {
      setCount(count - 1);
      if (count === 1) captureNow();
    }, 1000);
    return () => clearTimeout(id);
  }, [count]);

  if (roll) return <FilmRoll developing={developing} onClose={() => { setRoll(false); setLast(newest()); }} />;

  if (!hasPermission)
    return (
      <SafeAreaView style={[s.root, s.welcome]}>
        <Text style={[s.wordmark, { fontSize: 32 }]}>LUMEN</Text>
        <Text style={s.body}>Lumen needs the camera for the viewfinder.</Text>
        <PixelButton kind="primary" label={canRequestPermission ? 'Allow camera' : 'Open settings'} style={{ minWidth: 200 }}
          onPress={canRequestPermission ? requestPermission : Linking.openSettings} />
      </SafeAreaView>
    );

  const pick = (l: Look) => {
    setPicking(false);
    setOriginal(false);
    setLook(l);
    setMessage({ title: l.name, text: `${l.group} · ${l.detail}` });
    Haptics.selectionAsync().catch(() => {});
  };
  const setValue = (v: number) =>
    active !== null && setSettings(all => ({ ...all, [look.id]: (all[look.id] ?? look.initial).map((x, k) => (k === active ? v : x)) }));
  const changed = (l: Look) => !!settings[l.id]?.some((v, k) => v !== l.initial[k]);

  // The picture sits on the controls; what is left above it holds the options. On short phones they lie over its top edge.
  const width = Math.floor(Math.min(stage.width, stage.height * 0.75)), height = Math.round(width / 0.75);
  const above = stage.height - height;
  return (
    <SafeAreaView style={s.root}>
      <View style={s.stage} onLayout={e => setStage(e.nativeEvent.layout)}>
        {width > 0 && <View style={{ width, height }}>
          <Viewfinder camera={camera} front={front} device={device} outputs={outputs} grade={grade} lut={lut} zoom={zoom} blink={blink}
            grid={grid} original={original} count={count} message={message} label={look.name}
            onError={e => setMessage({ text: `Camera problem: ${e.message.split('\n')[0]}`, error: true })} onStep={step => pick(after(LOOKS, look, step))} />
        </View>}
        <View style={[s.options, { height: Math.max(TOUCH + 8, above) }]} pointerEvents="box-none">
          {above >= TOUCH && <Text style={[s.wordmark, { flexGrow: 1 }]}>LUMEN</Text>}
          <Option icon="flash" name="Flash" value={canFlash ? STATE[flash] : 'Off'} on={canFlash && flash !== 'off'} disabled={!canFlash}
            hint={canFlash ? undefined : fullPhoto ? 'This camera has no flash' : `${look.name} is taken from the viewfinder, without flash`}
            onPress={() => setFlash(after(FLASHES, flash))} />
          <Option icon="timer" name="Timer" value={timer ? `${timer} s` : 'Off'} on={timer > 0} onPress={() => setTimer(after(TIMERS, timer))} />
          <Option icon="grid" name="Grid" value={grid ? 'On' : 'Off'} on={grid} onPress={() => setGrid(!grid)} />
        </View>
      </View>

      <ControlRow look={look} values={values} active={active} original={original} onActive={setActive} />
      <View style={{ height: STRIP }}>
        {active === null
          ? <FilmStrip look={look} changed={changed} onPick={pick} />
          : <ControlSlider look={look} values={values} active={active} onChange={setValue} onClose={() => setActive(null)} />}
      </View>
      <ShutterRow last={last} developing={developing} busy={busy} counting={count > 0} original={original}
        onRoll={() => setRoll(true)} onFilms={() => setPicking(true)} onOriginal={setOriginal}
        onShoot={() => (count ? setCount(0) : timer ? setCount(timer) : capture())}
        onFlip={() => { zoom.set(1); setFront(!front); }} />

      {picking && <FilmList look={look} recent={recent} onPick={pick} onClose={() => setPicking(false)} />}
    </SafeAreaView>
  );
}

/** One camera option: its icon and state in words. Each tap moves to the next state. */
function Option({ icon, name, value, on, disabled = false, hint, onPress }: { icon: IconName; name: string; value: string; on: boolean; disabled?: boolean; hint?: string; onPress: () => void }) {
  return (
    <Pressable onPress={onPress} disabled={disabled} style={s.option} accessibilityRole="button" accessibilityLabel={`${name} ${value}`}
      accessibilityHint={hint} accessibilityState={{ disabled }}>
      <PixelBox color={on ? C.accentSoft : C.canvas} border={on ? C.accent : C.line} style={s.optionBox}>
        <PixelIcon name={icon} color={disabled ? C.line : on ? C.accentInk : C.text} />
        <Text style={[s.optionText, on && { color: C.accentInk }, disabled && { color: C.line }]} numberOfLines={1} maxFontSizeMultiplier={1.15}>{value}</Text>
      </PixelBox>
    </Pressable>
  );
}

const s = StyleSheet.create({
  root: { flex: 1, backgroundColor: C.canvas },
  welcome: { alignItems: 'center', justifyContent: 'center', padding: 32, gap: 24 },
  wordmark: { fontFamily: FONT.wordmark, fontSize: 20, color: C.heading },
  body: { color: C.muted, fontSize: 16, lineHeight: 24, textAlign: 'center' },
  stage: { flex: 1, alignItems: 'center', justifyContent: 'flex-end' },
  options: { position: 'absolute', top: 0, left: 0, right: 0, flexDirection: 'row', alignItems: 'center', justifyContent: 'center', gap: 4, paddingHorizontal: 12 },
  option: { height: TOUCH, minWidth: TOUCH, justifyContent: 'center' },
  optionBox: { height: 36, minWidth: 64, flexDirection: 'row', alignItems: 'center', justifyContent: 'center', gap: 6, paddingHorizontal: 8 },
  optionText: { color: C.text, fontSize: 13, fontWeight: '500' },
});
