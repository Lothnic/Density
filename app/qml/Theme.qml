pragma Singleton
import QtQuick

// Charcoal with restrained amber accents (1.0 theme.qss). Amber is reserved for focus, selection
// and the primary action.
QtObject {
    readonly property color window: "#1c1c1d"
    readonly property color panel: "#202022"
    readonly property color raised: "#2a2a2c"
    readonly property color border: "#3a3a3d"
    readonly property color canvas: "#0f0f10"
    readonly property color text: "#e4e2dd"
    readonly property color muted: "#a3a19c"
    readonly property color accent: "#d9a45f"
    readonly property color accentText: "#161514"
    readonly property color groove: "#424245"  // 1.0 QSlider groove; Basic paints it with palette.midlight
    readonly property color fill: "#b88a50"    // 1.0 QSlider sub-page; Basic paints it with palette.dark
    readonly property int sidebar: 260
    readonly property int adjustments: 410
    readonly property string mono: "DejaVu Sans Mono"
}
