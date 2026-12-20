import QtQuick
import QtQuick.Controls.Basic
import Lumen

// Pixel button: a stepped box with a hard shadow that the button sinks into when pressed. `primary`
// takes the salmon accent (one per view); `glyph` puts a pixel icon before the text.
Button {
    id: control
    property bool primary: false
    property string glyph
    font.pixelSize: 13
    font.family: Theme.pixel; font.features: Theme.plainLetters
    leftPadding: 12
    rightPadding: 12
    readonly property int sink: control.down ? 2 : 0
    contentItem: Row {
        spacing: 6
        leftPadding: control.sink
        topPadding: control.sink
        PixelIcon {
            visible: control.glyph !== ""
            name: control.glyph
            anchors.verticalCenter: parent.verticalCenter
            color: label.color
        }
        Label {
            id: label
            text: control.text
            font: control.font
            height: parent.height
            color: !control.enabled ? Theme.faint : control.primary ? Theme.secondaryText : Theme.text
            verticalAlignment: Text.AlignVCenter
        }
    }
    background: PixelBox {
        implicitWidth: 72
        implicitHeight: 32
        x: control.sink; y: control.sink
        width: control.width - 2; height: control.height - 2
        shadow: control.down || !control.enabled ? 0 : 1
        color: control.primary && control.enabled ? (control.hovered ? Qt.lighter(Theme.secondary, 1.05) : Theme.secondary)
                                                  : control.down || control.checked || control.hovered ? Theme.hover : Theme.raised
        border: control.visualFocus ? Theme.accent : control.primary ? Theme.shadow : Theme.line
    }
}
