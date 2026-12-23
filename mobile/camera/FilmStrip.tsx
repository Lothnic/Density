import { useEffect, useRef } from 'react';
import { FlatList, Pressable, StyleSheet, Text, View } from 'react-native';
import { useReducedMotion } from 'react-native-reanimated';
import { C, PX } from '../theme';
import { LOOKS, type Look } from './looks';
import Swatch from './Swatch';

export const STRIP = 80;
const ITEM = 76, EDGE = 12;

/** Every look in one row above the shutter, the chosen one kept in the middle. */
export default function FilmStrip({ look, changed, onPick }: { look: Look; changed: (look: Look) => boolean; onPick: (look: Look) => void }) {
  const list = useRef<FlatList<Look>>(null);
  const index = LOOKS.indexOf(look);
  const animated = !useReducedMotion();
  const shown = useRef(index);
  useEffect(() => {
    if (shown.current === index) return; // the list places the first one itself; it can't centre before it has a size
    shown.current = index;
    list.current?.scrollToIndex({ index, viewPosition: 0.5, animated });
  }, [index, animated]);

  return (
    <FlatList ref={list} horizontal data={LOOKS} keyExtractor={l => l.id} style={{ height: STRIP, flexGrow: 0 }}
      extraData={[look, changed]} showsHorizontalScrollIndicator={false} contentContainerStyle={{ paddingHorizontal: EDGE }}
      initialNumToRender={6} maxToRenderPerBatch={4} windowSize={5}
      initialScrollIndex={Math.max(0, index - 2)} getItemLayout={(_, i) => ({ length: ITEM, offset: EDGE + ITEM * i, index: i })}
      renderItem={({ item }) => {
        const selected = item === look;
        const [, name, speed] = item.name.match(/^(.*?) (?:· )?(\S+)$/) ?? [, item.name, ''];
        return (
          <Pressable onPress={() => onPick(item)} style={s.item} accessibilityRole="button" accessibilityState={{ selected }}
            accessibilityLabel={`${item.name}, ${item.group}${changed(item) ? ', settings changed' : ''}`}>
            <Swatch look={item} width={68} selected={selected} />
            {changed(item) && <View style={s.dot} />}
            <Text style={[s.name, selected && { color: C.heading }]} numberOfLines={1} maxFontSizeMultiplier={1.15}>{name}</Text>
            <Text style={[s.speed, selected && { color: C.heading }]} numberOfLines={1} maxFontSizeMultiplier={1.15}>{speed}</Text>
          </Pressable>
        );
      }} />
  );
}

const s = StyleSheet.create({
  item: { width: ITEM, height: STRIP, alignItems: 'center' },
  name: { color: C.text, fontSize: 12, lineHeight: 16, fontWeight: '500', marginTop: 2 },
  speed: { color: C.faint, fontSize: 11, lineHeight: 14 },
  dot: { position: 'absolute', top: PX * 2, right: PX * 4, width: PX * 4, height: PX * 4, backgroundColor: C.secondary, borderWidth: PX / 2, borderColor: C.canvas },
});
