import { useEffect, useState } from 'react';
import { Alert, BackHandler, FlatList, Image, Pressable, StyleSheet, Text, useWindowDimensions, View } from 'react-native';
import { listRoll, type Shot } from './film/roll';

const GOLD = '#ffbe55', GRAY = '#afb6b7', BG = '#101313';

export default function FilmRoll({ onClose }: { onClose: () => void }) {
  const [shots, setShots] = useState<Shot[]>(listRoll);
  const [open, setOpen] = useState<Shot | null>(null);
  const { width } = useWindowDimensions();
  const cell = (width - 4) / 3;

  useEffect(() => {
    const sub = BackHandler.addEventListener('hardwareBackPress', () => {
      open ? setOpen(null) : onClose();
      return true;
    });
    return () => sub.remove();
  }, [open, onClose]);

  const remove = (shot: Shot) =>
    Alert.alert('Delete this shot?', undefined, [
      { text: 'Cancel', style: 'cancel' },
      { text: 'Delete', style: 'destructive', onPress: () => { shot.file.delete(); setOpen(null); setShots(listRoll()); } },
    ]);

  if (open)
    return (
      <View style={s.root}>
        <View style={s.bar}>
          <Pressable onPress={() => setOpen(null)} hitSlop={12}><Text style={s.gray}>‹ Film Roll</Text></Pressable>
          <Text style={s.gold}>{open.process}</Text>
          <Pressable onPress={() => remove(open)} hitSlop={12}><Text style={s.gray}>Delete</Text></Pressable>
        </View>
        <Image source={{ uri: open.uri }} style={{ flex: 1 }} resizeMode="contain" />
        <Text style={[s.gray, { padding: 12 }]}>{new Date(open.time).toLocaleString()}</Text>
      </View>
    );

  return (
    <View style={s.root}>
      <View style={s.bar}>
        <Pressable onPress={onClose} hitSlop={12}><Text style={s.gray}>‹ Camera</Text></Pressable>
        <Text style={s.gold}>FILM ROLL</Text>
        <Text style={[s.gray, { minWidth: 60, textAlign: 'right' }]}>{shots.length} {shots.length === 1 ? 'shot' : 'shots'}</Text>
      </View>
      {shots.length === 0 ? (
        <Text style={[s.gray, { marginTop: 80, textAlign: 'center' }]}>No shots yet. Everything you take lands here.</Text>
      ) : (
        <FlatList data={shots} numColumns={3} keyExtractor={x => x.uri} columnWrapperStyle={{ gap: 2 }}
          contentContainerStyle={{ gap: 2 }}
          renderItem={({ item }) => (
            <Pressable onPress={() => setOpen(item)} accessibilityLabel={`${item.process} shot`}>
              <Image source={{ uri: item.uri }} style={{ width: cell, height: cell * 4 / 3 }} />
            </Pressable>
          )} />
      )}
    </View>
  );
}

const s = StyleSheet.create({
  root: { flex: 1, backgroundColor: BG },
  bar: { height: 46, flexDirection: 'row', alignItems: 'center', justifyContent: 'space-between', paddingHorizontal: 16 },
  gold: { color: GOLD, fontWeight: '500', fontSize: 13, letterSpacing: 1 },
  gray: { color: GRAY, fontWeight: '500', fontSize: 13 },
});
