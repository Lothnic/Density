import { useMemo } from 'react';
import { Modal, Pressable, SectionList, StyleSheet, Text, View } from 'react-native';
import { useReducedMotion } from 'react-native-reanimated';
import { SafeAreaProvider, SafeAreaView } from 'react-native-safe-area-context';
import LumenCore, { type Film } from '../modules/lumen-core/src';
import { C, TOUCH } from '../theme';
import PixelButton from '../ui/PixelButton';

/** Choose the film for a shot that was kept undeveloped. Not camera/FilmList: that also offers looks the core cannot develop. */
export default function FilmPicker({ onPick, onClose }: { onPick: (film: Film) => void; onClose: () => void }) {
  const still = useReducedMotion();
  const sections = useMemo(() => {
    const films = LumenCore.films();
    const group = (f: Film) => f.category.split(' · ')[0];
    return [...new Set(films.map(group))].map(title => ({ title, data: films.filter(f => group(f) === title) }));
  }, []);
  return (
    <Modal visible animationType={still ? 'none' : 'slide'} statusBarTranslucent navigationBarTranslucent onRequestClose={onClose}>
      <SafeAreaProvider>
        <SafeAreaView style={s.root}>
          <View style={s.bar}>
            <PixelButton kind="bare" icon="close" accessibilityLabel="Cancel" onPress={onClose} />
            <Text style={s.title} accessibilityRole="header">Develop with…</Text>
          </View>
          <SectionList sections={sections} keyExtractor={f => f.key} stickySectionHeadersEnabled
            renderSectionHeader={({ section }) => <Text style={s.group} accessibilityRole="header">{section.title}</Text>}
            renderItem={({ item }) => (
              <Pressable onPress={() => onPick(item)} accessibilityRole="button" accessibilityLabel={`${item.name}, ISO ${item.iso}`}
                style={({ pressed }) => [s.film, pressed && { backgroundColor: C.pressed }]}>
                <Text style={s.name}>{item.name}</Text>
                <Text style={s.iso}>ISO {item.iso}</Text>
              </Pressable>
            )} />
        </SafeAreaView>
      </SafeAreaProvider>
    </Modal>
  );
}

const s = StyleSheet.create({
  root: { flex: 1, backgroundColor: C.panel },
  bar: { minHeight: 56, flexDirection: 'row', alignItems: 'center', paddingHorizontal: 4, borderBottomWidth: 2, borderColor: C.border },
  title: { color: C.text, fontSize: 18, fontWeight: '500' },
  group: { color: C.heading, backgroundColor: C.panel, fontSize: 14, fontWeight: '500', paddingHorizontal: 16, paddingTop: 16, paddingBottom: 6 },
  film: { minHeight: TOUCH, flexDirection: 'row', alignItems: 'center', gap: 12, paddingHorizontal: 16, paddingVertical: 8 },
  name: { flex: 1, color: C.text, fontSize: 16 },
  iso: { color: C.faint, fontSize: 13 },
});
