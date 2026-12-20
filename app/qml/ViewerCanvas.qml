import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

// Central canvas: graded preview (image://viewer), zoom/pan, fit and 100 %, split and B-original
// compare, histogram overlay and the grain inspector. State and maths live in the C++ `viewer`.
Rectangle {
    id: root
    color: Theme.canvas
    readonly property var labels: ["Graded", "Original", "Split"]  // index = viewer.compare
    property bool histogram: true  // the status area's Histogram toggle
    readonly property real toolbarWidth: toolbar.implicitWidth + 12  // the narrowest width its buttons fit

    component CanvasButton: Button {
        id: tb
        focusPolicy: Qt.NoFocus  // Space and the arrows stay with the transport
        implicitHeight: 26
        contentItem: Label {
            text: tb.text
            color: tb.checked ? Theme.accent : Theme.text
            font.pixelSize: 12
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle { implicitWidth: 44; radius: 4; color: tb.checked || tb.hovered ? Theme.border : Theme.raised }
    }

    Binding { target: viewer; property: "dpr"; value: Screen.devicePixelRatio }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            id: toolbar
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 4
            CanvasButton { objectName: "fit"; text: "Fit"; checkable: true; checked: viewer.fit; onClicked: viewer.fitView() }
            CanvasButton { objectName: "actual"; text: "100%"; onClicked: viewer.actualSize() }
            Label {
                objectName: "zoomLabel"
                text: Math.round(viewer.zoom * viewer.dpr * 100) + "%"
                color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12
                Layout.preferredWidth: 52
                horizontalAlignment: Text.AlignHCenter
            }
            Item { Layout.fillWidth: true }
            // An exclusive group: clicking the active mode keeps it checked (a lone checkable unchecks).
            ButtonGroup { id: compareGroup }
            Repeater {
                model: root.labels
                CanvasButton {
                    required property int index
                    required property string modelData
                    objectName: "compare" + modelData
                    text: modelData
                    checkable: true
                    ButtonGroup.group: compareGroup
                    checked: viewer.compare === index
                    onClicked: viewer.compare = index
                }
            }
            Item { Layout.preferredWidth: 12 }
            CanvasButton { objectName: "inspect"; text: "Inspect grain"; onClicked: { viewer.inspectGrain(); inspector.open() } }
        }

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
                color: Theme.muted
            }
            ScopePanel {
                objectName: "scope"
                visible: root.histogram
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 10
            }
        }
    }

    Shortcut { sequence: "Ctrl+0"; onActivated: viewer.fitView() }
    Shortcut { sequence: "Ctrl+1"; onActivated: viewer.actualSize() }

    InspectorDialog { id: inspector; objectName: "inspector" }
}
