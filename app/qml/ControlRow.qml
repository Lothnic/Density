import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// One control of core/controls.inc (1.0 panel.slider / box): a menu (segmented buttons when the
// choices are short) or a slider with its value. The value is plain text; hovering the row or
// focusing it shows the entry field (filmlab.entry). The keyframe toggle shows in Motion only.
RowLayout {
    id: row
    property string name
    readonly property var spec: grade.control(name)
    // Plainer names on screen only: setting keys, projects and recipes keep 1.0's.
    readonly property var plainLabels: ({ "Renderer": "Process", "Camera": "Camera input" })
    readonly property var plainChoices: ({
        "Instant · stock profiles": "Stock profile", "Physical · Gold 200": "Physical film · Gold 200",
        "Tube · colour video": "Video tube", "Direct LUT": "Colour table only",
        "Camera reconstruction": "Camera match", "Editor reconstruction": "Standard camera" })
    property string title: plainLabels[name] || spec.label
    readonly property var choices: spec.choices.map(c => plainChoices[c] || c)
    readonly property bool menu: spec.choices.length > 0
    readonly property bool segmented: menu && choices.length <= 4 && choices.every(c => c.length <= 12)
    readonly property int keyState: { grade.revision; return grade.keyState(name) }
    readonly property bool motion: typeof desk !== "undefined" && desk.workspace === 3

    objectName: "control:" + name
    visible: { grade.revision; return grade.shown(name) }
    enabled: { grade.revision; return grade.enabled(name) }
    spacing: 8
    Layout.fillWidth: true

    HoverHandler { id: hover }

    Label {
        text: row.title
        color: row.enabled ? Theme.muted : Theme.faint
        elide: Text.ElideRight
        Layout.preferredWidth: 104
        ToolTip.visible: labelHover.hovered && truncated
        ToolTip.text: row.title
        HoverHandler { id: labelHover }
    }
    ComboBox {
        id: combo
        objectName: row.segmented ? "combo" : "menu"
        visible: row.menu && !row.segmented
        model: row.choices
        currentIndex: { grade.revision; return grade.menuIndex(row.name) }
        onActivated: (index) => grade.choice(row.name, index)
        Accessible.name: row.title
        Layout.fillWidth: true
        implicitHeight: 32
    }
    // Short choices as one row of buttons. Same interface as the combo box (currentIndex, activated).
    Rectangle {
        id: segments
        objectName: row.segmented ? "menu" : "segments"
        visible: row.segmented
        property int currentIndex: { grade.revision; return grade.menuIndex(row.name) }
        signal activated(int index)
        onActivated: (index) => grade.choice(row.name, index)
        Layout.fillWidth: true
        implicitHeight: 30
        radius: Theme.radius
        color: Theme.raised
        Accessible.role: Accessible.PageTabList
        Accessible.name: row.title
        RowLayout {
            anchors.fill: parent
            anchors.margins: 2
            spacing: 2
            Repeater {
                model: row.segmented ? row.choices : []
                AbstractButton {
                    id: seg
                    required property int index
                    required property string modelData
                    text: modelData
                    checked: segments.currentIndex === index
                    focusPolicy: Qt.TabFocus
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Accessible.role: Accessible.PageTab
                    Accessible.name: row.title + " " + modelData
                    onClicked: segments.activated(index)
                    contentItem: Label {
                        text: seg.text
                        color: seg.checked ? Theme.text : Theme.muted
                        font.pixelSize: 12
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        radius: Theme.radius - 2
                        color: seg.checked ? Theme.hover : seg.hovered ? Qt.lighter(Theme.raised, 1.15) : "transparent"
                        border.color: seg.visualFocus ? Theme.accent : seg.checked ? Theme.line : "transparent"
                    }
                }
            }
        }
    }
    Slider {
        id: slider
        objectName: "slider"
        visible: !row.menu
        from: row.spec.min
        to: row.spec.max
        stepSize: 1
        snapMode: Slider.SnapAlways
        value: { grade.revision; return grade.value(row.name) }
        // 1.0: pressing records one undo step for the whole drag; keys and wheel record each move.
        onPressedChanged: if (pressed) grade.remember()
        onMoved: grade.adjust(row.name, Math.round(value), pressed)
        Accessible.name: row.title
        Layout.fillWidth: true
        // Double-click types the value.
        TapHandler { onDoubleTapped: { entry.forceActiveFocus(); entry.selectAll() } }
        background: Rectangle {
            x: slider.leftPadding
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            implicitWidth: 160
            implicitHeight: 4
            width: slider.availableWidth
            height: 4
            radius: 2
            color: Theme.line
            Rectangle {  // fill from the origin (0 for bipolar controls, the minimum otherwise)
                readonly property real origin: slider.from < 0 ? (0 - slider.from) / (slider.to - slider.from) : 0
                x: Math.min(origin, slider.visualPosition) * parent.width
                width: Math.abs(slider.visualPosition - origin) * parent.width
                height: parent.height
                radius: 2
                color: row.enabled ? Theme.accent : Theme.faint
            }
        }
        handle: Rectangle {
            x: slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            implicitWidth: 14
            implicitHeight: 14
            radius: 7
            color: slider.pressed ? Theme.accent : Theme.text
            border.color: slider.visualFocus ? Theme.accent : Theme.panel
            border.width: 2
            scale: slider.pressed || slider.hovered ? 1.15 : 1
            Behavior on scale { NumberAnimation { duration: 90 } }
        }
    }
    TextField {
        id: entry
        objectName: "entry"
        visible: !row.menu
        text: { grade.revision; return grade.display(row.name) }
        horizontalAlignment: Text.AlignRight
        selectByMouse: true
        onEditingFinished: grade.entry(row.name, text)
        Accessible.name: row.title + " value"
        Layout.preferredWidth: 58
        implicitHeight: 28
        color: activeFocus || hover.hovered ? Theme.text : Theme.muted
        font.pixelSize: 12
        rightPadding: 6
        leftPadding: 4
        background: Rectangle {
            radius: 4
            color: entry.activeFocus || hover.hovered ? Theme.raised : "transparent"
            border.color: entry.activeFocus ? Theme.accent : hover.hovered ? Theme.line : "transparent"
        }
    }
    ToolButton {
        id: keyButton
        objectName: "key"
        visible: !row.menu && row.motion
        enabled: grade.video
        text: row.keyState === 2 ? "◆" : row.keyState === 1 ? "◈" : "◇"
        checkable: true
        checked: row.keyState === 2
        onClicked: grade.keyToggle(row.name)
        implicitWidth: 28
        implicitHeight: 28
        contentItem: Label {
            text: keyButton.text
            color: row.keyState > 0 ? Theme.accent : Theme.faint
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle { radius: 4; color: keyButton.hovered ? Theme.hover : "transparent" }
        Accessible.name: row.title + (row.keyState === 2 ? " keyframe at playhead" : row.keyState === 1 ? " has keyframes" : " no keyframes")
        ToolTip.visible: hovered
        ToolTip.text: row.keyState === 2 ? "Keyframe · " + grade.keyEasing(row.name) + ". Click to remove, right-click to change easing."
                                         : "Keyframe at the playhead. Right-click a keyframe to cycle linear, ease-in-out and hold."
        TapHandler { acceptedButtons: Qt.RightButton; onTapped: grade.keyEase(row.name) }
    }
}
