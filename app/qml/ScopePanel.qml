import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// 1.0 scopes.Scope: RGB histogram of the displayed 8-bit preview, channel and log toggles, clipping
// shares at 0 and 255, hover readout, fold (folded by default). Bins and text come from `viewer`.
Rectangle {
    id: root
    implicitWidth: 340
    implicitHeight: column.implicitHeight + 12
    color: Theme.panel
    property bool shown: false
    readonly property var colours: Theme.channels

    // Covers the viewer underneath: its controls and pan/zoom take no clicks or wheel through this.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }

    component Toggle: Button {
        id: t
        checkable: true
        implicitHeight: 22
        focusPolicy: Qt.TabFocus
        contentItem: Label { text: t.text; color: t.checked ? Theme.text : t.hovered ? Theme.muted : Theme.faint; font.pixelSize: 11; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
        background: PixelBox { implicitWidth: 30; visible: t.checked || t.visualFocus; color: Theme.hover; border: t.visualFocus ? Theme.accent : Theme.hover }
    }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        anchors.topMargin: 6
        anchors.bottomMargin: 6
        spacing: 4
        RowLayout {
            spacing: 2
            Toggle {
                objectName: "fold"
                text: "Histogram"
                checked: root.shown
                onClicked: root.shown = checked
                Accessible.name: (root.shown ? "Hide" : "Show") + " histogram"
                Layout.preferredWidth: 110
                contentItem: Row {
                    spacing: 8
                    PixelIcon { name: root.shown ? "down" : "right"; px: 1; anchors.verticalCenter: parent.verticalCenter; color: Theme.heading }
                    Label { text: parent.parent.text; color: parent.parent.hovered ? Theme.text : Theme.heading; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 14; verticalAlignment: Text.AlignVCenter; height: parent.height }
                }
                background: null
            }
            Item { Layout.fillWidth: true }
            Repeater {
                model: ["RGB", "R", "G", "B"]
                Toggle {
                    required property int index
                    required property string modelData
                    objectName: "channel" + modelData
                    visible: root.shown
                    text: modelData
                    checked: viewer.channel === index - 1
                    onClicked: viewer.channel = index - 1
                }
            }
            Toggle { objectName: "log"; visible: root.shown; text: "Log"; checked: viewer.log; onClicked: viewer.log = checked }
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
            readonly property bool dark: Theme.dark
            onDarkChanged: requestPaint()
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
                    p.strokeStyle = Theme.canvasText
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
            color: Theme.muted
            font.family: Theme.mono
            font.pixelSize: 11
        }
    }
}
