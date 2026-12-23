import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// Films: every film shown on the current photo and edit, to choose by eye. Search, kind filters,
// starred and recent films. A click (or Return) puts the photo on that film as one undo step.
ColumnLayout {
    id: root
    readonly property alias model: films
    readonly property alias grid: grid
    property alias edit: films.edit     // the GradeModel
    property alias image: films.image
    property alias hold: films.hold     // the main preview is rendering: thumbnails wait
    spacing: 0

    FilmModel { id: films; active: root.visible }

    // A film chosen elsewhere (the stock menu, undo, an opened edit) scrolls into view.
    readonly property int film: edit ? (edit.revision, edit.value("Stock")) : 0
    onFilmChanged: { const at = films.current(); if (at >= 0) grid.positionViewAtIndex(at, GridView.Contain) }

    function applyAt(index) {
        grid.currentIndex = index
        if (index >= 0) films.apply(index)
    }

    TextField {
        id: search
        objectName: "filmSearch"
        Layout.fillWidth: true
        Layout.leftMargin: 10
        Layout.rightMargin: 12
        implicitHeight: 32
        leftPadding: 30
        rightPadding: clear.visible ? 30 : 8
        placeholderText: "Search films"
        Accessible.name: "Search films"
        color: Theme.text
        placeholderTextColor: Theme.faint
        font.pixelSize: 13
        background: PixelBox { color: Theme.raised; border: search.activeFocus ? Theme.accent : Theme.line }
        onTextChanged: films.query = text
        Keys.onDownPressed: grid.forceActiveFocus(Qt.TabFocusReason)
        Keys.onReturnPressed: if (grid.count > 0 && text !== "") root.applyAt(0)
        Keys.onEscapePressed: e => { if (text !== "") text = ""; else e.accepted = false }
        PixelIcon { x: 10; name: "search"; px: 1; scale: 1.5; color: Theme.faint; anchors.verticalCenter: parent.verticalCenter }
        IconButton {
            id: clear
            visible: search.text !== ""
            glyph: "close"
            px: 1
            name: "Clear search"
            focusPolicy: Qt.NoFocus
            anchors { right: parent.right; rightMargin: 3; verticalCenter: parent.verticalCenter }
            implicitWidth: 26
            implicitHeight: 26
            onClicked: search.text = ""
        }
    }
    // Which films: one choice, like the segmented rows on the right.
    RowLayout {
        objectName: "filmFilters"
        Layout.fillWidth: true
        Layout.leftMargin: 10
        Layout.rightMargin: 12
        Layout.topMargin: 6
        Layout.bottomMargin: 6
        spacing: 2
        Repeater {
            model: [{ key: "", text: "All", name: "All films" }, { key: "colour", text: "Colour", name: "Colour negative and instant films" },
                    { key: "slide", text: "Slide", name: "Slide films" }, { key: "mono", text: "B&W", name: "Black and white films" },
                    { key: "starred", glyph: "star", name: "Starred films" }, { key: "recent", glyph: "clock", name: "Recently used films" }]
            AbstractButton {
                id: chip
                required property var modelData
                objectName: "filter:" + modelData.key
                text: modelData.text || ""
                checked: films.filter === modelData.key
                focusPolicy: Qt.TabFocus
                Layout.fillWidth: true
                Layout.preferredWidth: implicitWidth
                implicitHeight: 26
                implicitWidth: modelData.glyph ? 28 : chipLabel.implicitWidth + 12
                Accessible.role: Accessible.RadioButton
                Accessible.name: modelData.name
                Accessible.checkable: true
                Accessible.checked: checked
                ToolTip.visible: hovered
                ToolTip.delay: 500
                ToolTip.text: modelData.name
                onClicked: films.filter = modelData.key
                contentItem: Item {
                    Label {
                        id: chipLabel
                        anchors.centerIn: parent
                        text: chip.text
                        color: chip.checked || chip.hovered ? Theme.text : Theme.muted
                        font.pixelSize: 12
                        font.weight: chip.checked ? Font.DemiBold : Font.Normal
                    }
                    PixelIcon { anchors.centerIn: parent; visible: !!chip.modelData.glyph; name: chip.modelData.glyph || ""; color: chip.checked || chip.hovered ? Theme.text : Theme.muted }
                }
                background: PixelBox {
                    visible: chip.checked || chip.hovered || chip.visualFocus
                    color: chip.checked ? Theme.accentSoft : Theme.hover
                    border: chip.checked || chip.visualFocus ? Theme.accent : Theme.hover
                }
            }
        }
    }
    GridView {
        id: grid
        objectName: "films"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.leftMargin: 8
        clip: true
        cellWidth: Math.floor((width - 10) / 2)  // the scroll bar's lane on the right
        cellHeight: Math.round((cellWidth - 14) * 3 / 4) + 48
        currentIndex: -1
        cacheBuffer: 0  // no cells built ahead: a search that shortens the list has none left to cancel
        model: films
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        // Keyboard: Tab focuses the grid, arrows move, Return applies, F stars.
        activeFocusOnTab: true
        readonly property bool visualFocus: activeFocus
        onActiveFocusChanged: if (activeFocus && currentIndex < 0 && count > 0) currentIndex = 0
        Keys.onReturnPressed: root.applyAt(currentIndex)
        Keys.onEnterPressed: root.applyAt(currentIndex)
        Keys.onPressed: e => { if (e.key === Qt.Key_F && !e.modifiers) { films.star(currentIndex); e.accepted = true } }
        delegate: Item {
            id: cell
            required property int index
            required property string name
            required property string note
            required property string info
            required property bool starred
            required property bool current
            required property var thumb
            readonly property bool focused: grid.activeFocus && grid.currentIndex === index
            objectName: "film:" + name
            width: grid.cellWidth
            height: grid.cellHeight
            Accessible.role: Accessible.RadioButton
            Accessible.name: name + ", " + note + (starred ? ", starred" : "")
            Accessible.checkable: true
            Accessible.checked: current
            Accessible.focusable: true
            Accessible.focused: focused
            Accessible.onPressAction: root.applyAt(index)
            PixelBox {
                id: frame
                x: 2; y: 2
                width: parent.width - 6
                height: picture.height + 4 * Theme.px
                color: Theme.canvas
                border: cell.focused ? Theme.accent : cell.current ? Theme.copper : area.containsMouse ? Theme.text : Theme.line
                shadow: cell.current ? 1 : 0
                shadowColor: Theme.copper
            }
            ThumbItem {
                id: picture
                x: frame.x + 2 * Theme.px; y: frame.y + 2 * Theme.px
                width: frame.width - 4 * Theme.px
                height: Math.round(width * 3 / 4)
                image: cell.thumb
            }
            Label {
                id: title
                anchors { left: frame.left; right: frame.right; top: frame.bottom; topMargin: 5 }
                text: cell.name
                elide: Text.ElideRight
                font.pixelSize: 12
                font.weight: cell.current ? Font.DemiBold : Font.Medium
                color: cell.current ? Theme.heading : Theme.text
            }
            Label {
                anchors { left: frame.left; right: frame.right; top: title.bottom }
                text: cell.note
                elide: Text.ElideRight
                font.pixelSize: 11
                color: Theme.faint
            }
            MouseArea {
                id: area
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: root.applyAt(cell.index)
                ToolTip.visible: containsMouse && !starButton.hovered
                ToolTip.delay: 700
                ToolTip.text: cell.info
            }
            IconButton {
                id: starButton
                objectName: "star"
                visible: cell.name !== "No film" && (cell.starred || area.containsMouse || hovered || cell.focused)
                anchors { right: picture.right; top: picture.top; margins: 2 }
                implicitWidth: 24
                implicitHeight: 24
                filled: true
                focusPolicy: Qt.NoFocus
                glyph: cell.starred ? "star" : "starline"
                ink: cell.starred ? Theme.secondaryInk : Theme.text
                name: (cell.starred ? "Remove star from " : "Star ") + cell.name
                onClicked: films.star(cell.index)
            }
        }
        Label {
            objectName: "noFilms"
            visible: grid.count === 0
            width: parent.width - 24
            x: 8; y: 16
            wrapMode: Text.WordWrap
            color: Theme.muted
            font.pixelSize: 12
            text: search.text !== "" ? "No film matches “" + search.text + "”."
                : films.filter === "starred" ? "No starred films yet. Point at a film and click its star."
                : films.filter === "recent" ? "Films you use will be listed here." : "No films here."
        }
    }
}
