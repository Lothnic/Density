import QtQuick
import Lumen

// A box in the pixel style: stepped corners (one pixel notched out of each corner, the next pixel in
// drawn), a crisp `px`-wide border and an optional hard shadow offset down-right (no blur). Plain
// rectangles, so it scales and recolours like any Rectangle.
Item {
    id: box
    property color color: Theme.raised
    property color border: Theme.line
    property color shadowColor: Theme.shadow
    property int px: Theme.px       // pixel size; also the border width
    property int shadow: 0          // shadow offset in pixels (0: none)
    property bool borderVisible: true

    component Notched: Item {       // a rectangle with one pixel cut from each corner
        property color fill
        property int p
        Rectangle { x: parent.p; width: parent.width - 2 * parent.p; height: parent.height; color: parent.fill }
        Rectangle { y: parent.p; height: parent.height - 2 * parent.p; width: parent.width; color: parent.fill }
    }
    Notched {
        visible: box.shadow > 0
        x: box.shadow * box.px; y: x
        width: box.width; height: box.height
        fill: box.shadowColor; p: box.px
    }
    Notched {
        width: box.width; height: box.height
        fill: box.borderVisible ? box.border : box.color; p: box.px
    }
    Notched {
        visible: box.borderVisible
        x: box.px; y: box.px
        width: box.width - 2 * box.px; height: box.height - 2 * box.px
        fill: box.color; p: box.px
    }
}
