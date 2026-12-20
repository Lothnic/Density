import QtQuick
import QtQuick.Controls.Basic
import Lumen

// Pixel check box: a stepped square, sage with a pixel check when checked.
CheckBox {
    id: control
    indicator: PixelBox {
        x: control.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        implicitWidth: 20
        implicitHeight: 20
        color: control.checked ? Theme.accent : Theme.raised
        border: control.visualFocus || control.checked ? Theme.accent : Theme.line
        PixelIcon { anchors.centerIn: parent; name: "check"; visible: control.checked; color: Theme.accentText }
    }
    contentItem: Label {
        text: control.text
        color: control.enabled ? Theme.text : Theme.faint
        leftPadding: control.indicator.width + 8
        verticalAlignment: Text.AlignVCenter
    }
}
