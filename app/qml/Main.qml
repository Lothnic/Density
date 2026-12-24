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
    // The theme's colours for every Basic control and popup (menus, tooltips, dialogs).
    palette.window: Theme.raised
    palette.windowText: Theme.text
    palette.base: Theme.raised
    palette.alternateBase: Theme.panel
    palette.text: Theme.text
    palette.button: Theme.raised
    palette.buttonText: Theme.text
    palette.highlight: Theme.accent
    palette.highlightedText: Theme.accentText
    palette.mid: Theme.hover
    palette.dark: Theme.line
    palette.midlight: Theme.line
    palette.light: Theme.hover
    palette.shadow: Theme.shadow
    palette.placeholderText: Theme.faint
    palette.toolTipBase: Theme.hover
    palette.toolTipText: Theme.text
    font.pixelSize: 13

    readonly property var workspaces: ["Library", "Develop", "Film Lab", "Motion", "Microscope", "Deliver"]
    property bool collapsed: false   // Tab hides both sidebars (shell.toggle)
    property bool histogram: false   // the histogram at the top of the right panel, folded by default
    readonly property string rawFilter: "Camera RAW (*.dng *.cr2 *.cr3 *.nef *.arw *.raf *.orf *.rw2)"

    function chooseMedia() { openDialog.open() }
    function chooseEdit() { editDialog.open() }
    function saveEdit() { if (desk.requireMedia()) saveDialog.open() }
    // shell.toggle: text fields keep Tab for focus traversal; elsewhere Tab collapses the sidebars.
    function toggleSidebars() {
        const item = window.activeFocusItem
        // Text fields, and any control reached with the keyboard (F6), keep Tab for moving on.
        if (item instanceof TextInput || item instanceof TextEdit || item?.visualFocus) item.nextItemInFocusChain(true).forceActiveFocus(Qt.TabFocusReason)
        else collapsed = !collapsed
    }
    // F6: into the left panel, then the right one, then back to the photo.
    function nextPanel() {
        if (collapsed) collapsed = false
        const inside = (item, panel) => { for (; item; item = item.parent) if (item === panel) return true; return false }
        const panels = [recipesPanel, rightColumn].filter(p => p.visible)
        const at = panels.findIndex(p => inside(window.activeFocusItem, p))
        if (at + 1 >= panels.length) return content.forceActiveFocus()
        // The panel's first control: the right one opens on its first section, past the histogram.
        const panel = panels[at + 1] === rightColumn ? stack.children[stack.currentIndex] : panels[at + 1]
        const first = panel.nextItemInFocusChain(true)
        if (first) first.forceActiveFocus(Qt.TabFocusReason)
    }
    readonly property var transportBackend: transport  // Motion: context property from setupEngine
    readonly property var gradeModel: grade  // context property, unshadowed inside workspaces with a `grade`

    component ShellButton: Button {
        id: control
        focusPolicy: Qt.NoFocus
        property string tip
        property string glyph       // a PixelIcon instead of (or before) the text
        property bool iconOnly: false
        font.pixelSize: 13
        ToolTip.visible: hovered && tip !== ""
        ToolTip.delay: 500
        ToolTip.text: tip
        leftPadding: 10
        rightPadding: 10
        readonly property color ink: !control.enabled ? Theme.faint : control.checked ? Theme.accentInk : control.hovered ? Theme.text : Theme.muted
        contentItem: Row {
            spacing: 6
            PixelIcon { visible: control.glyph !== ""; name: control.glyph; color: control.ink; anchors.verticalCenter: parent.verticalCenter }
            Label {
                visible: !control.iconOnly
                text: control.text
                font: control.font
                height: parent.height
                color: control.ink
                verticalAlignment: Text.AlignVCenter
            }
        }
        background: PixelBox {
            implicitWidth: 36
            implicitHeight: 32
            visible: control.down || control.checked || control.hovered
            color: control.checked ? Theme.accentSoft : Theme.hover
            border: control.checked ? Theme.accent : Theme.hover
        }
    }

    // Status texts keep their width; the status message takes what is left and elides.
    component StatusLabel: Label { color: Theme.faint; font.pixelSize: 12; Layout.minimumWidth: implicitWidth }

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
    Shortcut { objectName: "keyHelp"; sequences: ["F1", "?"]; onActivated: shortcuts.open() }
    Shortcut { objectName: "keyPanel"; sequence: "F6"; onActivated: window.nextPanel() }
    ShortcutsDialog { id: shortcuts; objectName: "shortcuts" }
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
        options: Qt.platform.os === "linux" ? FileDialog.DontUseNativeDialog : 0
        title: "Open a photo or video"
        nameFilters: ["Media (*)", window.rawFilter]
        onAccepted: desk.openMedia(selectedFile)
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
        objectName: "topBarBackground"
        height: 52
        color: Theme.window
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: Theme.px; color: Theme.line }
        RowLayout {
            id: topBar
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 12
            spacing: 6
            // Wordmark: the palette as three pixels, then the name in a bitmap face.
            Grid {
                columns: 2
                spacing: 0
                Layout.rightMargin: 2
                Rectangle { width: 6; height: 6; color: Theme.accent }
                Rectangle { width: 6; height: 6; color: Theme.secondary }
                Rectangle { width: 6; height: 6; color: Theme.copper }
                Rectangle { width: 6; height: 6; color: Theme.hover }
            }
            Label { objectName: "wordmark"; text: "LUMEN DESK"; color: Theme.heading; font.family: Theme.bitmap; font.pixelSize: 16; Layout.rightMargin: 14 }
            TabBar {
                id: tabs
                objectName: "workspaces"
                currentIndex: desk.workspace
                onCurrentIndexChanged: desk.workspace = currentIndex
                background: null
                spacing: 2
                Repeater {
                    model: window.workspaces
                    TabButton {
                        id: tab
                        required property string modelData
                        text: modelData
                        width: implicitWidth
                        implicitHeight: 52
                        leftPadding: 10
                        rightPadding: 10
                        focusPolicy: Qt.NoFocus
                        font.pixelSize: 13
                        font.weight: tab.checked ? Font.Medium : Font.Normal
                        contentItem: Label {
                            text: tab.text
                            font: tab.font
                            color: tab.checked ? Theme.text : tab.hovered ? Theme.text : Theme.muted
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                        }
                        background: Item {
                            // The open workspace: a stepped sage bar on the bar's bottom rule.
                            PixelBox {
                                visible: tab.checked || tab.hovered
                                anchors.bottom: parent.bottom
                                anchors.horizontalCenter: parent.horizontalCenter
                                width: parent.width - 12
                                height: 3 * Theme.px
                                color: tab.checked ? Theme.accent : Theme.hover
                                borderVisible: false
                            }
                        }
                    }
                }
            }
            Label {
                objectName: "projectName"
                text: desk.projectName
                color: Theme.faint
                elide: Text.ElideMiddle
                Layout.fillWidth: true
                Layout.preferredWidth: 160  // the window's minimum leaves it this much, whatever the name
                horizontalAlignment: Text.AlignHCenter
            }
            ShellButton {
                text: "File"
                glyph: "folder"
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
                    MenuSeparator {}
                    MenuItem { text: "Keyboard and mouse…    F1"; onTriggered: shortcuts.open() }
                    // Appearance: follow the desktop, or pin light or dark (saved between runs).
                    Menu {
                        objectName: "appearanceMenu"
                        title: "Appearance"
                        Repeater {
                            model: [["system", "Match system"], ["light", "Light"], ["dark", "Dark"]]
                            MenuItem {
                                required property var modelData
                                objectName: "appearance:" + modelData[0]
                                text: modelData[1]
                                checkable: true
                                checked: Theme.mode === modelData[0]
                                onTriggered: Theme.setMode(modelData[0])
                            }
                        }
                    }
                }
            }
            ShellButton { objectName: "undo"; text: "↶"; glyph: "undo"; iconOnly: true; tip: "Undo  (Ctrl+Z)"; Accessible.name: "Undo"; enabled: desk.canUndo; onClicked: desk.undo() }
            ShellButton { objectName: "redo"; text: "↷"; glyph: "redo"; iconOnly: true; tip: "Redo  (Ctrl+Shift+Z)"; Accessible.name: "Redo"; enabled: desk.canRedo; onClicked: desk.redo() }
            // One compare control: click toggles the split view, press and hold shows the original
            // while held; B toggles the original from the keyboard.
            ShellButton {
                objectName: "compare"
                text: "Before / After"
                glyph: "eye"
                checked: desk.compare !== 0
                tip: "Click for a split view, hold to see the original, or press B"
                property bool held: false
                onPressAndHold: { held = true; desk.compare = 1 }
                onReleased: if (held) { held = false; desk.compare = 0 }
                onCanceled: if (held) { held = false; desk.compare = 0 }
                onClicked: desk.compare = desk.compare === 2 ? 0 : 2
            }
            ShellButton { objectName: "help"; text: "?"; glyph: "help"; iconOnly: true; tip: "Keyboard and mouse  (F1)"; Accessible.name: "Keyboard and mouse shortcuts"; onClicked: shortcuts.open() }
            PanelButton {
                objectName: "export"
                text: "Export"
                glyph: "export"
                primary: true
                focusPolicy: Qt.NoFocus
                Layout.leftMargin: 6
                onClicked: desk.requestExport()
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: "Ctrl+E"
            }
        }
    }

    ColumnLayout {
        id: content
        anchors.fill: parent
        spacing: 0
        Keys.onEscapePressed: forceActiveFocus()  // out of a panel: single keys act on the photo again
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
                edit: window.gradeModel
                hold: viewer.busy
                onApplied: window.gradeModel.applyMap(model.grade)
                Layout.preferredWidth: Theme.sidebar
                Layout.fillHeight: true
            }
            Rectangle { visible: !window.collapsed; Layout.preferredWidth: Theme.px; Layout.fillHeight: true; color: Theme.line }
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
                    onOpenRequested: window.chooseMedia()
                    onDemoRequested: desk.demo()
                    // main.Desk.dropEvent: the first dropped file opens (media or .lumen edit).
                    DropArea {
                        objectName: "drop"
                        anchors.fill: parent
                        onEntered: drag => drag.accepted = drag.hasUrls
                        onDropped: drop => { if (drop.hasUrls) { desk.openMedia(drop.urls[0]); drop.accept() } }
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
                        onOpenMedia: path => desk.openPath(path)
                    }
                    // Deliver (Ctrl+E, 1.0 main.Desk.export): the edit, its keyframes and the transport's trims.
                    DeliverWorkspace {
                        id: deliver
                        objectName: "deliver"
                        anchors.fill: parent
                        visible: desk.workspace === 5
                        source: desk.mediaPath
                        edit: window.gradeModel
                        filmDeveloper: developer
                        start: window.transportBackend.inPoint
                        end: window.transportBackend.outPoint
                        // A new source resets the model's range after the transport took the edit's
                        // trims, and unchanged trims never re-fire the bindings: push them again.
                        onSourceChanged: if (window.transportBackend.loaded) {
                            model.start = window.transportBackend.inPoint
                            model.end = window.transportBackend.outPoint
                        }
                        onFinished: (text) => { if (!visible) toast.show(text) }
                    }
                    // What just happened (undo, redo, a reset, a finished export), for a moment.
                    Label {
                        id: toast
                        objectName: "toast"
                        property alias running: fade.running
                        function show(message) { text = message; fade.restart(); Accessible.announce(message) }
                        visible: running
                        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 58 }
                        width: Math.min(implicitWidth, parent.width - 24)
                        elide: Text.ElideMiddle
                        color: Theme.text
                        font.pixelSize: 13
                        padding: 8; leftPadding: 12; rightPadding: 12
                        background: PixelBox { color: Theme.window; border: Theme.accent; shadow: 1 }
                        Accessible.role: Accessible.AlertMessage
                        Accessible.name: text
                        Timer { id: fade; interval: 2600 }
                        Connections { target: window.gradeModel; function onNotice(text) { toast.show(text) } }
                        Connections { target: developer; function onFinished(text) { toast.show(text) } }
                    }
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
            Rectangle { visible: rightColumn.visible; Layout.preferredWidth: Theme.px; Layout.fillHeight: true; color: Theme.line }
            // shell.PAGES: Library and Microscope bring their own controls and take the width;
            // Deliver keeps the film page (Prints) beside the export settings.
            ColumnLayout {
                id: rightColumn
                visible: !window.collapsed && desk.workspace >= 1 && desk.workspace !== 4
                Layout.preferredWidth: Theme.adjustments
                Layout.fillWidth: false
                Layout.fillHeight: true
                spacing: 0
                ScopePanel {
                    objectName: "scope"
                    shown: window.histogram
                    onShownChanged: window.histogram = shown
                    Layout.fillWidth: true
                }
                PixelDither { Layout.fillWidth: true; implicitHeight: Theme.px; color: Theme.line; opacity: 0.6 }
            // Built on its first visit, then kept (its open modules and scroll position).
            component Page: Loader {
                default property alias page: self.sourceComponent
                id: self
                active: false
                readonly property bool current: StackLayout.isCurrentItem
                onCurrentChanged: if (current) active = true
                Component.onCompleted: if (current) active = true
            }
            StackLayout {
                id: stack
                objectName: "workspaceStack"
                currentIndex: desk.workspace
                Layout.fillWidth: true
                Layout.fillHeight: true
                Item {}  // Library: in the canvas
                Page { objectName: "develop"; Adjustments { title: "Develop"; modules: ["Light", "Color", "Texture", "Optics"] } }
                Page { objectName: "filmLab"; Adjustments { title: "Film Lab"; modules: ["Stock", "Expired", "Diffuse", "Prints"] } }
                Page { objectName: "motionGrade"; Adjustments { title: "Develop"; modules: ["Texture", "Light", "Color", "Optics"] } }
                Item {}  // Microscope: in the canvas
                Page { objectName: "deliverFilm"; Adjustments { title: "Film Lab"; modules: ["Prints", "Stock", "Expired", "Diffuse"] } }
            }
            }
        }
    }

    footer: Rectangle {
        height: 28
        color: Theme.window
        Rectangle { width: parent.width; height: Theme.px; color: Theme.line }
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 16
            anchors.rightMargin: 16
            spacing: 18
            StatusLabel { objectName: "status"; text: desk.status; elide: Text.ElideRight; Layout.fillWidth: true; Layout.minimumWidth: 60 }
            // Shown only when they say something beyond the usual (a clip's rate, a managed colour path).
            StatusLabel { objectName: "playbackRate"; text: desk.playbackRate; visible: text !== "Still" }
            StatusLabel { objectName: "colourSpace"; text: desk.colourSpace; visible: text !== "sRGB  →  sRGB" }
            StatusLabel {
                objectName: "resolution"
                text: desk.hasMedia ? desk.resolution
                                    : viewer.generation > 0 ? viewer.imageSize.width + " × " + viewer.imageSize.height : "—"
            }
            StatusLabel {
                objectName: "renderer"
                text: /vulkan/i.test(desk.renderer) ? "GPU" : "CPU"
                color: rendererHover.hovered ? Theme.text : Theme.accentInk
                HoverHandler { id: rendererHover }
                ToolTip.visible: rendererHover.hovered
                ToolTip.text: desk.renderer + "\n" + desk.colourSpace
            }
        }
    }
}
