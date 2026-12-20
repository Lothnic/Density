import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// A Film Lab module (1.0 filmlab.header). The header opens it (the panel keeps one open; Alt-click
// keeps the others), shows a dot when any of its controls is off its default, and holds the "…"
// menu: Reset (through undo) and Turn off (1.0 Bypass: render at defaults, settings kept).
// `content` holds the essential rows; `more` the rest, behind "More".
ColumnLayout {
    id: module
    required property string name
    property string title: name
    property string hint                 // header tooltip
    property bool open: false
    property bool moreOpen: false
    default property alias content: body.data
    property alias more: moreBody.data
    signal toggled(bool keepOthers)

    readonly property bool off: { grade.revision; return grade.value("Bypass " + name) === 1 }
    readonly property bool edited: { grade.revision; return grade.edited(name) }

    objectName: "module:" + name
    enabled: { grade.revision; return grade.enabled("module:" + name) }
    spacing: 0
    Layout.fillWidth: true

    Rectangle {
        id: header
        objectName: "header"
        Layout.fillWidth: true
        implicitHeight: 40
        radius: Theme.radius
        color: headerMouse.containsMouse || header.activeFocus ? Theme.raised : "transparent"
        border.color: header.visualFocus ? Theme.accent : "transparent"
        property bool visualFocus: activeFocus
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: (module.open ? "Collapse " : "Expand ") + module.title
        Keys.onReturnPressed: e => module.toggled(e.modifiers & Qt.AltModifier)
        Keys.onEnterPressed: e => module.toggled(e.modifiers & Qt.AltModifier)

        MouseArea {
            id: headerMouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: mouse => module.toggled(mouse.modifiers & Qt.AltModifier)
        }
        ToolTip.visible: headerMouse.containsMouse && module.hint !== ""
        ToolTip.delay: 700
        ToolTip.text: module.hint

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 8
            anchors.rightMargin: 2
            spacing: 8
            Label {
                text: "›"
                color: Theme.faint
                font.pixelSize: 16
                rotation: module.open ? 90 : 0
                Behavior on rotation { NumberAnimation { duration: 120 } }
            }
            Label {
                text: module.title
                color: module.off ? Theme.faint : Theme.text
                font.pixelSize: 13
                font.weight: Font.DemiBold
            }
            Rectangle {
                objectName: "changed"
                visible: module.edited && !module.off
                implicitWidth: 6; implicitHeight: 6; radius: 3
                color: Theme.accent
                Accessible.name: module.title + " has changes"
            }
            Label { visible: module.off; text: "Off"; color: Theme.faint; font.pixelSize: 11 }
            Item { Layout.fillWidth: true }
            ToolButton {
                id: menuButton
                objectName: "moduleMenu"
                text: "…"
                focusPolicy: Qt.TabFocus
                implicitWidth: 32
                implicitHeight: 32
                Accessible.name: module.title + " options"
                onClicked: actions.open()
                contentItem: Label {
                    text: menuButton.text; color: menuButton.hovered || actions.visible ? Theme.text : Theme.faint
                    horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter; font.pixelSize: 15
                }
                background: Rectangle { radius: 4; color: menuButton.hovered || actions.visible ? Theme.hover : "transparent" }
                Menu {
                    id: actions
                    y: menuButton.height
                    MenuItem {
                        objectName: "reset"
                        text: "Reset " + module.title
                        Accessible.name: "Reset " + module.title
                        onClicked: grade.reset(module.name)
                    }
                    MenuItem {
                        objectName: "bypass"
                        text: "Turn off"
                        checkable: true
                        checked: module.off
                        Accessible.name: "Turn off " + module.title
                        onClicked: grade.choice("Bypass " + module.name, checked ? 1 : 0)
                    }
                }
            }
        }
    }
    ColumnLayout {
        id: body
        visible: module.open
        spacing: 6
        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.rightMargin: 4
        Layout.topMargin: 2
        Layout.bottomMargin: moreToggle.visible ? 0 : 12
    }
    Button {
        id: moreToggle
        objectName: "more"
        visible: module.open && moreBody.children.length > 0
        flat: true
        focusPolicy: Qt.TabFocus
        Layout.leftMargin: 4
        Layout.bottomMargin: module.moreOpen ? 0 : 8
        text: module.moreOpen ? "Less" : "More"
        Accessible.name: (module.moreOpen ? "Fewer " : "More ") + module.title + " settings"
        onClicked: module.moreOpen = !module.moreOpen
        contentItem: Label {
            text: moreToggle.text + (module.moreOpen ? "  ⌃" : "  ⌄")
            color: moreToggle.hovered ? Theme.text : Theme.muted
            font.pixelSize: 12
        }
        background: Rectangle { radius: 4; color: moreToggle.visualFocus ? Theme.raised : "transparent"; border.color: moreToggle.visualFocus ? Theme.accent : "transparent" }
    }
    ColumnLayout {
        id: moreBody
        visible: module.open && module.moreOpen
        spacing: 6
        Layout.fillWidth: true
        Layout.leftMargin: 8
        Layout.rightMargin: 4
        Layout.topMargin: 4
        Layout.bottomMargin: 12
    }
    Rectangle { color: Theme.border; implicitHeight: 1; Layout.fillWidth: true }
}
