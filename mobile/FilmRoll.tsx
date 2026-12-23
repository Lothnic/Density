import { useCallback, useEffect, useMemo, useRef, useState } from 'react';
import { Alert, BackHandler, FlatList, Image, Pressable, StyleSheet, Text, useWindowDimensions, View } from 'react-native';
import { AndroidHaptics, performAndroidHapticsAsync } from 'expo-haptics';
import { useSafeAreaInsets } from 'react-native-safe-area-context';
import { developAgain, isUndeveloped, listDeveloping, listRoll, type Shot } from './film/roll';
import type { Film } from './modules/lumen-core/src';
import { deleteShots, saveToGallery, share } from './roll/export';
import FilmPicker from './roll/FilmPicker';
import { clock, dayName, toRows, type Row } from './roll/logic';
import Viewer, { Actions } from './roll/Viewer';
import { C, FONT, PX } from './theme';
import PixelBox from './ui/PixelBox';
import PixelButton from './ui/PixelButton';
import PixelIcon from './ui/PixelIcon';

type Props = { developing: number; onClose: () => void };
const SIDE = 8, GAP = 4;    // a strip's margin, and the space between its frames
const HOLES = 24;           // the strip's perforations, under a day's heading
const NOTE_MS = 6000;

/** The gallery. App.tsx provides the gesture root, the safe area and the fonts. */
export default function FilmRoll({ developing, onClose }: Props) {
  const insets = useSafeAreaInsets();
  const { width, fontScale } = useWindowDimensions();
  const [shots, setShots] = useState<Shot[]>(listRoll);
  const [waiting, setWaiting] = useState<Shot[]>([]);
  const [open, setOpen] = useState<Shot | null>(null);
  const [picked, setPicked] = useState<Set<string> | null>(null); // names of the selected shots; null: not selecting
  const [toDevelop, setToDevelop] = useState<Shot | null>(null);
  const [note, setNote] = useState('');
  const [busy, setBusy] = useState(false);
  const grid = useRef<FlatList<Row<Shot>>>(null);

  const refresh = useCallback(() => {
    const now = listRoll();
    setShots(now);
    return now;
  }, []);
  useEffect(() => { refresh(); setWaiting(listDeveloping(developing)); }, [developing, refresh]);

  useEffect(() => {
    if (!note || busy) return;
    const t = setTimeout(() => setNote(''), NOTE_MS);
    return () => clearTimeout(t);
  }, [note, busy]);

  const across = Math.max(3, Math.floor(width / 150));
  const cell = Math.floor((width - insets.left - insets.right - 2 * SIDE - (across - 1) * GAP) / across);
  // Heights are known up front, so the list can jump anywhere without measuring. They grow with the user's text size.
  const print = 10 + Math.ceil(16 * fontScale); // under each frame: the film's name, like the edge print on real film
  const strip = Math.round(cell * 4 / 3) + print;
  const day = 16 + Math.ceil(26 * fontScale) + HOLES;
  const rows = useMemo(() => {
    const done = new Set(shots.map(x => x.file.name));
    return toRows([...waiting.filter(x => !done.has(x.file.name)), ...shots], across);
  }, [waiting, shots, across]);
  const layout = useMemo(() => {
    let offset = 0;
    return rows.map((r, index) => {
      const length = 'day' in r ? day : strip;
      offset += length;
      return { length, offset: offset - length, index };
    });
  }, [rows, strip, day]);

  const closeViewer = useCallback((last?: Shot) => {
    setOpen(null);
    // Leave the grid where the viewer ended, unless it never moved.
    const row = last && last.uri !== open?.uri ? rows.findIndex(r => 'shots' in r && r.shots.some(x => x.uri === last.uri)) : -1;
    if (row >= 0) grid.current?.scrollToIndex({ index: row, viewPosition: 0.5, animated: false });
  }, [open, rows]);

  useEffect(() => {
    const sub = BackHandler.addEventListener('hardwareBackPress', () => {
      if (open) closeViewer();
      else if (picked) setPicked(null);
      else onClose();
      return true;
    });
    return () => sub.remove();
  }, [open, picked, closeViewer, onClose]);

  const chosen = picked ? shots.filter(x => picked.has(x.file.name)) : [];
  const toggle = ({ file: { name } }: Shot) => setPicked(old => {
    const next = new Set(old);
    if (!next.delete(name)) next.add(name);
    return next;
  });

  /** One job at a time; its buttons are off meanwhile. */
  const run = async (job: () => Promise<string | null | void>) => {
    setBusy(true);
    setNote('');
    try {
      setNote(await job() ?? '');
    } finally {
      setBusy(false);
    }
  };
  const save = (what: Shot[]) => run(async () => {
    const done = await saveToGallery(what, setNote);
    if (done) setPicked(null);
    return done;
  });
  const send = (what: Shot[]) => run(() => share(what));
  const remove = (what: Shot[]) => run(async () => {
    if (!await deleteShots(what)) return;
    refresh();
    setPicked(null);
    return what.length === 1 ? 'Deleted 1 shot' : `Deleted ${what.length} shots`;
  });
  const develop = (shot: Shot, film: Film) => run(async () => {
    setToDevelop(null);
    setNote(`Developing with ${film.name}…`);
    try {
      const uri = await developAgain(shot, film);
      const made = refresh().find(x => x.uri === uri);
      setOpen(now => (now && made) || now); // show it, if the viewer is still open
      return `Developed with ${film.name}. The undeveloped original is still in the roll.`;
    } catch (e) {
      Alert.alert('Not developed', `${(e as Error).message}\n\nThe original is still in the roll.`);
    }
  });

  const count = shots.length === 1 ? '1 shot' : `${shots.length} shots`;
  return (
    <View style={{ flex: 1, backgroundColor: C.canvas }}>
      <View style={{ flex: 1, paddingTop: insets.top, paddingLeft: insets.left, paddingRight: insets.right }}
        importantForAccessibility={open ? 'no-hide-descendants' : 'auto'}>
        {picked ? (
          <View style={s.bar}>
            <PixelButton kind="bare" icon="close" accessibilityLabel="Stop selecting" onPress={() => setPicked(null)} />
            <Text style={s.selected} accessibilityLiveRegion="polite">{chosen.length} selected</Text>
            <PixelButton kind="bare" label={chosen.length === shots.length ? 'None' : 'All'}
              accessibilityLabel={chosen.length === shots.length ? 'Select none' : 'Select all'}
              onPress={() => setPicked(new Set(chosen.length === shots.length ? [] : shots.map(x => x.file.name)))} />
          </View>
        ) : (
          <View style={s.bar}>
            <PixelButton kind="bare" icon="left" accessibilityLabel="Back to the camera" onPress={onClose} />
            <View style={{ flex: 1 }}>
              <Text style={s.title} accessibilityRole="header">Film Roll</Text>
              {rows.length > 0 && <Text style={s.count} accessibilityLiveRegion="polite">{developing ? `${count} · ${developing} developing` : count}</Text>}
            </View>
            {shots.length > 0 && <PixelButton kind="bare" label="Select" accessibilityHint="Choose shots to save, share or delete" onPress={() => setPicked(new Set())} />}
          </View>
        )}
        {rows.length === 0 ? <Empty developing={developing > 0} onClose={onClose} /> : (
          <FlatList ref={grid} data={rows} extraData={picked} keyExtractor={r => r.key} getItemLayout={(_, i) => layout[i]}
            initialNumToRender={6} maxToRenderPerBatch={4} windowSize={5}
            contentContainerStyle={{ paddingBottom: 24 + (picked ? 0 : insets.bottom) }}
            renderItem={({ item }) => 'day' in item ? <Day name={item.day} count={item.count} width={width} height={day} /> : (
              <View style={[s.strip, { height: strip }]}>
                {item.shots.map(shot => {
                  const pending = waiting.includes(shot);
                  return (
                    <Frame key={shot.file.name} shot={shot} width={cell} print={print} pending={pending} selected={picked && !pending ? picked.has(shot.file.name) : null}
                      onPress={() => (picked ? toggle(shot) : setOpen(shot))}
                      onLongPress={() => {
                        performAndroidHapticsAsync(AndroidHaptics.Long_Press).catch(() => {});
                        toggle(shot);
                      }} />
                  );
                })}
              </View>
            )} />
        )}
        {picked && (
          <View style={[s.actions, { paddingBottom: 8 + insets.bottom }]}>
            <Actions busy={busy || !chosen.length} onSave={() => save(chosen)} onShare={() => send(chosen)} onDelete={() => remove(chosen)} />
          </View>
        )}
      </View>

      {open && <Viewer key={open.uri} shots={shots} start={open} busy={busy} onClose={closeViewer}
        onSave={x => save([x])} onShare={x => send([x])} onDelete={x => remove([x])} onDevelop={setToDevelop} />}
      {toDevelop && <FilmPicker onClose={() => setToDevelop(null)} onPick={film => develop(toDevelop, film)} />}
      {!!note && (
        <View pointerEvents="none" style={[s.note, { top: insets.top + 64 }]}>
          <PixelBox style={s.noteBox} color={C.accentSoft} border={C.accent} shadow>
            <Text style={s.noteText} accessibilityLiveRegion="polite">{note}</Text>
          </PixelBox>
        </View>
      )}
    </View>
  );
}

/** A day of the roll: its name, and the perforations of the strip that starts here. */
function Day({ name, count, width, height }: { name: string; count: number; width: number; height: number }) {
  return (
    <View style={{ height, paddingHorizontal: SIDE, paddingTop: 16 }} accessible accessibilityRole="header" accessibilityLabel={`${name}, ${count === 1 ? '1 shot' : `${count} shots`}`}>
      <View style={s.day}>
        <Text style={s.dayName} numberOfLines={1}>{name}</Text>
        <Text style={s.count}>{count}</Text>
      </View>
      <Perforations width={width} />
    </View>
  );
}

function Perforations({ width }: { width: number }) {
  return (
    <View style={s.holes}>
      {Array.from({ length: Math.floor((width - 2 * SIDE) / 14) }, (_, i) => <View key={i} style={s.hole} />)}
    </View>
  );
}

type FrameProps = { shot: Shot; width: number; print: number; pending: boolean; /** null: not selecting */ selected: boolean | null; onPress: () => void; onLongPress: () => void };

function Frame({ shot, width, print, pending, selected, onPress, onLongPress }: FrameProps) {
  const kept = isUndeveloped(shot);
  return (
    <Pressable onPress={onPress} onLongPress={onLongPress} disabled={pending} style={{ width }}
      accessibilityRole={pending ? 'image' : selected === null ? 'imagebutton' : 'checkbox'}
      accessibilityState={pending ? { busy: true } : selected === null ? {} : { checked: selected }}
      accessibilityLabel={`${shot.process}${pending ? ', developing' : ''}, ${dayName(shot.time)}, ${clock(shot.time)}`}
      accessibilityHint={pending ? undefined : selected === null ? 'Opens the shot. Hold to select.' : undefined}>
      {/* "resize" decodes the JPEG at the size of the frame, not at 5 MP. */}
      <Image source={{ uri: shot.uri }} resizeMode="cover" resizeMethod="resize" style={{ width, height: Math.round(width * 4 / 3), opacity: pending ? 0.35 : 1 }} />
      {pending && <View style={[s.pending, { bottom: print }]}><PixelIcon name="timer" px={3} /><Text style={s.pendingText}>Developing</Text></View>}
      {selected !== null && (
        <>
          <View style={[s.outline, { bottom: print }, selected && { borderColor: C.accentInk, borderWidth: 4 }]} />
          <PixelBox style={s.check} color={selected ? C.accentInk : C.canvas} border={selected ? C.accentInk : C.text}>
            {selected && <PixelIcon name="check" color={C.accentText} />}
          </PixelBox>
        </>
      )}
      <Text style={[s.edge, { height: print }, kept && { color: C.secondary }]} numberOfLines={1}>{shot.process}</Text>
    </Pressable>
  );
}

function Empty({ developing, onClose }: { developing: boolean; onClose: () => void }) {
  const holes = <Perforations width={176} />;
  return (
    <View style={s.empty}>
      <View importantForAccessibility="no-hide-descendants">
        {holes}
        <View style={s.emptyFrame}><PixelIcon name={developing ? 'timer' : 'camera'} px={6} color={C.line} /></View>
        {holes}
      </View>
      <Text style={s.emptyTitle} accessibilityRole="header">{developing ? 'Developing' : 'No shots yet'}</Text>
      <Text style={s.emptyText}>{developing ? 'Your first shot will be here in a moment.' : 'Load a film and take a photo. It is developed and kept here.'}</Text>
      {!developing && <PixelButton kind="primary" icon="camera" label="Open the camera" onPress={onClose} />}
    </View>
  );
}

const pixelTitle = { fontFamily: FONT.title, letterSpacing: 0.5 }; // any letter spacing also turns off the font's odd "fi"
const s = StyleSheet.create({
  bar: { minHeight: 56, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 4, backgroundColor: C.canvas },
  title: { ...pixelTitle, color: C.text, fontSize: 24, lineHeight: 28 },
  count: { color: C.faint, fontSize: 13 },
  selected: { flex: 1, color: C.text, fontSize: 18, fontWeight: '500' },
  day: { flex: 1, flexDirection: 'row', alignItems: 'baseline', justifyContent: 'space-between' },
  dayName: { ...pixelTitle, flexShrink: 1, color: C.heading, fontSize: 20, lineHeight: 26 },
  holes: { height: HOLES, flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between' },
  hole: { width: 3 * PX, height: 4 * PX, backgroundColor: C.pressed },
  strip: { flexDirection: 'row', gap: GAP, paddingHorizontal: SIDE },
  edge: { paddingTop: 3, color: C.heading, fontSize: 12, lineHeight: 16 },
  pending: { position: 'absolute', top: 0, left: 0, right: 0, alignItems: 'center', justifyContent: 'center', gap: 8 },
  pendingText: { color: C.text, fontSize: 13, fontWeight: '500' },
  outline: { position: 'absolute', top: 0, left: 0, right: 0 },
  check: { position: 'absolute', top: 6, right: 6, width: 24, height: 24, alignItems: 'center', justifyContent: 'center' },
  actions: { paddingHorizontal: 8, paddingTop: 8, borderTopWidth: PX, borderColor: C.border, backgroundColor: C.window },
  note: { position: 'absolute', left: 16, right: 16, alignItems: 'center' },
  noteBox: { paddingHorizontal: 16, paddingVertical: 12 },
  noteText: { color: C.text, fontSize: 14, lineHeight: 20 },
  empty: { flex: 1, alignItems: 'center', justifyContent: 'center', gap: 16, padding: 24 },
  emptyFrame: { width: 160, height: 112, alignItems: 'center', justifyContent: 'center', backgroundColor: C.raised },
  emptyTitle: { ...pixelTitle, color: C.text, fontSize: 28, lineHeight: 34 },
  emptyText: { color: C.muted, fontSize: 15, lineHeight: 22, textAlign: 'center', maxWidth: 280 },
});
