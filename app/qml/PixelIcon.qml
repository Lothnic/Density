import QtQuick
import Lumen

// Pixel icons on an 8 x 8 grid, drawn at `px` logical pixels a cell (16 px at the default 2), in the
// current text colour unless `color` is set. `#` is a filled cell.
Canvas {
    id: icon
    property string name
    property color color: Theme.text
    property int px: Theme.px
    implicitWidth: 8 * px
    implicitHeight: 8 * px
    renderTarget: Canvas.Image
    antialiasing: false
    onColorChanged: requestPaint()
    onNameChanged: requestPaint()
    onPxChanged: requestPaint()

    readonly property var glyphs: ({
        "undo":    ["..#.....", ".##.....", "######..", ".##...#.", "..#...#.", "......#.", "..####..", "........"],
        "redo":    [".....#..", ".....##.", "..######", ".#...##.", ".#...#..", ".#......", "..####..", "........"],
        "more":    ["........", "........", "........", "##.##.##", "##.##.##", "........", "........", "........"],
        "right":   ["..#.....", "..##....", "...##...", "....##..", "...##...", "..##....", "..#.....", "........"],
        "down":    ["........", "#......#", "##....##", ".##..##.", "..####..", "...##...", "........", "........"],
        "up":      ["........", "...##...", "..####..", ".##..##.", "##....##", "#......#", "........", "........"],
        "updown":  ["...##...", "..####..", ".##..##.", "........", "........", ".##..##.", "..####..", "...##..."],
        "eye":     ["........", "..####..", ".#....#.", "#..##..#", "#..##..#", ".#....#.", "..####..", "........"],
        "export":  ["...##...", "..####..", ".#.##.#.", "...##...", "...##...", "#......#", "#......#", "########"],
        "folder":  ["........", "###.....", "#..####.", "#......#", "#......#", "#......#", "########", "........"],
        "check":   ["........", "......##", ".....##.", "#...##..", "##.##...", ".###....", "..#.....", "........"]
    })

    onPaint: {
        const g = getContext("2d")
        g.reset()
        const rows = glyphs[name]
        if (!rows) return
        g.fillStyle = color
        for (let y = 0; y < 8; ++y)
            for (let x = 0; x < 8; ++x)
                if (rows[y][x] === "#") g.fillRect(x * px, y * px, px, px)
    }
}
