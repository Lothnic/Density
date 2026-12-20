import QtQuick
import QtQuick.Controls.Basic
import Lumen

// Charcoal button; `primary` takes the amber accent (one per workspace).
Button {
    id: control
    property bool primary: false
    contentItem: Label {
        text: control.text
        color: !control.enabled ? Theme.muted : control.primary ? Theme.accentText : Theme.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        implicitWidth: 72
        implicitHeight: 30
        radius: 5
        color: control.primary && control.enabled ? Theme.accent : control.checked || control.hovered ? Theme.border : Theme.raised
        border.color: control.visualFocus ? Theme.accent : Theme.border
    }
}
