import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window
import Lumen

// Central canvas: graded preview (image://viewer), zoom/pan, the zoom chip (fit, 100 %, grain
// inspector), split and original compare (set from the top bar), and the empty-state card until
// media is opened. State and maths live in the C++ `viewer`.
Rectangle {
    id: root
    color: Theme.canvas
    readonly property real toolbarWidth: chip.implicitWidth + 24  // the narrowest width the zoom chip fits
    signal openRequested()
    signal demoRequested()

    component CanvasButton: Button {
        id: tb
        focusPolicy: Qt.NoFocus  // Space and the arrows stay with the transport
        implicitHeight: 26
        leftPadding: 8
        rightPadding: 8
        contentItem: Label {
            text: tb.text
            color: tb.checked ? Theme.accentInk : tb.hovered ? Theme.text : Theme.muted
            font.family: Theme.pixel; font.features: Theme.plainLetters
            font.pixelSize: 13
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: PixelBox { implicitWidth: 40; visible: tb.hovered || tb.checked; color: tb.checked ? Theme.accentSoft : Theme.hover; border: tb.checked ? Theme.accent : Theme.hover }
    }

    Binding { target: viewer; property: "dpr"; value: Screen.devicePixelRatio }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Item {
            id: area
            objectName: "area"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            Binding { target: viewer; property: "viewport"; value: Qt.size(area.width, area.height) }
            readonly property real splitX: viewer.compare === 2 ? viewer.split * width : 0

            Image {  // original (input colour transform only): under the graded image in split mode
                objectName: "original"
                visible: viewer.compare !== 0
                x: viewer.imageRect.x; y: viewer.imageRect.y
                width: viewer.imageRect.width; height: viewer.imageRect.height
                source: viewer.generation > 0 ? "image://viewer/original/" + viewer.generation : ""
                cache: false
                smooth: viewer.zoom < 1
            }
            Item {
                x: area.splitX
                width: area.width - area.splitX
                height: area.height
                clip: true
                visible: viewer.compare !== 1
                Image {
                    objectName: "graded"
                    x: viewer.imageRect.x - area.splitX; y: viewer.imageRect.y
                    width: viewer.imageRect.width; height: viewer.imageRect.height
                    source: viewer.generation > 0 ? "image://viewer/graded/" + viewer.generation : ""
                    cache: false
                    smooth: viewer.zoom < 1
                }
            }
            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                property point last
                onPressed: (m) => last = Qt.point(m.x, m.y)
                onPositionChanged: (m) => { viewer.pan(m.x - last.x, m.y - last.y); last = Qt.point(m.x, m.y) }
                onDoubleClicked: (m) => viewer.fit ? viewer.zoomBy(1 / (viewer.zoom * viewer.dpr), m.x, m.y) : viewer.fitView()
                onWheel: (w) => viewer.zoomBy(Math.pow(2, w.angleDelta.y / 360), w.x, w.y)
            }
            Rectangle {  // split divider
                objectName: "divider"
                visible: viewer.compare === 2
                x: area.splitX - 1; width: 2; height: area.height
                color: Theme.accent
                MouseArea {
                    anchors.fill: parent
                    anchors.margins: -6
                    cursorShape: Qt.SplitHCursor
                    onPositionChanged: (m) => viewer.split = mapToItem(area, m.x, m.y).x / area.width
                }
            }
            Label {
                anchors.centerIn: parent
                visible: viewer.error !== "" || viewer.generation === 0
                text: viewer.error !== "" ? "Preview failed. Try another setting." : "Developing preview…"
                color: Theme.canvasText
                font.family: Theme.pixel; font.features: Theme.plainLetters
                font.pixelSize: 14
            }
            // Zoom chip (Fit, 100 %, the zoom) and the grain inspector, bottom left.
            PixelBox {
                id: chip
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 12
                implicitWidth: chipRow.implicitWidth + 12
                implicitHeight: 34
                width: implicitWidth
                height: implicitHeight
                color: Theme.window
                border: Theme.line
                shadow: 1
                MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }
                RowLayout {
                    id: chipRow
                    anchors.centerIn: parent
                    spacing: 2
                    CanvasButton { objectName: "fit"; text: "Fit"; checkable: true; checked: viewer.fit; onClicked: viewer.fitView() }
                    CanvasButton { objectName: "actual"; text: "100%"; onClicked: viewer.actualSize() }
                    Label {
                        objectName: "zoomLabel"
                        text: Math.round(viewer.zoom * viewer.dpr * 100) + "%"
                        color: Theme.faint; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 13
                        Layout.preferredWidth: 44
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Rectangle { implicitWidth: Theme.px; implicitHeight: 16; color: Theme.line }
                    CanvasButton { objectName: "inspect"; text: "Inspect grain"; onClicked: { viewer.inspectGrain(); inspector.open() } }
                }
            }
            // Nothing opened yet: the demo chart shows, with a way in.
            PixelBox {
                objectName: "emptyState"
                visible: typeof desk !== "undefined" && !desk.hasMedia && (desk.workspace === 1 || desk.workspace === 2)
                anchors.centerIn: parent
                width: emptyColumn.implicitWidth + 56
                height: emptyColumn.implicitHeight + 72
                color: Theme.panel
                border: Theme.line
                shadow: 3
                MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }
                // A dithered title band across the top of the card.
                PixelDither { x: 2 * Theme.px; y: 2 * Theme.px; width: parent.width - 4 * Theme.px; height: 20; color: Theme.dither }
                ColumnLayout {
                    id: emptyColumn
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 24
                    spacing: 12
                    Label { text: "Open a photo or drop one here"; color: Theme.heading; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold; Layout.alignment: Qt.AlignHCenter }
                    Label { text: "Photos, camera RAW files and video clips. Your originals are never changed."; color: Theme.muted; font.pixelSize: 12; Layout.alignment: Qt.AlignHCenter }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 8
                        PanelButton { objectName: "emptyOpen"; text: "Open…"; glyph: "folder"; primary: true; onClicked: root.openRequested() }
                        PanelButton { objectName: "emptyDemo"; text: "Edit the test chart"; onClicked: root.demoRequested() }
                    }
                }
            }
        }
    }

    Shortcut { sequence: "Ctrl+0"; onActivated: viewer.fitView() }
    Shortcut { sequence: "Ctrl+1"; onActivated: viewer.actualSize() }

    InspectorDialog { id: inspector; objectName: "inspector" }
}
