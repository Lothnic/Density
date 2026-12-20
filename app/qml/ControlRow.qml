import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// One control of core/controls.inc (1.0 panel.slider / box): a menu for controls with choices, else
// a slider with numeric entry (filmlab.entry) and a keyframe toggle at the playhead.
RowLayout {
    id: row
    property string name
    readonly property var spec: grade.control(name)
    property string title: spec.label
    readonly property bool menu: spec.choices.length > 0
    readonly property int keyState: { grade.revision; return grade.keyState(name) }

    objectName: "control:" + name
    visible: { grade.revision; return grade.shown(name) }
    enabled: { grade.revision; return grade.enabled(name) }
    spacing: 8
    Layout.fillWidth: true

    Label {
        text: row.title
        color: row.enabled ? Theme.text : Theme.muted
        elide: Text.ElideRight
        Layout.preferredWidth: 119
    }
    ComboBox {
        objectName: "menu"
        visible: row.menu
        model: row.spec.choices
        currentIndex: { grade.revision; return grade.menuIndex(row.name) }
        onActivated: (index) => grade.choice(row.name, index)
        Accessible.name: row.title
        Layout.fillWidth: true
    }
    Slider {
        objectName: "slider"
        palette.dark: Theme.fill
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
    }
    TextField {
        objectName: "entry"
        visible: !row.menu
        text: { grade.revision; return grade.display(row.name) }
        horizontalAlignment: Text.AlignRight
        selectByMouse: true
        onEditingFinished: grade.entry(row.name, text)
        Accessible.name: row.title + " value"
        Layout.preferredWidth: 56
    }
    ToolButton {
        objectName: "key"
        visible: !row.menu
        enabled: grade.video
        text: row.keyState === 2 ? "◆" : row.keyState === 1 ? "◈" : "◇"
        checkable: true
        checked: row.keyState === 2
        onClicked: grade.keyToggle(row.name)
        Accessible.name: row.title + (row.keyState === 2 ? " keyframe at playhead" : row.keyState === 1 ? " has keyframes" : " no keyframes")
        ToolTip.visible: hovered
        ToolTip.text: row.keyState === 2 ? "Keyframe · " + grade.keyEasing(row.name) + ". Click to remove, right-click to change easing."
                                         : "Keyframe at the playhead. Right-click a keyframe to cycle linear, ease-in-out and hold."
        TapHandler { acceptedButtons: Qt.RightButton; onTapped: grade.keyEase(row.name) }
    }
}
