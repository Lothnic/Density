pragma Singleton
import QtQuick

// 2.1 palette: warm graphite neutrals, one amber accent. Amber marks only what is active (selected
// tab, slider fill, checked state, focus, the primary action). Contrast pairs are checked by
// tools/contrast.py and listed in docs/2.1-ui.md.
QtObject {
    // Surfaces, darkest to lightest.
    readonly property color canvas: "#0f0e0d"    // behind the photo
    readonly property color window: "#161514"    // top bar, status bar
    readonly property color panel: "#1d1c1a"     // sidebars
    readonly property color raised: "#272523"    // fields, buttons, menus
    readonly property color hover: "#312f2c"     // hovered or pressed surface
    readonly property color border: "#2f2d2a"    // hairlines between areas
    readonly property color line: "#55514b"      // control outlines, slider groove

    // Text.
    readonly property color text: "#ece8e1"      // primary
    readonly property color muted: "#b6b0a6"     // secondary: labels, values, status
    readonly property color faint: "#a19b91"     // tertiary: section titles, hints, disabled

    // Accent.
    readonly property color accent: "#e2aa5f"    // refined amber
    readonly property color accentText: "#1a1309" // text on amber
    readonly property color accentSoft: "#3a2e1f" // selected item background

    // States.
    readonly property color success: "#7cc492"
    readonly property color warning: "#e6bd57"
    readonly property color error: "#ec7d73"

    // Data colours (curves, histogram, HSL bands): not UI chrome.
    readonly property var channels: ["#ff8980", "#81d9aa", "#87baff"]
    readonly property color luma: "#ffd096"
    readonly property var bands: ["#ef5858", "#f69942", "#ead644", "#61cf78", "#58dbdb", "#498def", "#945add", "#df53ad"]

    // 1.0 names the Basic style's palette roles use.
    readonly property color groove: line
    readonly property color fill: accent

    readonly property int sidebar: 260
    readonly property int adjustments: 380
    readonly property int radius: 6
    readonly property string mono: "DejaVu Sans Mono"
}
