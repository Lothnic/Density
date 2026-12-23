import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// 1.0 curves.CurvePad: master and RGB point curves with three interior points at 64, 128 and 192.
// Drag vertically; Left/Right select a point, Up/Down change its level (Shift: 10), Delete resets it.
ColumnLayout {
    id: editor
    property int channel: 0
    property int point: 1
    property bool recorded: false  // one undo step per drag
    readonly property var colours: [Theme.luma].concat(Theme.channels)
    readonly property var levels: [64, 128, 192]  // curves.ANCHORS

    objectName: "curves"
    spacing: 6
    Layout.fillWidth: true

    RowLayout {
        Layout.fillWidth: true
        ComboBox {
            objectName: "channel"
            Accessible.name: "Curve channel"
            model: ["Master", "Red", "Green", "Blue"]
            currentIndex: editor.channel
            onActivated: (index) => editor.channel = index
            Layout.fillWidth: true
        }
        Button {
            objectName: "curveReset"
            text: "Reset channel"
            enabled: { grade.revision; return [0, 1, 2].some(i => grade.curveLevel(editor.channel, i) !== editor.levels[i]) }
            onClicked: grade.curveReset(editor.channel)
        }
    }

    Item {
        id: pad
        objectName: "curvePad"
        implicitHeight: 178
        Layout.fillWidth: true
        activeFocusOnTab: true
        readonly property bool visualFocus: activeFocus
        Accessible.name: "Tone curve"

        function level(y) { return Math.round((height - 10 - y) * 255 / (height - 20)) }
        function at(x, y) { return Qt.point(10 + x * (width - 20) / 255, height - 10 - y * (height - 20) / 255) }

        Canvas {
            id: canvas
            anchors.fill: parent
            property int revision: grade.revision
            onRevisionChanged: requestPaint()
            readonly property bool dark: Theme.dark
            onDarkChanged: requestPaint()
            Connections {
                target: editor
                function onChannelChanged() { canvas.requestPaint() }
                function onPointChanged() { canvas.requestPaint() }
            }
            onPaint: {
                const g = getContext("2d")
                g.reset()
                g.fillStyle = Theme.canvas
                g.fillRect(10, 10, width - 20, height - 20)
                g.strokeStyle = Theme.border
                g.lineWidth = 1
                for (const a of editor.levels) {
                    let p = pad.at(a, 0), q = pad.at(a, 255)
                    g.beginPath(); g.moveTo(p.x, p.y); g.lineTo(q.x, q.y); g.stroke()
                    p = pad.at(0, a); q = pad.at(255, a)
                    g.beginPath(); g.moveTo(p.x, p.y); g.lineTo(q.x, q.y); g.stroke()
                }
                const levels = grade.curve(editor.channel)
                g.strokeStyle = editor.colours[editor.channel]
                g.lineWidth = 2
                g.beginPath()
                for (let i = 0; i < 256; ++i) {
                    const p = pad.at(i, levels[i] * 255)
                    if (i) g.lineTo(p.x, p.y); else g.moveTo(p.x, p.y)
                }
                g.stroke()
                for (let i = 0; i < 3; ++i) {
                    const c = pad.at(editor.levels[i], grade.curveLevel(editor.channel, i))
                    g.fillStyle = i === editor.point ? editor.colours[editor.channel] : Theme.panel
                    g.beginPath(); g.arc(c.x, c.y, 5, 0, 2 * Math.PI); g.fill(); g.stroke()
                }
            }
        }

        MouseArea {
            anchors.fill: parent
            cursorShape: Qt.CrossCursor
            function drag(mouse) {
                if (grade.setCurve(editor.channel, editor.point, pad.level(mouse.y), !editor.recorded)) editor.recorded = true
            }
            onPressed: (mouse) => {
                pad.forceActiveFocus()
                let best = 0
                for (let i = 1; i < 3; ++i)
                    if (Math.abs(pad.at(editor.levels[i], 0).x - mouse.x) < Math.abs(pad.at(editor.levels[best], 0).x - mouse.x)) best = i
                editor.point = best
                editor.recorded = false
                drag(mouse)
            }
            onPositionChanged: (mouse) => drag(mouse)
            onReleased: (mouse) => drag(mouse)
        }

        Keys.onPressed: (event) => {
            const now = grade.curveLevel(editor.channel, editor.point)
            const step = event.modifiers & Qt.ShiftModifier ? 10 : 1
            if (event.key === Qt.Key_Left || event.key === Qt.Key_Right)
                editor.point = (editor.point + (event.key === Qt.Key_Right ? 1 : 2)) % 3
            else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down)
                grade.setCurve(editor.channel, editor.point, now + (event.key === Qt.Key_Up ? step : -step), true)
            else if (event.key === Qt.Key_Delete || event.key === Qt.Key_Backspace)
                grade.setCurve(editor.channel, editor.point, editor.levels[editor.point], true)
            else
                return
            event.accepted = true
        }
        Rectangle {
            anchors.fill: parent
            color: "transparent"
            radius: 5
            border.color: pad.activeFocus ? Theme.accent : "transparent"
        }
    }

    Label {
        objectName: "curveDetail"
        text: { grade.revision; return grade.curveDetail(editor.channel, editor.point) }
        color: Theme.muted
        font.family: Theme.mono
    }
}
