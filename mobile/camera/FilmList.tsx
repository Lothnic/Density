import { Modal, Pressable, ScrollView, StyleSheet, Text, useWindowDimensions, View } from 'react-native';
import { SafeAreaProvider, SafeAreaView } from 'react-native-safe-area-context';
import { useReducedMotion } from 'react-native-reanimated';
import { C, FONT } from '../theme';
import PixelButton from '../ui/PixelButton';
import { GROUPS, LOOKS, type Look } from './looks';
import Swatch from './Swatch';

/** All looks by group, three to a row, with the last few you shot with on top. */
export default function FilmList({ look, recent, onPick, onClose }: { look: Look; recent: string[]; onPick: (look: Look) => void; onClose: () => void }) {
  const width = Math.floor((useWindowDimensions().width - 2 * 16 - 2 * 8) / 3);
  const still = useReducedMotion();
  const last = recent.map(id => LOOKS.find(l => l.id === id)!).slice(0, 3);
  const groups = last.length ? [{ title: 'Recently shot', looks: last }, ...GROUPS] : GROUPS;
  return (
    <Modal visible animationType={still ? 'none' : 'slide'} statusBarTranslucent navigationBarTranslucent onRequestClose={onClose}>
      <SafeAreaProvider>
        <SafeAreaView style={{ flex: 1, backgroundColor: C.canvas }}>
          <View style={s.bar}>
            <Text style={s.title} accessibilityRole="header">Films</Text>
            <PixelButton icon="close" kind="bare" accessibilityLabel="Close" onPress={onClose} />
          </View>
          <ScrollView contentContainerStyle={{ paddingHorizontal: 16, paddingBottom: 24 }}>
            {groups.map(g => (
              <View key={g.title}>
                <Text style={s.group} accessibilityRole="header">{g.title}</Text>
                <View style={s.grid}>
                  {g.looks.map(l => (
                    <Pressable key={l.id} onPress={() => onPick(l)} style={{ width }} accessibilityRole="button"
                      accessibilityLabel={`${l.name}, ${l.detail}`} accessibilityState={{ selected: l === look }}>
                      <Swatch look={l} width={width} selected={l === look} />
                      <Text style={[s.name, l === look && { color: C.heading }]} numberOfLines={2}>{l.name}</Text>
                      <Text style={s.detail} numberOfLines={2}>{l.detail}</Text>
                    </Pressable>
                  ))}
                </View>
              </View>
            ))}
          </ScrollView>
        </SafeAreaView>
      </SafeAreaProvider>
    </Modal>
  );
}

const s = StyleSheet.create({
  bar: { height: 56, flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between', paddingLeft: 16, paddingRight: 4 },
  title: { fontFamily: FONT.title, fontVariant: ['no-common-ligatures'], fontSize: 26, color: C.text },
  group: { color: C.heading, fontSize: 15, fontWeight: '500', paddingTop: 16, paddingBottom: 8 },
  grid: { flexDirection: 'row', flexWrap: 'wrap', columnGap: 8, rowGap: 14 },
  name: { color: C.text, fontSize: 13, lineHeight: 17, fontWeight: '500', marginTop: 5 },
  detail: { color: C.faint, fontSize: 12, lineHeight: 15 },
});
