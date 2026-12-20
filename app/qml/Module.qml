import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// A collapsible Film Lab module (1.0 filmlab.header): bypass renders it at its defaults, reset
// returns its controls to their defaults through undo.
ColumnLayout {
    id: module
    required property string name
    property string title: name
    property bool open: true
    default property alias content: body.data

    objectName: "module:" + name
    enabled: { grade.revision; return grade.enabled("module:" + name) }
    spacing: 6
    Layout.fillWidth: true

    RowLayout {
        Layout.fillWidth: true
        ToolButton {
            objectName: "collapse"
            text: module.open ? "▾" : "▸"
            onClicked: module.open = !module.open
            Accessible.name: (module.open ? "Collapse " : "Expand ") + module.title
        }
        Label { text: module.title.toUpperCase(); color: Theme.accent; font.bold: true; Layout.fillWidth: true }
        CheckBox {
            objectName: "bypass"
            text: "Bypass"
            Accessible.name: "Bypass " + module.title
            checked: { grade.revision; return grade.value("Bypass " + module.name) === 1 }
            onClicked: grade.choice("Bypass " + module.name, checked ? 1 : 0)
            ToolTip.visible: hovered
            ToolTip.text: "Render " + module.name + " at its defaults. Settings are kept."
        }
        Button {
            objectName: "reset"
            text: "Reset"
            Accessible.name: "Reset " + module.title
            onClicked: grade.reset(module.name)
            ToolTip.visible: hovered
            ToolTip.text: "Return " + module.name + " to its defaults"
        }
    }
    ColumnLayout {
        id: body
        visible: module.open
        spacing: 6
        Layout.fillWidth: true
        Layout.leftMargin: 6
    }
    Rectangle { color: Theme.border; implicitHeight: 1; Layout.fillWidth: true }
}
