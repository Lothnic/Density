import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// Motion transport (1.0 main.Desk transport rows): play, scrubber with keyframe markers over the
// audio waveform, time/frame readout, in/out trims. Keys (when no text field has focus): , . and
// the arrows step source frames, Space plays, Shift+I / Shift+O go to in / out.
FocusScope {
    id: root
    required property var transport
    implicitWidth: column.implicitWidth + 16
    implicitHeight: column.implicitHeight + 16

    Keys.onPressed: (e) => handleKey(e)
    // 1.0 Play (Space) and Go to in/out (Shift+I/O) are window shortcuts: they act whichever
    // button, check box or combo box has focus (text fields keep their keys). The arrows stay
    // key presses that only reach here when the focused control ignores them.
    Shortcut { sequence: "Space"; enabled: root.visible; onActivated: root.transport.togglePlay() }
    Shortcut { sequence: "Shift+I"; enabled: root.visible; onActivated: root.transport.goIn() }
    Shortcut { sequence: "Shift+O"; enabled: root.visible; onActivated: root.transport.goOut() }
    function handleKey(e) {
        const n = {[Qt.Key_Left]: -1, [Qt.Key_Comma]: -1, [Qt.Key_Right]: 1, [Qt.Key_Period]: 1}[e.key]
        if (n && !(e.modifiers & Qt.ShiftModifier)) transport.step(n)
        else if (e.key === Qt.Key_Space) transport.togglePlay()
        else if (e.key === Qt.Key_I && e.modifiers & Qt.ShiftModifier) transport.goIn()
        else if (e.key === Qt.Key_O && e.modifiers & Qt.ShiftModifier) transport.goOut()
        else return
        e.accepted = true
    }

    component Small: Button {
        id: b
        focusPolicy: Qt.NoFocus
        contentItem: Label { text: b.text; color: b.enabled ? Theme.text : Theme.muted; horizontalAlignment: Text.AlignHCenter }
        background: Rectangle { implicitWidth: 64; implicitHeight: 26; radius: 4; color: b.down ? Theme.border : Theme.raised; border.color: Theme.border }
    }

    component Trim: RowLayout {
        id: trim
        property string name
        property real value
        signal edited(real seconds)
        spacing: 6
        Label { text: trim.name; color: Theme.muted }
        TextField {
            objectName: trim.name.toLowerCase() + "Field"
            readonly property string shown: trim.value.toFixed(3) + " s"
            text: shown
            color: Theme.text
            implicitWidth: 86
            validator: RegularExpressionValidator { regularExpression: /\d*\.?\d*( s)?/ }
            background: Rectangle { color: Theme.canvas; border.color: parent.activeFocus ? Theme.accent : Theme.border; radius: 3 }
            // Show the trim that was set, also when the edit left it unchanged (clamped or empty).
            onEditingFinished: { trim.edited(parseFloat(text) || 0); text = Qt.binding(() => shown); root.forceActiveFocus() }
        }
    }

    Rectangle { anchors.fill: parent; color: Theme.panel }

    ColumnLayout {
        id: column
        anchors.fill: parent
        anchors.margins: 8
        spacing: 4
        enabled: transport.loaded

        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Small { objectName: "play"; text: transport.playing ? "Pause" : "Play"; onClicked: transport.togglePlay() }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 2
                Slider {
                    id: scrubber
                    objectName: "scrubber"
                    palette.dark: Theme.fill
                    Layout.fillWidth: true
                    focusPolicy: Qt.NoFocus
                    from: 0
                    to: Math.max(0, Math.round(transport.duration * 1000) - 1)
                    stepSize: 1
                    onMoved: transport.scrub(value / 1000)
                    onPressedChanged: pressed ? transport.stop() : transport.seek(value / 1000)
                    Binding on value { value: transport.position * 1000; when: !scrubber.pressed }
                    background: Rectangle {
                        x: scrubber.leftPadding
                        y: scrubber.topPadding + scrubber.availableHeight / 2 - 2
                        width: scrubber.availableWidth
                        height: 4
                        radius: 2
                        color: Theme.border
                        Repeater {  // keyframes.Scrubber: a tick per keyframe time
                            objectName: "markers"
                            model: transport.keyTimes
                            Rectangle {
                                required property var modelData
                                width: 2
                                height: 14
                                y: -5
                                color: Theme.accent
                                x: scrubber.handle.width / 2 - 1 + (scrubber.to > 0 ? Math.min(1, modelData * 1000 / scrubber.to) : 0)
                                   * (scrubber.availableWidth - scrubber.handle.width)
                            }
                        }
                    }
                }
                Canvas {  // transport.Wave
                    id: wave
                    objectName: "wave"
                    Layout.fillWidth: true
                    Layout.preferredHeight: 26
                    onWidthChanged: requestPaint()
                    Connections { target: root.transport; function onWaveChanged() { wave.requestPaint() } }
                    onPaint: {
                        const g = getContext("2d")
                        g.clearRect(0, 0, width, height)
                        const cols = root.transport.waveColumns(Math.floor(width) - 12)
                        const mid = height / 2
                        g.strokeStyle = Theme.faint
                        g.beginPath()
                        for (let x = 0; x < cols.length; ++x) {
                            const r = Math.max(.5, cols[x] * mid)
                            g.moveTo(6.5 + x, Math.round(mid - r))
                            g.lineTo(6.5 + x, Math.round(mid + r))
                        }
                        g.stroke()
                    }
                }
            }
            Label {
                objectName: "readout"
                text: transport.readout
                color: Theme.muted
                font.family: Theme.mono
                font.pixelSize: 12
                Layout.preferredWidth: 220
            }
        }

        RowLayout {
            spacing: 8
            Trim { name: "In"; value: transport.inPoint; onEdited: (s) => transport.inPoint = s }
            Small { text: "Set in"; onClicked: transport.setInHere() }
            Small { text: "Go to in"; onClicked: transport.goIn() }
            Item { implicitWidth: 12 }
            Trim { name: "Out"; value: transport.outPoint; onEdited: (s) => transport.outPoint = s }
            Small { text: "Set out"; onClicked: transport.setOutHere() }
            Small { text: "Go to out"; onClicked: transport.goOut() }
        }
    }
}
