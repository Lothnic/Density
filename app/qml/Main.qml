import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Shell (1.0 shell.py and main.Desk's chrome): top bar (workspaces, project, file actions, undo/redo,
// compare), collapsible sidebars (Tab), central canvas, bottom panel, status area, 1.0's keyboard
// shortcuts, open by dialog or drop, and the project prompts. State and actions live in `desk`.
// Library and Deliver cover the canvas (as the Microscope does); Develop, Film Lab, Motion and Deliver
// keep the adjustments on the right. The left sidebar holds the recipe browser.
ApplicationWindow {
    id: window
    // 1280 x 820, clamped to the screen's free area (a 720 px screen keeps the status area visible).
    width: Math.min(1280, Screen.desktopAvailableWidth || 1280)
    height: Math.min(820, Screen.desktopAvailableHeight || 820)
    // 1.0's widgets set the window's minimum from their own: the top bar, the centre column's canvas
    // toolbar and transport row, and the sidebars unless Tab collapsed them.
    minimumWidth: Math.max(topBar.implicitWidth + 32, centre.Layout.minimumWidth
                           + (collapsed ? 0 : Theme.sidebar + Theme.adjustments + 2))
    minimumHeight: 600
    visible: true
    title: "Lumen Desk"
    color: Theme.window
    // Charcoal palette for every control and popup (Basic's light defaults otherwise).
    palette.window: Theme.panel
    palette.windowText: Theme.text
    palette.base: Theme.raised
    palette.alternateBase: Theme.panel
    palette.text: Theme.text
    palette.button: Theme.raised
    palette.buttonText: Theme.text
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.accentText
    palette.mid: Theme.border
    palette.dark: Theme.border
    palette.light: Theme.raised
    palette.placeholderText: Theme.muted
    palette.toolTipBase: Theme.raised
    palette.toolTipText: Theme.text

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
    readonly property var gradeModel: grade  // context property, unshadowed inside workspaces with a `grade`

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

    // Status texts keep their width; the status message takes what is left and elides.
    component StatusLabel: Label { color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12; Layout.minimumWidth: implicitWidth }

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
    // The workspace tabs take no focus (Tab is the sidebars): the next and previous workspace by key.
    Shortcut {
        objectName: "keyNextWorkspace"
        sequences: [StandardKey.NextChild, "Ctrl+PgDown"]
        onActivated: desk.workspace = (desk.workspace + 1) % window.workspaces.length
    }
    Shortcut {
        objectName: "keyPreviousWorkspace"
        sequences: [StandardKey.PreviousChild, "Ctrl+PgUp"]
        onActivated: desk.workspace = (desk.workspace + window.workspaces.length - 1) % window.workspaces.length
    }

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
            id: topBar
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
                Layout.preferredWidth: 160  // the window's minimum leaves it this much, whatever the name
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
        // main.Desk.keyPressEvent: frame keys no focused control takes reach the transport.
        focus: true
        Keys.onPressed: e => { if (transportBar.visible) transportBar.handleKey(e) }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            // Recipes (1.0 recipe_dialog.RecipeBrowser): thumbnails of the current grade, apply as one undo step.
            RecipesPanel {
                id: recipesPanel
                objectName: "leftSidebar"
                visible: !window.collapsed
                grade: window.gradeModel.map
                image: viewer.sourceImage
                onApplied: window.gradeModel.applyMap(model.grade)
                Layout.preferredWidth: Theme.sidebar
                Layout.fillHeight: true
            }
            Rectangle { visible: !window.collapsed; Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            ColumnLayout {
                id: centre
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumWidth: Math.max(canvas.toolbarWidth, transportBar.implicitWidth)
                spacing: 0
                ViewerCanvas {
                    id: canvas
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
                        // The hidden viewer controls underneath take no clicks, wheel or hover.
                        MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }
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
                    // Library (Ctrl+L, 1.0 library.Library): opening an item loads it for Develop.
                    LibraryWorkspace {
                        objectName: "library"
                        anchors.fill: parent
                        visible: desk.workspace === 0
                        onOpenMedia: path => { desk.openPath(path); if (desk.hasMedia) desk.workspace = 1 }
                    }
                    // Deliver (Ctrl+E, 1.0 main.Desk.export): the edit, its keyframes and the transport's trims.
                    DeliverWorkspace {
                        objectName: "deliver"
                        anchors.fill: parent
                        visible: desk.workspace === 5
                        source: desk.mediaPath
                        edit: window.gradeModel
                        start: window.transportBackend.inPoint
                        end: window.transportBackend.outPoint
                        // A new source resets the model's range after the transport took the edit's
                        // trims, and unchanged trims never re-fire the bindings: push them again.
                        onSourceChanged: if (window.transportBackend.loaded) {
                            model.start = window.transportBackend.inPoint
                            model.end = window.transportBackend.outPoint
                        }
                    }
                }
                Placeholder {
                    objectName: "bottomPanel"
                    label: desk.workspace === 3 ? "Timeline" : "Filmstrip"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 96
                    visible: desk.workspace !== 3
                }
                // main.Desk: the transport row sits under the canvas whenever a clip is open, so the
                // playhead moves while keying in Develop and Film Lab too (Motion shows it always).
                Transport {
                    id: transportBar
                    objectName: "transport"
                    transport: window.transportBackend
                    Layout.fillWidth: true
                    Layout.preferredHeight: implicitHeight
                    visible: desk.workspace === 3 || (transport.loaded && (desk.workspace === 1 || desk.workspace === 2))
                }
            }
            Rectangle { visible: stack.visible; Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
            StackLayout {
                id: stack
                objectName: "workspaceStack"
                // shell.PAGES: Library and Microscope bring their own controls and take the width;
                // Deliver keeps the film page (Prints) beside the export settings.
                visible: !window.collapsed && desk.workspace >= 1 && desk.workspace !== 4
                currentIndex: desk.workspace
                Layout.preferredWidth: Theme.adjustments
                Layout.fillWidth: false
                Layout.fillHeight: true
                Item {}  // Library: in the canvas
                Adjustments { objectName: "develop"; title: "DEVELOP"; modules: ["Light", "Color", "Texture", "Optics"] }
                Adjustments { objectName: "filmLab"; title: "FILM LAB"; modules: ["Stock", "Expired", "Diffuse", "Prints"] }
                Adjustments { objectName: "motionGrade"; title: "DEVELOP"; modules: ["Texture", "Light", "Color", "Optics"] }
                Item {}  // Microscope: in the canvas
                Adjustments { objectName: "deliverFilm"; title: "FILM LAB"; modules: ["Prints", "Stock", "Expired", "Diffuse"] }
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
            StatusLabel { objectName: "status"; text: desk.status; elide: Text.ElideRight; Layout.fillWidth: true; Layout.minimumWidth: 60 }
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
