import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// Every keyboard shortcut and the mouse gestures that nothing on screen shows (F1 or ?).
Dialog {
    id: root
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    title: "Keyboard and mouse"
    padding: 16
    background: PixelBox { color: Theme.panel; border: Theme.line; shadow: 3 }
    header: RowLayout {
        Label { text: root.title; color: Theme.heading; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold; padding: 16; bottomPadding: 0; Layout.fillWidth: true }
        IconButton { id: closeButton; objectName: "closeShortcuts"; glyph: "close"; name: "Close"; Layout.topMargin: 10; Layout.rightMargin: 12; onClicked: root.close() }
    }
    onOpened: closeButton.forceActiveFocus()

    component Group: ColumnLayout {
        id: group
        property string title
        property var rows
        spacing: 5
        Layout.alignment: Qt.AlignTop
        Label { text: group.title; color: Theme.heading; font.pixelSize: 13; font.weight: Font.Medium; Layout.bottomMargin: 2 }
        Repeater {
            model: group.rows
            RowLayout {
                required property var modelData
                spacing: 12
                Accessible.role: Accessible.StaticText
                Accessible.name: modelData[0] + ": " + modelData[1]
                Item {
                    Layout.preferredWidth: 118
                    implicitHeight: keyText.implicitHeight + 6
                    PixelBox {
                        width: keyText.implicitWidth + 12; height: parent.height
                        color: Theme.raised
                        Label { id: keyText; anchors.centerIn: parent; text: parent.parent.parent.modelData[0]; color: Theme.text; font.pixelSize: 12 }
                    }
                }
                Label { text: parent.modelData[1]; color: Theme.muted; font.pixelSize: 12; Layout.preferredWidth: 190; wrapMode: Text.WordWrap }
            }
        }
    }

    contentItem: GridLayout {
        columns: 2
        columnSpacing: 28
        rowSpacing: 16
        Group {
            title: "Files"
            rows: [["Ctrl+O", "Open a photo or video"], ["Ctrl+S", "Save your edit"], ["Ctrl+E", "Export"], ["Ctrl+L", "Library"]]
        }
        Group {
            title: "Looking"
            rows: [["B", "Original on or off"], ["Hold Before / After", "Original while held"], ["Tab", "Hide or show the side panels"],
                   ["Scroll", "Zoom at the pointer"], ["Double-click", "Fit, or up close"],
                   ["Ctrl+0   Ctrl+1", "Fit, actual size"], ["Ctrl+−   Ctrl++", "Zoom out, zoom in"]]
        }
        Group {
            title: "Editing"
            rows: [["Ctrl+Z", "Undo"], ["Ctrl+Shift+Z", "Redo"], ["Double-click slider", "Type a value"],
                   ["← →", "Move the focused slider"], ["Shift+← →", "Ten steps at a time"], ["Delete", "Reset the focused control"],
                   ["Alt+click section", "Keep other sections open"]]
        }
        Group {
            title: "Getting around"
            rows: [["F6", "Move to the next panel"], ["Tab", "Next control, once in a panel"], ["Esc", "Back to the photo"],
                   ["Ctrl+PgUp   PgDn", "Previous, next workspace"], ["Return", "Use the selected film or look"], ["F", "Star the selected film"],
                   ["Space   ← →", "Clips: play, step a frame"],
                   ["Shift+I   Shift+O", "Clips: go to In, go to Out"]]
        }
    }
}
