import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Recipe browser (1.0 recipe_dialog.RecipeBrowser): every recipe rendered live over the current
// media and grade, missing dependencies flagged, apply (optionally keeping exposure and white
// balance) and save the chosen modules of the current grade. Bind `grade` to the project's grade
// and record an undo step on `applied`.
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
        else name.text = ""
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 10
        spacing: 8
        GridView {
            id: grid
            objectName: "recipes"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            cellWidth: 196
            cellHeight: 172
            currentIndex: count > 0 ? 0 : -1
            model: recipes
            // Keyboard: Tab focuses the grid, arrows select, Return applies.
            activeFocusOnTab: true
            Keys.onReturnPressed: if (currentIndex >= 0) recipes.apply(currentIndex)
            Keys.onEnterPressed: if (currentIndex >= 0) recipes.apply(currentIndex)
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
                Rectangle {
                    anchors.fill: parent
                    anchors.margins: 4
                    radius: 6
                    color: grid.currentIndex === cell.index ? Theme.raised : "transparent"
                    border.color: grid.currentIndex === cell.index ? Theme.accent : "transparent"
                    ThumbItem { id: picture; x: 4; y: 4; width: 180; height: 135; image: cell.thumb }
                    Label {
                        anchors.top: picture.bottom; anchors.topMargin: 4; x: 6; width: picture.width
                        text: cell.label; elide: Text.ElideRight
                        color: cell.problems.length ? Theme.accent : Theme.text
                    }
                }
                ToolTip.visible: area.containsMouse
                ToolTip.delay: 600
                ToolTip.text: cell.tip
                MouseArea {
                    id: area
                    anchors.fill: parent
                    hoverEnabled: true
                    onClicked: { grid.currentIndex = cell.index; grid.forceActiveFocus() }
                    onDoubleClicked: recipes.apply(cell.index)
                }
            }
        }
        Label {
            objectName: "info"
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.muted
            text: grid.currentItem ? grid.currentItem.info : ""
        }
        PanelCheck {
            id: preserve
            objectName: "preserve"
            text: "Preserve exposure and white balance"
            checked: recipes.preserve
            onToggled: recipes.preserve = checked
        }
        Label { text: "Modules saved by “Save current”"; color: Theme.muted; font.pixelSize: 12 }
        Flow {
            Layout.fillWidth: true
            spacing: 4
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
        TextField {  // its own row: beside the buttons the 260 px sidebar left it 68 px
            id: name
            objectName: "recipeName"
            Layout.fillWidth: true
            placeholderText: "Recipe name"
            color: Theme.text
            placeholderTextColor: Theme.muted
            background: Rectangle { color: Theme.raised; radius: 5; border.color: name.activeFocus ? Theme.accent : Theme.border }
            onAccepted: root.save(false)
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            PanelButton { objectName: "apply"; text: "Apply"; primary: true; enabled: grid.currentIndex >= 0; onClicked: recipes.apply(grid.currentIndex) }
            Item { Layout.fillWidth: true }
            PanelButton { objectName: "saveCurrent"; text: "Save current"; enabled: name.text.trim() !== ""; onClicked: root.save(false) }
        }
    }
}
