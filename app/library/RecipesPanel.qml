import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Left sidebar, two tabs. Films: FilmsPanel, when `edit` (the GradeModel) is bound.
// Looks (1.0 recipe_dialog.RecipeBrowser): every recipe rendered live over the current media and
// grade, missing dependencies flagged. A click applies one (optionally keeping exposure and white
// balance, from the "…" menu); "Save look…" saves the chosen modules of the current grade. Bind
// `grade` to the project's grade and record an undo step on `applied`.
Rectangle {
    id: root
    color: Theme.panel
    readonly property alias model: recipes
    readonly property alias grid: grid
    property alias grade: recipes.grade
    property alias image: recipes.image
    property alias edit: films.edit
    property alias hold: films.hold
    readonly property alias films: films
    property bool showFilms: edit !== null
    signal applied()

    RecipeModel {
        id: recipes
        active: root.visible && !root.showFilms
        onApplied: root.applied()
        onWarning: message => { warn.text = message; warn.open() }
    }
    MessageDialog { id: warn; title: "Lumen Desk"; buttons: MessageDialog.Ok }
    MessageDialog {
        id: replace
        objectName: "replace"
        title: "Lumen Desk"
        text: "Replace the recipe “" + name.text.trim() + "”?"
        buttons: MessageDialog.Yes | MessageDialog.No
        onButtonClicked: (button, role) => { if (button === MessageDialog.Yes) root.save(true) }
    }

    function save(overwrite) {
        const result = recipes.save(name.text, overwrite)
        if (result === "exists") replace.open()
        else if (result !== "") { warn.text = result; warn.open() }
        else { name.text = ""; saveDialog.close() }
    }
    function applyAt(index) {
        grid.currentIndex = index
        if (index >= 0) recipes.apply(index)
    }

    component SideTab: AbstractButton {
        id: sideTab
        focusPolicy: Qt.TabFocus
        implicitHeight: 32
        Accessible.role: Accessible.PageTab
        Accessible.name: text
        contentItem: Label {
            objectName: sideTab.text.toLowerCase() + "Title"
            text: sideTab.text
            color: sideTab.checked || sideTab.hovered ? Theme.text : Theme.faint
            font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold
            verticalAlignment: Text.AlignVCenter
        }
        background: Item {
            PixelBox { visible: sideTab.visualFocus; anchors.fill: parent; anchors.margins: -4; color: Theme.raised; border: Theme.accent }
            Rectangle { visible: sideTab.checked && root.edit !== null; anchors.bottom: parent.bottom; width: parent.width; height: Theme.px; color: Theme.accent }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 10
            Layout.bottomMargin: 6
            SideTab { objectName: "filmsTab"; text: "Films"; visible: root.edit !== null; checked: root.showFilms; onClicked: root.showFilms = true; Layout.rightMargin: 12 }
            SideTab { objectName: "looksTab"; text: "Looks"; checked: !root.showFilms; onClicked: root.showFilms = false }
            Item { Layout.fillWidth: true }
            ToolButton {
                id: optionsButton
                visible: !root.showFilms
                text: "…"
                implicitWidth: 32
                implicitHeight: 32
                focusPolicy: Qt.TabFocus
                Accessible.name: "Look options"
                onClicked: options.open()
                contentItem: Item { PixelIcon { anchors.centerIn: parent; name: "more"; color: optionsButton.hovered ? Theme.text : Theme.faint } }
                background: PixelBox { visible: optionsButton.hovered || options.visible || optionsButton.visualFocus; color: Theme.hover; border: optionsButton.visualFocus ? Theme.accent : Theme.hover }
                Menu {
                    id: options
                    y: optionsButton.height
                    MenuItem {
                        id: preserve
                        objectName: "preserve"
                        text: "Keep my exposure and white balance"
                        checkable: true
                        checked: recipes.preserve
                        onToggled: recipes.preserve = checked
                    }
                }
            }
        }
        FilmsPanel {
            id: films
            objectName: "filmsPanel"
            visible: root.visible && root.showFilms
            image: recipes.image
            Layout.fillWidth: true
            Layout.fillHeight: true
        }
        GridView {
            id: grid
            objectName: "recipes"
            visible: !root.showFilms
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            cellWidth: width
            cellHeight: 222
            currentIndex: -1
            model: recipes
            ScrollBar.vertical: ScrollBar {}
            // Keyboard: Tab focuses the grid, arrows select, Return applies.
            activeFocusOnTab: true
            readonly property bool visualFocus: activeFocus
            Keys.onReturnPressed: root.applyAt(currentIndex)
            Keys.onEnterPressed: root.applyAt(currentIndex)
            delegate: Item {
                id: cell
                required property int index
                required property string label
                required property string tip
                required property var thumb
                required property var problems
                required property string info
                width: grid.cellWidth
                height: grid.cellHeight
                readonly property bool current: grid.currentIndex === cell.index
                Item {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    anchors.rightMargin: 10
                    anchors.bottomMargin: 6
                    // A stepped frame with a hard shadow; copper and thicker for the applied look.
                    PixelBox {
                        objectName: "lookFrame"
                        x: 0; y: 0
                        width: parent.width - 2 * Theme.px
                        height: picture.height + 4 * Theme.px
                        color: Theme.canvas
                        border: cell.current ? Theme.copper : area.containsMouse || (cell.current && grid.activeFocus) ? Theme.text : Theme.line
                        shadow: area.containsMouse ? 2 : 1
                        shadowColor: cell.current ? Theme.copper : Theme.softShadow
                    }
                    ThumbItem {
                        id: picture
                        x: 2 * Theme.px; y: 2 * Theme.px
                        width: parent.width - 6 * Theme.px
                        height: width * 3 / 4
                        image: cell.thumb
                    }
                    Label {
                        anchors.top: picture.bottom; anchors.topMargin: 10; x: 0; width: picture.width
                        text: cell.label; elide: Text.ElideRight
                        font.pixelSize: 13
                        font.weight: Font.Medium
                        color: cell.problems.length ? Theme.warning : cell.current ? Theme.heading : Theme.text
                    }
                }
                ToolTip.visible: area.containsMouse
                ToolTip.delay: 600
                ToolTip.text: cell.info + (cell.tip && cell.tip !== cell.info ? "\n" + cell.tip : "")
                Accessible.role: Accessible.Button
                Accessible.name: "Apply look " + cell.label
                MouseArea {
                    id: area
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: root.applyAt(cell.index)
                }
            }
        }
        Rectangle { visible: !root.showFilms; Layout.fillWidth: true; implicitHeight: Theme.px; color: Theme.line }
        PanelButton {
            objectName: "saveLook"
            visible: !root.showFilms
            text: "Save look…"
            Layout.fillWidth: true
            Layout.margins: 10
            onClicked: saveDialog.open()
        }
    }

    // Save look: a name and the modules of the current grade to keep in it.
    Dialog {
        id: saveDialog
        objectName: "saveDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: "Save look"
        width: 360
        padding: 16
        background: PixelBox { color: Theme.panel; border: Theme.line; shadow: 3 }
        header: Label { text: saveDialog.title; color: Theme.heading; font.pixelSize: 15; font.weight: Font.DemiBold; padding: 16; bottomPadding: 0 }
        onOpened: name.forceActiveFocus()
        ColumnLayout {
            anchors.fill: parent
            spacing: 10
            TextField {
                id: name
                objectName: "recipeName"
                Layout.fillWidth: true
                placeholderText: "Name"
                color: Theme.text
                placeholderTextColor: Theme.faint
                implicitHeight: 34
                background: PixelBox { color: Theme.raised; border: name.activeFocus ? Theme.accent : Theme.line }
                onAccepted: root.save(false)
            }
            Label { text: "Include"; color: Theme.faint; font.pixelSize: 11; font.letterSpacing: 1; font.capitalization: Font.AllUppercase; Layout.topMargin: 4 }
            GridLayout {
                columns: 3
                columnSpacing: 12
                rowSpacing: 2
                Repeater {
                    model: recipes.modules
                    PanelCheck {
                        required property string modelData
                        objectName: "module " + modelData
                        text: modelData
                        checked: recipes.saveModules.indexOf(modelData) >= 0
                        onToggled: recipes.saveModules = checked ? recipes.saveModules.concat([modelData])
                                                                 : recipes.saveModules.filter(m => m !== modelData)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 8
                Item { Layout.fillWidth: true }
                PanelButton { text: "Cancel"; onClicked: saveDialog.close() }
                PanelButton { objectName: "saveCurrent"; text: "Save"; primary: true; enabled: name.text.trim() !== ""; onClicked: root.save(false) }
            }
        }
    }
}
