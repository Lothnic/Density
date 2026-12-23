import { Pressable, StyleSheet, Text, View, type AccessibilityState, type StyleProp, type ViewStyle } from 'react-native';
import { C, PX, TOUCH } from '../theme';
import PixelBox from './PixelBox';
import PixelIcon, { type IconName } from './PixelIcon';

// plain: outlined. primary: the one main action on a screen (salmon). active: a control that is on (sage). bare: no box.
const KINDS = {
  plain: { fill: C.raised, border: C.line, ink: C.text },
  primary: { fill: C.secondary, border: C.secondary, ink: C.secondaryText },
  active: { fill: C.accentSoft, border: C.accent, ink: C.accentInk },
  bare: { fill: null, border: null, ink: C.text },
} as const;

type Props = {
  onPress: () => void;
  label?: string;
  icon?: IconName;
  kind?: keyof typeof KINDS;
  /** Required when there is no `label`. */
  accessibilityLabel?: string;
  accessibilityHint?: string;
  accessibilityState?: AccessibilityState;
  disabled?: boolean;
  /** Position and size. At least 48 x 48 dp unless you say otherwise. */
  style?: StyleProp<ViewStyle>;
};

/** A button in the pixel style. It sinks into its shadow while pressed. */
export default function PixelButton({ onPress, label, icon, kind = 'plain', disabled = false, style, accessibilityLabel = label, accessibilityHint, accessibilityState }: Props) {
  const { fill, border, ink } = KINDS[kind];
  return (
    <Pressable onPress={onPress} disabled={disabled} accessibilityRole="button" accessibilityLabel={accessibilityLabel}
      accessibilityHint={accessibilityHint} accessibilityState={{ disabled, ...accessibilityState }}
      style={[{ minWidth: TOUCH, minHeight: TOUCH, opacity: disabled ? 0.45 : 1 }, style]}>
      {({ pressed }) => (
        <View style={[s.fill, pressed && { transform: [{ translateX: PX }, { translateY: PX }] }]}>
          {fill && <PixelBox style={StyleSheet.absoluteFill} color={pressed && kind === 'plain' ? C.pressed : fill} border={border} shadow={!pressed} />}
          {icon && <PixelIcon name={icon} color={ink} />}
          {label && <Text style={{ color: ink, fontSize: 15, fontWeight: '500' }} numberOfLines={1}>{label}</Text>}
        </View>
      )}
    </Pressable>
  );
}

const s = StyleSheet.create({
  fill: { flexGrow: 1, flexDirection: 'row', alignItems: 'center', justifyContent: 'center', gap: 8, paddingHorizontal: 14 },
});
