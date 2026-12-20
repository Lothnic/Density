import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// 1.0 hsl.build: eight band swatches, hue/saturation/lightness of the selected band, band reset.
ColumnLayout {
    id: mixer
    property int band: 0
    readonly property var bands: ["Red", "Orange", "Yellow", "Green", "Aqua", "Blue", "Purple", "Magenta"]
    readonly property var colours: ["#ef5858", "#f69942", "#ead644", "#61cf78", "#58dbdb", "#498def", "#945add", "#df53ad"]

    objectName: "hsl"
    spacing: 6
    Layout.fillWidth: true

    RowLayout {
        Layout.fillWidth: true
        Label { text: "HSL   /   " + mixer.bands[mixer.band].toUpperCase(); color: Theme.muted; Layout.fillWidth: true }
        Button { objectName: "hslReset"; text: "Reset band"; onClicked: grade.hslReset(mixer.band) }
    }
    RowLayout {
        spacing: 6
        Repeater {
            model: mixer.bands
            AbstractButton {
                required property string modelData
                required property int index
                objectName: "band:" + modelData
                implicitWidth: 28
                implicitHeight: 28
                checked: mixer.band === index
                onClicked: mixer.band = index
                Accessible.name: modelData + " HSL band"
                ToolTip.visible: hovered
                ToolTip.text: modelData
                background: Rectangle {
                    radius: 14
                    color: mixer.colours[parent.index]
                    border.width: 3
                    border.color: parent.checked ? "white" : parent.hovered ? "#82929c" : "#16191c"
                }
            }
        }
    }
    StackLayout {
        currentIndex: mixer.band
        Layout.fillWidth: true
        Repeater {
            model: mixer.bands
            ColumnLayout {
                id: page
                required property string modelData
                spacing: 6
                Repeater {
                    model: [["Hue", "°"], ["Saturation", "%"], ["Lightness", "%"]]
                    ControlRow {
                        required property var modelData
                        name: page.modelData + " " + modelData[0]
                        title: modelData[0] + " (" + modelData[1] + ")"
                    }
                }
            }
        }
    }
}
