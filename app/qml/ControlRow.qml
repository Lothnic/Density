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
    PixelCombo {
        id: combo
        objectName: row.segmented ? "combo" : "menu"
        visible: row.menu && !row.segmented
        model: row.choices
        currentIndex: { grade.revision; return grade.menuIndex(row.name) }
        onActivated: (index) => grade.choice(row.name, index)
        Accessible.name: row.title
        Layout.fillWidth: true
    }
    // Short choices as one row of buttons. Same interface as the combo box (currentIndex, activated).
    PixelBox {
        id: segments
        objectName: row.segmented ? "menu" : "segments"
        visible: row.segmented
        property int currentIndex: { grade.revision; return grade.menuIndex(row.name) }
        signal activated(int index)
        onActivated: (index) => grade.choice(row.name, index)
        Layout.fillWidth: true
        implicitHeight: 30
        color: Theme.raised
        Accessible.role: Accessible.PageTabList
        Accessible.name: row.title
        RowLayout {
            anchors.fill: parent
            anchors.margins: Theme.px
            spacing: 0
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
                        font.weight: seg.checked ? Font.DemiBold : Font.Normal
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Item {
                        // pixel divider between unselected neighbours
                        Rectangle { visible: seg.index > 0 && !seg.checked && segments.currentIndex !== seg.index - 1; x: 0; y: 6; width: Theme.px / 2; height: parent.height - 12; color: Theme.border }
                        PixelBox {
                            anchors.fill: parent
                            visible: seg.checked || seg.hovered || seg.visualFocus
                            color: seg.checked ? Theme.accentSoft : Theme.hover
                            border: seg.visualFocus || seg.checked ? Theme.accent : Theme.hover
                        }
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
        background: Item {
            x: slider.leftPadding
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            implicitWidth: 160
            implicitHeight: 3 * Theme.px
            width: slider.availableWidth
            height: implicitHeight
            // Groove: a stepped bar, filled with sage from the origin (0 for bipolar controls, the
            // minimum otherwise) in whole pixels; the handle also moves in whole pixels.
            PixelBox { anchors.fill: parent; color: Theme.raised; border: Theme.line; px: 1 }
            Rectangle {
                readonly property real origin: slider.from < 0 ? (0 - slider.from) / (slider.to - slider.from) : 0
                x: Math.round(Math.min(origin, slider.visualPosition) * parent.width / Theme.px) * Theme.px
                width: Math.round(Math.abs(slider.visualPosition - origin) * parent.width / Theme.px) * Theme.px
                height: parent.height
                color: row.enabled ? Theme.accent : Theme.faint
            }
        }
        handle: PixelBox {
            x: Math.round((slider.leftPadding + slider.visualPosition * (slider.availableWidth - width)) / Theme.px) * Theme.px
            y: slider.topPadding + slider.availableHeight / 2 - height / 2
            implicitWidth: 6 * Theme.px
            implicitHeight: 8 * Theme.px
            shadow: slider.pressed ? 0 : 1
            color: slider.pressed ? Theme.accent : slider.hovered ? Theme.hover : Theme.panel
            border: slider.visualFocus || slider.pressed ? Theme.accent : Theme.text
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
        background: PixelBox {
            visible: entry.activeFocus || hover.hovered
            color: Theme.raised
            border: entry.activeFocus ? Theme.accent : Theme.line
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
            color: row.keyState > 0 ? Theme.accentInk : Theme.faint
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: PixelBox { visible: keyButton.hovered; color: Theme.hover; border: Theme.hover }
        Accessible.name: row.title + (row.keyState === 2 ? " keyframe at playhead" : row.keyState === 1 ? " has keyframes" : " no keyframes")
        ToolTip.visible: hovered
        ToolTip.text: row.keyState === 2 ? "Keyframe · " + grade.keyEasing(row.name) + ". Click to remove, right-click to change easing."
                                         : "Keyframe at the playhead. Right-click a keyframe to cycle linear, ease-in-out and hold."
        TapHandler { acceptedButtons: Qt.RightButton; onTapped: grade.keyEase(row.name) }
    }
}
