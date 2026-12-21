pragma Singleton
import QtQuick
import QtCore

// 2.1 "pixel" theme from one five-colour palette (sage #6C9A8B, salmon #E8998D, blush #EED2CC,
// cream #FBF7F4, copper #A1683A), in a light set (cream surfaces) and a dark set (near-black surfaces with a faint warm tint,
// the palette as accents and text). Each colour is `dark ? <dark> : <light>`, so a switch is live.
// Sage marks what is active (tab, slider fill, toggles, focus); salmon is the second accent (changed
// dots, the Export action); copper draws headings and selected outlines. The canvas around the photo
// stays neutral grey in both sets: colour judgement needs it. Pairs are checked by tools/contrast.py
// (WCAG AA, both sets) and listed in docs/2.1-ui.md.
QtObject {
    id: theme
    // "system" follows the desktop's colour scheme; "light" and "dark" pin one. Saved between runs.
    property Settings store: Settings { category: "appearance"; property string mode: "system" }
    readonly property string mode: store.mode
    function setMode(m) { store.mode = m }
    property bool dark: mode === "dark" || (mode === "system" && Qt.styleHints.colorScheme === Qt.ColorScheme.Dark)

    // Surfaces.
    readonly property color canvas: dark ? "#0d0d0d" : "#2e2e2e"       // behind the photo (neutral)
    readonly property color canvasText: dark ? "#e3e3e3" : "#e8e8e8"   // text drawn on the canvas
    readonly property color window: dark ? "#0b0a09" : "#f3e7e1"       // top bar, status bar
    readonly property color panel: dark ? "#100e0d" : "#fbf7f4"        // sidebars
    readonly property color raised: dark ? "#1a1715" : "#f6ede9"       // fields, buttons, menus
    readonly property color hover: dark ? "#272220" : "#eed2cc"        // hovered or pressed (blush)
    readonly property color border: dark ? "#221d1a" : "#e2cdc4"       // separators between areas
    readonly property color line: dark ? "#7a685d" : "#8b6f60"         // control outlines, slider groove

    // Text.
    readonly property color text: dark ? "#fbf7f4" : "#2e1f16"         // primary (cream / ink)
    readonly property color muted: dark ? "#e2cbc4" : "#594538"        // labels, values, status
    readonly property color faint: dark ? "#c0a89e" : "#6b5345"        // section titles, hints, disabled

    // Accents.
    readonly property color accent: dark ? "#6c9a8b" : "#5a8777"      // sage (deepened on cream for 3:1): active state, fills, focus
    readonly property color accentText: dark ? "#13201b" : "#16241f"   // glyphs on sage (no body text there)
    readonly property color accentSoft: dark ? "#16241f" : "#dde9e4"  // selected background
    readonly property color accentInk: dark ? "#9dc6b8" : "#395f51"    // sage as text
    readonly property color secondary: "#e8998d"                       // salmon: changed dot, Export
    readonly property color secondaryText: dark ? "#2a1712" : "#2e1f16"
    readonly property color secondaryInk: dark ? "#e8998d" : "#b75a49" // salmon as a mark on the surface (changed dot)
    readonly property color copper: dark ? "#c98a55" : "#a1683a"       // outlines of the selected item
    readonly property color heading: dark ? "#dea374" : "#7a4a22"      // copper as text

    // States.
    readonly property color success: dark ? "#9dc6b8" : "#395f51"
    readonly property color warning: dark ? "#f0a497" : "#9b4334"
    readonly property color error: dark ? "#f2877b" : "#a3302a"

    // Pixel style: hard offset shadows (no blur) and the dither texture's colour.
    readonly property color shadow: dark ? "#000000" : "#3b2a20"       // under buttons and popups
    readonly property color softShadow: dark ? "#000000" : "#e2cdc4"   // under panels and cards
    readonly property color dither: dark ? "#272220" : "#eed2cc"

    // Data colours (curves, histogram, HSL bands), drawn on the dark canvas: not UI chrome.
    readonly property var channels: ["#ff8980", "#81d9aa", "#87baff"]
    readonly property color luma: "#ffd096"
    readonly property var bands: ["#ef5858", "#f69942", "#ead644", "#61cf78", "#58dbdb", "#498def", "#945add", "#df53ad"]

    // 1.0 names the Basic style's palette roles use.
    readonly property color groove: line
    readonly property color fill: accent

    readonly property int sidebar: 260
    readonly property int adjustments: 380
    readonly property int radius: 0            // pixel corners are stepped (PixelBox), never rounded
    readonly property int px: 2                // one "pixel" of the pixel style, in logical pixels
    readonly property string mono: "DejaVu Sans Mono"
    readonly property string pixel: "Pixelify Sans"   // the large panel titles and the empty-state heading only
    readonly property string bitmap: "Silkscreen"     // the wordmark
    // Pixelify's "fi" ligature draws a different letter shape: set with ligatures off.
    readonly property var plainLetters: ({ "liga": 0, "clig": 0 })
}
