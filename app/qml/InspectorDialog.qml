import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// 1.0 inspector.Inspector: grain off | physical grain (or the difference ×8), synced 100/200/400 %
// panes, drag either pane to move both. State and pixels come from `viewer.inspector`.
Popup {
    id: root
    readonly property var ins: viewer.inspector
    modal: true
    anchors.centerIn: Overlay.overlay
    padding: 18
    onClosed: ins.close()
    background: Rectangle { color: Theme.panel; radius: 8; border.color: Theme.border }

    component CropPane: Rectangle {
        id: pane
        property int index
        implicitWidth: 352  // GrainInspector::paneWidth x paneHeight, logical pixels
        implicitHeight: 276
        color: Theme.canvas
        clip: true
        Image {
            objectName: "pane" + pane.index
            anchors.centerIn: parent
            source: root.ins.ready ? "image://viewer/inspect" + pane.index + "/" + root.ins.generation : ""
            cache: false
            smooth: false
            width: sourceSize.width * (1 << root.ins.zoomIndex) / root.ins.dpr
            height: sourceSize.height * (1 << root.ins.zoomIndex) / root.ins.dpr
        }
        MouseArea {
            anchors.fill: parent
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            property point last
            onPressed: (m) => last = Qt.point(m.x, m.y)
            onPositionChanged: (m) => { root.ins.pan(last.x - m.x, last.y - m.y); last = Qt.point(m.x, m.y) }
        }
    }

    ColumnLayout {
        spacing: 12
        RowLayout {
            Label { text: root.ins.title; color: Theme.text; font.pixelSize: 17; font.bold: true }
            Item { Layout.fillWidth: true }
            Label { text: root.ins.kind; color: Theme.muted }
        }
        Label { text: root.ins.info; color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12 }
        RowLayout {
            ComboBox {
                objectName: "zoom"
                Accessible.name: "Zoom"
                model: ["100%", "200%", "400%"]
                currentIndex: root.ins.zoomIndex
                onActivated: (i) => root.ins.zoomIndex = i
            }
            CheckBox {
                objectName: "difference"
                text: "Show difference ×8"
                checked: root.ins.difference
                onToggled: root.ins.difference = checked
                ToolTip.visible: hovered
                ToolTip.text: "Middle gray marks zero change. RGB differences are amplified eight times."
            }
            Item { Layout.fillWidth: true }
            Label { text: "Drag either pane to move both"; color: Theme.muted }
            Button { text: "Center"; onClicked: root.ins.recenter() }
        }
        RowLayout {
            spacing: 12
            ColumnLayout {
                Label { text: "Grain off"; color: Theme.muted }
                CropPane { index: 0 }
            }
            ColumnLayout {
                Label { objectName: "rightTitle"; text: root.ins.rightTitle; color: Theme.muted }
                CropPane { index: 1 }
            }
        }
        Label {
            objectName: "metrics"
            text: root.ins.metrics
            color: Theme.muted; font.family: Theme.mono; font.pixelSize: 12
            wrapMode: Text.Wrap
            Layout.preferredWidth: 716
        }
        RowLayout {
            Label { text: root.ins.note; color: Theme.muted }
            Item { Layout.fillWidth: true }
            Button { text: "Close"; onClicked: root.close() }
        }
    }
}
