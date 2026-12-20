import QtQuick
import QtQuick.Controls.Basic
import Lumen

// Combo box in the pixel style: a stepped box, a pixel chevron, a stepped popup with a hard shadow.
ComboBox {
    id: control
    implicitHeight: 32
    font.pixelSize: 13
    contentItem: Label {
        leftPadding: 10
        rightPadding: 4
        text: control.displayText
        font: control.font
        color: control.enabled ? Theme.text : Theme.faint
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    indicator: PixelIcon {
        name: "updown"
        px: 1
        color: control.hovered ? Theme.text : Theme.muted
        x: control.width - width - 10
        y: (control.height - height) / 2
    }
    background: PixelBox {
        implicitWidth: 120
        color: control.down || control.hovered ? Theme.hover : Theme.raised
        border: control.visualFocus ? Theme.accent : Theme.line
    }
    popup.background: PixelBox { color: Theme.raised; border: Theme.line; shadow: 2 }
}
