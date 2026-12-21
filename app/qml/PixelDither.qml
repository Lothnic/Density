import QtQuick
import Lumen

// A 50 % checker dither of `color` in `px`-sized cells, for headers, the empty state and the age pad.
// Transparent between the cells, so it textures whatever is under it.
Canvas {
    id: dither
    property color color: Theme.dither
    property int px: Theme.px
    renderTarget: Canvas.Image
    antialiasing: false
    onColorChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onPaint: {
        const g = getContext("2d")
        g.reset()
        g.fillStyle = color
        for (let y = 0; y * px < height; ++y)
            for (let x = y % 2; x * px < width; x += 2)
                g.fillRect(x * px, y * px, px, px)
    }
}
