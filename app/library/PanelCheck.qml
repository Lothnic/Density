import QtQuick
import QtQuick.Controls.Basic
import Lumen

// Graphite check box: amber when checked.
CheckBox {
    id: control
    indicator: Rectangle {
        x: control.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 16
        implicitHeight: 16
        radius: 4
        color: control.checked ? Theme.accent : "transparent"
        border.color: control.visualFocus ? Theme.accent : control.checked ? Theme.accent : Theme.line
        border.width: control.visualFocus ? 2 : 1
        Text { anchors.centerIn: parent; text: "✓"; visible: control.checked; color: Theme.accentText; font.pixelSize: 11; font.bold: true }
    }
    contentItem: Label {
        text: control.text
        color: control.enabled ? Theme.text : Theme.faint
        leftPadding: control.indicator.width + 8
        verticalAlignment: Text.AlignVCenter
    }
}
