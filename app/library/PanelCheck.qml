import QtQuick
import QtQuick.Controls.Basic
import Lumen

// Charcoal check box: amber when checked.
CheckBox {
    id: control
    indicator: Rectangle {
        x: control.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 16
        implicitHeight: 16
        radius: 3
        color: control.checked ? Theme.accent : Theme.raised
        border.color: control.visualFocus ? Theme.accent : Theme.border
        Text { anchors.centerIn: parent; text: "✓"; visible: control.checked; color: Theme.accentText; font.pixelSize: 12 }
    }
    contentItem: Label {
        text: control.text
        color: control.enabled ? Theme.text : Theme.muted
        leftPadding: control.indicator.width + 6
        verticalAlignment: Text.AlignVCenter
    }
}
