import QtQuick
import QtQuick.Controls.Basic
import Lumen

// A small button that is only a pixel icon: `name` is its tooltip and its screen-reader name.
// `filled` keeps the box behind the icon visible, for buttons over a picture.
AbstractButton {
    id: control
    property string glyph
    property string name
    property int px: Theme.px
    property bool filled: false
    property color ink: hovered || visualFocus ? Theme.text : Theme.faint
    implicitWidth: 28
    implicitHeight: 28
    focusPolicy: Qt.TabFocus
    Accessible.name: name
    ToolTip.visible: hovered && name !== ""
    ToolTip.delay: 500
    ToolTip.text: name
    contentItem: Item { PixelIcon { anchors.centerIn: parent; name: control.glyph; px: control.px; color: control.ink } }
    background: PixelBox {
        visible: control.filled || control.hovered || control.visualFocus
        color: control.hovered ? Theme.hover : Theme.panel
        border: control.visualFocus ? Theme.accent : control.filled ? Theme.line : Theme.hover
    }
}
