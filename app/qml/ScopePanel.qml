import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// 1.0 scopes.Scope: RGB histogram of the displayed 8-bit preview, channel and log toggles, clipping
// shares at 0 and 255, hover readout, fold. Bins and text come from `viewer`.
Rectangle {
    id: root
    width: 340
    height: column.implicitHeight + 12
    radius: 6
    color: Qt.rgba(0.11, 0.11, 0.115, 0.92)
    border.color: Theme.border
    property bool shown: true
    readonly property var colours: ["#ff756e", "#62d494", "#6ca8ff"]

    // Covers the viewer underneath: its controls and pan/zoom take no clicks or wheel through this.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }

    component Toggle: Button {
        id: t
        checkable: true
        implicitHeight: 22
        contentItem: Label { text: t.text; color: t.checked ? Theme.accent : Theme.muted; font.pixelSize: 11; horizontalAlignment: Text.AlignHCenter }
        background: Rectangle { implicitWidth: 30; radius: 4; color: t.checked ? Theme.border : "transparent" }
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 6
        spacing: 4
        RowLayout {
            spacing: 2
            Toggle {
                objectName: "fold"
                text: (root.shown ? "▾" : "▸") + "  HISTOGRAM"
                checked: root.shown
                onClicked: root.shown = checked
                Layout.preferredWidth: 104
            }
            Item { Layout.fillWidth: true }
            Repeater {
                model: ["RGB", "R", "G", "B"]
                Toggle {
                    required property int index
                    required property string modelData
                    objectName: "channel" + modelData
                    text: modelData
                    checked: viewer.channel === index - 1
                    onClicked: viewer.channel = index - 1
                }
            }
            Toggle { objectName: "log"; text: "Log"; checked: viewer.log; onClicked: viewer.log = checked }
        }
        Canvas {
            id: plot
            objectName: "plot"
            visible: root.shown
            Layout.fillWidth: true
            Layout.preferredHeight: 78
            readonly property rect chart: Qt.rect(5, 4, width - 10, height - 8)
            property var values: viewer.scope
            onValuesChanged: requestPaint()
            Connections { target: viewer; function onScopeChanged() { plot.requestPaint() } }
            onPaint: {
                const p = getContext("2d"), a = chart
                p.reset()
                p.fillStyle = Theme.canvas
                p.fillRect(0, 0, width, height)
                p.strokeStyle = Theme.border
                p.lineWidth = 1
                for (const f of [0.25, 0.5, 0.75]) {
                    p.beginPath(); p.moveTo(a.x + f * a.width, a.y); p.lineTo(a.x + f * a.width, a.y + a.height); p.stroke()
                }
                if (!values || values.length !== 3) return
                p.globalCompositeOperation = "lighter"  // 1.0 CompositionMode_Plus
                const dx = a.width / 255, bottom = a.y + a.height
                for (let c = 0; c < 3; ++c) {
                    const v = values[c]
                    if (!v || v.length === 0) continue
                    p.beginPath()
                    p.moveTo(a.x, bottom - v[0] * a.height)
                    for (let i = 1; i < 256; ++i) p.lineTo(a.x + i * dx, bottom - v[i] * a.height)
                    p.strokeStyle = root.colours[c]
                    p.lineWidth = 1.1
                    p.stroke()
                    p.lineTo(a.x + a.width, bottom); p.lineTo(a.x, bottom); p.closePath()
                    p.fillStyle = Qt.alpha(root.colours[c], 74 / 255)
                    p.fill()
                }
                if (viewer.level >= 0) {
                    p.globalCompositeOperation = "source-over"
                    p.strokeStyle = "#f4ead5"
                    p.beginPath(); p.moveTo(a.x + dx * viewer.level, a.y); p.lineTo(a.x + dx * viewer.level, bottom); p.stroke()
                }
            }
            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.CrossCursor
                onPositionChanged: (m) => viewer.level = Math.min(255, Math.max(0, Math.round((m.x - plot.chart.x) * 255 / plot.chart.width)))
                onExited: viewer.level = -1
            }
        }
        Label {
            objectName: "readout"
            visible: root.shown
            textFormat: Text.RichText
            text: viewer.readout
            color: "#b5c0c6"
            font.family: Theme.mono
            font.pixelSize: 11
        }
    }
}
