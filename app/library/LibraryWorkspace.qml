import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Library workspace (1.0 library.Library): imported folders, search by name, thumbnail grid,
// missing items and relink. Double-click opens an item; a missing one asks for its new location.
Rectangle {
    id: root
    color: Theme.panel
    readonly property alias model: library
    readonly property alias grid: grid
    signal openMedia(string path)

    // Covers the viewer underneath: its controls and pan/zoom take no clicks or wheel through this.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }

    LibraryModel {
        id: library
        onOpenMedia: path => root.openMedia(path)
        onRelinkNeeded: (row, name) => { locate.row = row; locate.title = "Locate " + name; locate.open() }
        onWarning: message => { warn.text = message; warn.open() }
    }
    FolderDialog { id: importFolder; title: "Import a folder"; onAccepted: library.importPath(selectedFolder) }
    FileDialog {
        id: locate
        property int row: -1
        onAccepted: library.relink(row, selectedFile)
    }
    MessageDialog { id: warn; title: "Lumen Desk"; buttons: MessageDialog.Ok }

    RowLayout {
        anchors.fill: parent
        spacing: 0
        // Folders: everything, or one imported folder.
        ListView {
            id: folders
            objectName: "folders"
            Layout.preferredWidth: Theme.sidebar
            Layout.fillHeight: true
            clip: true
            model: [""].concat(library.folders)
            header: Label { text: "FOLDERS"; color: Theme.muted; font.pixelSize: 11; padding: 10 }
            delegate: ItemDelegate {
                required property string modelData
                width: ListView.view.width
                highlighted: library.folder === modelData
                text: modelData === "" ? "All media" : modelData.split("/").pop()
                contentItem: Label { text: parent.text; color: parent.highlighted ? Theme.accent : Theme.text; elide: Text.ElideMiddle }
                background: Rectangle { color: parent.highlighted ? Theme.raised : "transparent" }
                onClicked: library.folder = modelData
                ToolTip.visible: hovered && modelData !== ""
                ToolTip.text: modelData
            }
        }
        Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 10
            spacing: 8
            RowLayout {
                spacing: 8
                PanelButton { text: "Import folder"; primary: true; onClicked: importFolder.open() }
                PanelButton { objectName: "rescan"; text: "Rescan"; enabled: !library.busy; onClicked: library.rescan() }
                PanelButton {
                    objectName: "relink"
                    text: "Relink"
                    // 1.0 relink: the selected missing item, else a hint in the note
                    onClicked: grid.currentItem && grid.currentItem.missing ? library.open(grid.currentIndex) : library.relink(-1, "")
                }
                TextField {
                    id: search
                    objectName: "search"
                    Layout.fillWidth: true
                    placeholderText: "Search by name"
                    color: Theme.text
                    placeholderTextColor: Theme.muted
                    background: Rectangle { color: Theme.raised; radius: 5; border.color: search.activeFocus ? Theme.accent : Theme.border }
                    onTextChanged: library.query = text
                    Keys.onDownPressed: grid.forceActiveFocus()
                }
            }
            GridView {
                id: grid
                objectName: "grid"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                cellWidth: 176
                cellHeight: 176
                currentIndex: -1
                model: library
                // Keyboard: Tab focuses the grid, arrows select, Return opens (1.0 QListWidget).
                activeFocusOnTab: true
                onActiveFocusChanged: if (activeFocus && currentIndex < 0 && count > 0) currentIndex = 0
                Keys.onReturnPressed: if (currentIndex >= 0) library.open(currentIndex)
                Keys.onEnterPressed: if (currentIndex >= 0) library.open(currentIndex)
                delegate: Item {
                    id: cell
                    required property int index
                    required property string name
                    required property string info
                    required property string path
                    required property url thumb
                    required property bool missing
                    width: grid.cellWidth
                    height: grid.cellHeight
                    Rectangle {
                        anchors.fill: parent
                        anchors.margins: 4
                        radius: 6
                        color: grid.currentIndex === cell.index ? Theme.raised : "transparent"
                        border.color: grid.currentIndex === cell.index ? Theme.accent : "transparent"
                        Rectangle {
                            id: frame
                            x: 8; y: 8
                            width: parent.width - 16
                            height: 116
                            color: Theme.canvas
                            Image {
                                anchors.fill: parent
                                source: cell.thumb
                                asynchronous: true
                                fillMode: Image.PreserveAspectFit
                                sourceSize: Qt.size(256, 256)
                                opacity: cell.missing ? 0.35 : 1
                            }
                            Label {
                                anchors.centerIn: parent
                                visible: cell.missing
                                text: "MISSING"
                                color: Theme.accent
                                font.bold: true
                            }
                        }
                        Label { anchors.top: frame.bottom; anchors.topMargin: 4; x: 8; width: frame.width; text: cell.name; color: Theme.text; elide: Text.ElideMiddle }
                        Label { anchors.bottom: parent.bottom; anchors.bottomMargin: 6; x: 8; width: frame.width; text: cell.info; color: cell.missing ? Theme.accent : Theme.muted; font.family: Theme.mono; font.pixelSize: 11 }
                    }
                    ToolTip.visible: area.containsMouse
                    ToolTip.delay: 600
                    ToolTip.text: cell.path
                    MouseArea {
                        id: area
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: { grid.currentIndex = cell.index; grid.forceActiveFocus() }
                        onDoubleClicked: library.open(cell.index)
                    }
                }
            }
            Label { objectName: "note"; text: library.note; color: Theme.muted; font.pixelSize: 12; Layout.fillWidth: true; wrapMode: Text.Wrap }
        }
    }
    // 1.0 showEvent: refresh, then scan, each time the Library is shown.
    Component.onCompleted: library.rescan()
    onVisibleChanged: if (visible) library.rescan()
}
