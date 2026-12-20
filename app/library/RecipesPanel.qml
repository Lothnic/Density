import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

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
    signal applied()

    RecipeModel {
        id: recipes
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

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 8
            Layout.topMargin: 10
            Layout.bottomMargin: 6
            Label { objectName: "looksTitle"; text: "Looks"; color: Theme.text; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold; Layout.fillWidth: true }
            ToolButton {
                id: optionsButton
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
        GridView {
            id: grid
            objectName: "recipes"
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
                        font.family: Theme.pixel; font.features: Theme.plainLetters
                        font.pixelSize: 14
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
        Rectangle { Layout.fillWidth: true; implicitHeight: Theme.px; color: Theme.line }
        PanelButton {
            objectName: "saveLook"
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
        header: Label { text: saveDialog.title; color: Theme.heading; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 18; font.weight: Font.DemiBold; padding: 16; bottomPadding: 0 }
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
            Label { text: "Include"; color: Theme.faint; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 12; font.capitalization: Font.AllUppercase; Layout.topMargin: 4 }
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
