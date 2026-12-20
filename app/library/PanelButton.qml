import QtQuick
import QtQuick.Controls.Basic
import Lumen

// Flat graphite button; `primary` takes the amber accent (one per view).
Button {
    id: control
    property bool primary: false
    font.pixelSize: 13
    contentItem: Label {
        text: control.text
        font: control.font
        color: !control.enabled ? Theme.faint : control.primary ? Theme.accentText : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        implicitWidth: 72
        implicitHeight: 32
        radius: Theme.radius
        color: control.primary && control.enabled ? (control.down ? Qt.darker(Theme.accent, 1.12) : control.hovered ? Qt.lighter(Theme.accent, 1.06) : Theme.accent)
                                                  : control.down || control.checked ? Theme.hover : control.hovered ? Theme.hover : Theme.raised
        border.color: control.visualFocus ? (control.primary ? Theme.text : Theme.accent) : "transparent"
        border.width: control.visualFocus ? 2 : 1
    }
}
