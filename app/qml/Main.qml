import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Shell (1.0 shell.py and main.Desk's chrome): top bar (workspaces, project, file actions, undo/redo,
// compare), collapsible sidebars (Tab), central canvas, bottom panel, status area, 1.0's keyboard
// shortcuts, open by dialog or drop, and the project prompts. State and actions live in `desk`.
// Workspace contents are placeholders the lanes fill in.
ApplicationWindow {
    id: window
    width: 1280
    height: 820
    visible: true
    title: "Lumen Desk"
    color: Theme.window

    readonly property var workspaces: ["Library", "Develop", "Film Lab", "Motion", "Microscope", "Deliver"]
    property bool collapsed: false   // Tab hides both sidebars (shell.toggle)
    property bool histogram: true    // status area toggle, read by the scopes
    readonly property string rawFilter: "Camera RAW (*.dng *.cr2 *.cr3 *.nef *.arw *.raf *.orf *.rw2)"

    function chooseMedia() { openDialog.open() }
    function chooseEdit() { editDialog.open() }
    function saveEdit() { if (desk.requireMedia()) saveDialog.open() }
    // shell.toggle: text fields keep Tab for focus traversal; elsewhere Tab collapses the sidebars.
    function toggleSidebars() {
        const item = window.activeFocusItem
        if (item instanceof TextInput || item instanceof TextEdit) item.nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)
        else collapsed = !collapsed
    }
    readonly property var transportBackend: transport  // Motion: context property from setupEngine

    component Placeholder: Rectangle {
        property string label
        color: Theme.panel
        Label { anchors.centerIn: parent; text: parent.label; color: Theme.muted }
    }

    component ShellButton: Button {
        id: control
        focusPolicy: Qt.NoFocus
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
            border.color: control.checked ? Theme.accent : Theme.border
        }
    }

    component StatusLabel: Label { color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12 }

    component Prompt: Dialog {
        property alias text: message.text
        objectName: "prompt"
        title: "Lumen Desk"
        modal: true
        anchors.centerIn: Overlay.overlay
        standardButtons: Dialog.Yes | Dialog.No
        implicitWidth: Math.max(360, implicitContentWidth + leftPadding + rightPadding)  // Basic's single-button footer loops
        Label { id: message; color: Theme.text }
    }

    // 1.0 shortcuts (main.Desk buttons and shell). Space, arrows and Shift+I/O belong to the transport.
    Shortcut { objectName: "keyOpen"; sequence: "Ctrl+O"; onActivated: window.chooseMedia() }
    Shortcut { objectName: "keySave"; sequence: "Ctrl+S"; onActivated: window.saveEdit() }
    Shortcut { objectName: "keyExport"; sequence: "Ctrl+E"; onActivated: desk.requestExport() }
    Shortcut { objectName: "keyUndo"; sequence: "Ctrl+Z"; onActivated: desk.undo() }
    Shortcut { objectName: "keyRedo"; sequence: "Ctrl+Shift+Z"; onActivated: desk.redo() }
    Shortcut { objectName: "keyCompare"; sequence: "B"; onActivated: desk.compare = desk.compare === 1 ? 0 : 1 }
    Shortcut { objectName: "keyLibrary"; sequence: "Ctrl+L"; onActivated: desk.workspace = 0 }
    Shortcut { objectName: "keySidebars"; sequence: "Tab"; onActivated: window.toggleSidebars() }

    FileDialog {
        id: openDialog
        objectName: "openDialog"
        title: "Open a photo or video"
        nameFilters: ["Media (*)", window.rawFilter]
        onAccepted: desk.open(selectedFile)
    }
    FileDialog {
        id: editDialog
        objectName: "editDialog"
        title: "Open edit"
        nameFilters: ["Lumen edit (*.lumen)"]
        onAccepted: desk.open(selectedFile)
    }
    FileDialog {
        id: saveDialog
        objectName: "saveDialog"
        title: "Save edit"
        fileMode: FileDialog.SaveFile
        nameFilters: ["Lumen edit (*.lumen)"]
        onAccepted: desk.save(selectedFile)
    }
    FileDialog {
        id: locateDialog
        objectName: "locateDialog"
        property string missing
        title: "Locate " + missing.split(/[\\/]/).pop()
        onAccepted: desk.relink(selectedFile)
        onRejected: desk.cancelRelink()
    }

    Prompt {
        id: warning
        objectName: "warning"
        standardButtons: Dialog.Ok
    }
    Prompt {
        id: relinkPrompt
        objectName: "relinkPrompt"
        onAccepted: locateDialog.open()
        onRejected: desk.cancelRelink()
    }
    Prompt {
        id: mismatchPrompt
        objectName: "mismatchPrompt"
        property url candidate
        text: "This file differs from the original media. Use it anyway?"
        onAccepted: desk.relink(candidate, true)
        onRejected: desk.cancelRelink()
    }
    Prompt {
        id: recoveryPrompt
        objectName: "recoveryPrompt"
        text: "Restore the unsaved edit from your last session?"
        closePolicy: Popup.NoAutoClose
        onAccepted: desk.recover(true)
        onRejected: desk.recover(false)
    }

    Connections {
        target: desk
        function onWarning(message) { warning.text = message; warning.open() }
        function onRelinkNeeded(missing) {
            locateDialog.missing = missing
            relinkPrompt.text = "Media is missing:\n" + missing + "\n\nLocate it?"
            relinkPrompt.open()
        }
        function onConfirmMismatch(candidate) { mismatchPrompt.candidate = candidate; mismatchPrompt.open() }
        function onChanged() {
            if (tabs.currentIndex !== desk.workspace) tabs.currentIndex = desk.workspace
            if (desk.recoveryPending && !recoveryPrompt.visible) recoveryPrompt.open()
        }
    }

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
                currentIndex: desk.workspace
                onCurrentIndexChanged: desk.workspace = currentIndex
                background: null
                Repeater {
                    model: window.workspaces
                    TabButton {
                        required property string modelData
                        text: modelData
                        width: implicitWidth
                        focusPolicy: Qt.NoFocus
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
            Label {
                objectName: "projectName"
                text: desk.projectName
                color: Theme.muted
                elide: Text.ElideMiddle
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
            }
            ShellButton {
                text: "File"
                onClicked: fileMenu.open()
                Menu {
                    id: fileMenu
                    objectName: "fileMenu"
                    y: parent.height
                    MenuItem { text: "Open media…    Ctrl+O"; onTriggered: window.chooseMedia() }
                    MenuItem { text: "Open edit…"; onTriggered: window.chooseEdit() }
                    MenuItem { text: "Test chart"; onTriggered: desk.demo() }
                    MenuItem { text: "Save edit…    Ctrl+S"; onTriggered: window.saveEdit() }
                    MenuItem { text: "Export…    Ctrl+E"; onTriggered: desk.requestExport() }
                }
            }
            ShellButton { objectName: "undo"; text: "Undo"; enabled: desk.canUndo; onClicked: desk.undo() }
            ShellButton { objectName: "redo"; text: "Redo"; enabled: desk.canRedo; onClicked: desk.redo() }
            ShellButton {
                objectName: "compare"
                text: "Original"
                checkable: true
                checked: desk.compare === 1
                onClicked: desk.compare = checked ? 1 : 0
            }
            ShellButton {
                objectName: "split"
                text: "Split"
                checkable: true
                checked: desk.compare === 2
                onClicked: desk.compare = checked ? 2 : 0
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            Placeholder {
                objectName: "leftSidebar"
                visible: !window.collapsed
                label: "Media · Collections · Stocks · Recipes"
                Layout.preferredWidth: Theme.sidebar
                Layout.fillHeight: true
            }
            Rectangle { visible: !window.collapsed; Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 0
                ViewerCanvas {
                    objectName: "canvas"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    histogram: window.histogram
                    // main.Desk.dropEvent: the first dropped file opens (media or .lumen edit).
                    DropArea {
                        objectName: "drop"
                        anchors.fill: parent
                        onEntered: drag => drag.accepted = drag.hasUrls
                        onDropped: drop => { if (drop.hasUrls) { desk.open(drop.urls[0]); drop.accept() } }
                    }
                    // Motion: the transport's decoded frame covers the viewer while a clip is loaded.
                    Rectangle {
                        anchors.fill: parent
                        color: Theme.canvas
                        visible: desk.workspace === 3 && transport.loaded
                        Image {
                            objectName: "motionFrame"
                            anchors.fill: parent
                            anchors.margins: 8
                            asynchronous: true
                            fillMode: Image.PreserveAspectFit
                            source: parent.visible ? transport.frameUrl : ""
                        }
                    }
                    Microscope { anchors.fill: parent; visible: desk.workspace === 4 }
                }
                Placeholder {
                    objectName: "bottomPanel"
                    label: desk.workspace === 3 ? "Timeline" : "Filmstrip"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 96
                    visible: desk.workspace !== 3
                }
                Transport { objectName: "transport"; transport: window.transportBackend; Layout.fillWidth: true; Layout.preferredHeight: implicitHeight; visible: desk.workspace === 3; focus: visible }
            }
            Rectangle { visible: !window.collapsed; Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            StackLayout {
                objectName: "workspaceStack"
                visible: !window.collapsed
                currentIndex: desk.workspace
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
            StatusLabel { objectName: "status"; text: desk.status }
            Item { Layout.fillWidth: true }
            Button {
                id: histogramButton
                objectName: "histogram"
                text: "Histogram"
                checkable: true
                checked: window.histogram
                focusPolicy: Qt.NoFocus
                onCheckedChanged: window.histogram = checked
                contentItem: StatusLabel { text: histogramButton.text; color: histogramButton.checked ? Theme.accent : Theme.muted }
                background: null
            }
            StatusLabel { objectName: "colourSpace"; text: desk.colourSpace }
            StatusLabel {
                objectName: "resolution"
                text: desk.hasMedia ? desk.resolution
                                    : viewer.generation > 0 ? viewer.imageSize.width + " × " + viewer.imageSize.height : "—"
            }
            StatusLabel { objectName: "playbackRate"; text: desk.playbackRate }
            StatusLabel { objectName: "renderer"; text: desk.renderer }
        }
    }
}
