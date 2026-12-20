import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// Shell: top bar (workspaces, project, undo/redo, compare), left sidebar, central canvas, right
// sidebar, bottom panel and status area. Workspace contents are placeholders the lanes fill in.
ApplicationWindow {
    id: window
    width: 1280
    height: 820
    visible: true
    title: "Lumen Desk"
    color: Theme.window

    readonly property var workspaces: ["Library", "Develop", "Film Lab", "Motion", "Microscope", "Deliver"]
    property string projectName: "Untitled"

    component Placeholder: Rectangle {
        property string label
        color: Theme.panel
        Label { anchors.centerIn: parent; text: parent.label; color: Theme.muted }
    }

    component ShellButton: Button {
        id: control
        contentItem: Label {
            text: control.text
            color: control.enabled ? Theme.text : Theme.muted
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            implicitWidth: 72
            implicitHeight: 32
            radius: 5
            color: control.checked || control.hovered ? Theme.border : Theme.raised
            border.color: control.visualFocus ? Theme.accent : Theme.border
        }
    }

    Shortcut { sequences: [StandardKey.Undo]; onActivated: grade.undo() }
    Shortcut { sequences: [StandardKey.Redo, "Ctrl+Shift+Z"]; onActivated: grade.redo() }

    header: Rectangle {
        height: 48
        color: Theme.window
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            spacing: 12
            Label { text: "LUMEN  DESK"; color: Theme.accent; font.bold: true; font.pixelSize: 17 }
            TabBar {
                id: tabs
                objectName: "workspaces"
                currentIndex: 2  // Film Lab, 1.0's startup view
                background: null
                Repeater {
                    model: window.workspaces
                    TabButton {
                        required property string modelData
                        text: modelData
                        width: implicitWidth
                        contentItem: Label {
                            text: parent.text
                            color: parent.checked ? Theme.text : Theme.muted
                        }
                        background: Rectangle {
                            color: "transparent"
                            Rectangle {
                                anchors.bottom: parent.bottom
                                width: parent.width
                                height: 2
                                color: parent.parent.checked ? Theme.accent : "transparent"
                            }
                        }
                    }
                }
            }
            Label { text: window.projectName; color: Theme.muted; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
            ShellButton { objectName: "undo"; text: "Undo"; enabled: grade.canUndo; onClicked: grade.undo() }
            ShellButton { objectName: "redo"; text: "Redo"; enabled: grade.canRedo; onClicked: grade.redo() }
            ShellButton { id: compare; objectName: "compare"; text: "Compare"; checkable: true }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            Placeholder { label: "Media · Collections · Stocks · Recipes"; Layout.preferredWidth: Theme.sidebar; Layout.fillHeight: true }
            Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                Rectangle {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    color: Theme.canvas
                    Image {
                        id: canvas
                        objectName: "canvas"
                        anchors.fill: parent
                        anchors.margins: 8
                        asynchronous: true
                        fillMode: Image.PreserveAspectFit
                        source: "image://graph/grade/" + grade.revision
                    }
                }
                Placeholder { label: "Filmstrip · Timeline"; Layout.fillWidth: true; Layout.preferredHeight: 96 }
            }
            Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            StackLayout {
                objectName: "workspaceStack"
                currentIndex: tabs.currentIndex
                Layout.preferredWidth: Theme.adjustments
                Layout.fillWidth: false
                Layout.fillHeight: true
                Placeholder { label: "Library" }
                Adjustments { objectName: "develop"; title: "DEVELOP"; modules: ["Light", "Color", "Texture", "Optics"] }
                Adjustments { objectName: "filmLab"; title: "FILM LAB"; modules: ["Stock", "Expired", "Diffuse", "Prints"] }
                Placeholder { label: "Motion" }
                Placeholder { label: "Microscope" }
                Placeholder { label: "Deliver" }
            }
        }
    }

    footer: Rectangle {
        height: 28
        color: Theme.window
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            spacing: 20
            Label { text: "Histogram"; color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12 }
            Item { Layout.fillWidth: true }
            Label { text: "sRGB  →  sRGB"; color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12 }
            Label {
                objectName: "resolution"
                text: canvas.status === Image.Ready ? canvas.implicitWidth + " × " + canvas.implicitHeight : "—"
                color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12
            }
            Label { text: "Still"; color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12 }
            Label { text: "CPU"; color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12 }
        }
    }
}
