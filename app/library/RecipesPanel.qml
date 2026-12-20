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
            Label { text: "Looks"; color: Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold; Layout.fillWidth: true }
            ToolButton {
                id: optionsButton
                text: "…"
                implicitWidth: 32
                implicitHeight: 32
                focusPolicy: Qt.TabFocus
                Accessible.name: "Look options"
                onClicked: options.open()
                contentItem: Label { text: "…"; color: optionsButton.hovered ? Theme.text : Theme.faint; font.pixelSize: 15; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                background: Rectangle { radius: 4; color: optionsButton.hovered || options.visible ? Theme.hover : "transparent" }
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
                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    anchors.bottomMargin: 6
                    radius: 8
                    color: area.containsMouse || (cell.current && grid.activeFocus) ? Theme.raised : "transparent"
                    ThumbItem {
                        id: picture
                        x: 4; y: 4
                        width: parent.width - 8
                        height: width * 3 / 4
                        image: cell.thumb
                    }
                    Rectangle {  // the applied look: an amber frame
                        x: picture.x - 2; y: picture.y - 2
                        width: picture.width + 4; height: picture.height + 4
                        radius: 6
                        color: "transparent"
                        border.width: 2
                        border.color: cell.current ? Theme.accent : "transparent"
                    }
                    Label {
                        anchors.top: picture.bottom; anchors.topMargin: 6; x: picture.x; width: picture.width
                        text: cell.label; elide: Text.ElideRight
                        font.pixelSize: 13
                        color: cell.problems.length ? Theme.warning : cell.current ? Theme.text : Theme.muted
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
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.border }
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
        background: Rectangle { color: Theme.panel; radius: 10; border.color: Theme.line }
        header: Label { text: saveDialog.title; color: Theme.text; font.pixelSize: 15; font.weight: Font.DemiBold; padding: 16; bottomPadding: 0 }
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
                background: Rectangle { color: Theme.raised; radius: Theme.radius; border.color: name.activeFocus ? Theme.accent : Theme.line }
                onAccepted: root.save(false)
            }
            Label { text: "Include"; color: Theme.faint; font.pixelSize: 11; Layout.topMargin: 4 }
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
