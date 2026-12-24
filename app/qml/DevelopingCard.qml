import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// What the engine is doing while it develops a negative: the loupe on the crystals of the tile at
// hand, how many crystals so far, and how long is left. Every figure comes from `developer`.
PixelBox {
    id: card
    property bool cancellable: true
    readonly property bool wide: width >= 440
    implicitWidth: 520
    implicitHeight: row.implicitHeight + 28
    color: Theme.panel
    border: Theme.line
    shadow: 2

    function billions(n) { return (n / 1e9).toLocaleString(Qt.locale(), "f", 1) }
    function time(s) {
        if (s < 0) return "Measuring the time left"
        return s < 60 ? "About " + s + " s left" : "About " + Math.ceil(s / 60) + " min left"
    }
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }

    RowLayout {
        id: row
        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 14 }
        spacing: 16
        ColumnLayout {
            visible: card.wide
            spacing: 4
            Rectangle {
                implicitWidth: 176; implicitHeight: 132
                color: Theme.canvas
                Image {
                    objectName: "loupe"
                    anchors.fill: parent
                    visible: developer.loupeWidth > 0
                    source: developer.loupeWidth > 0 ? "image://developer/loupe/" + developer.generation : ""
                    cache: false
                    smooth: true
                }
                Rectangle { anchors.fill: parent; color: "transparent"; border { width: Theme.px; color: Theme.line } }
            }
            Label {
                text: developer.loupeWidth > 0 ? "Dye clouds here, " + Math.round(developer.loupeWidth) + " µm wide" : "Waiting for the first crystals"
                color: Theme.muted
                font.pixelSize: 12
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 6
            Label {
                objectName: "stage"
                text: developer.stage
                color: Theme.heading
                font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold
                Layout.fillWidth: true
                elide: Text.ElideRight
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
            }
            Label {
                objectName: "crystalCount"
                text: developer.progress > 0 ? card.billions(developer.crystals) + " of " + card.billions(developer.total) + " billion crystals"
                                             : "Working out the light on the film"
                color: Theme.text
                font.pixelSize: 14
                font.weight: Font.Medium
                Layout.fillWidth: true
                elide: Text.ElideRight
            }
            ProgressBar {
                id: bar
                objectName: "developProgress"
                Layout.fillWidth: true
                value: developer.progress
                Accessible.name: "Developing the negative"
                background: PixelBox { implicitHeight: 5 * Theme.px; px: 1; color: Theme.raised }
                contentItem: Item { Rectangle { width: Math.round(bar.visualPosition * parent.width / Theme.px) * Theme.px; height: parent.height; color: Theme.accent } }
            }
            Label {
                visible: developer.progress > 0
                text: Math.round(100 * developer.developed / Math.max(1, developer.crystals)) + "% of them caught enough light and turned into dye"
                color: Theme.muted
                font.pixelSize: 12
                wrapMode: Text.Wrap
                Layout.fillWidth: true
            }
            RowLayout {
                Layout.fillWidth: true
                Label {
                    objectName: "timeLeft"
                    text: developer.progress >= 1 ? "Almost done" : card.time(developer.secondsLeft)
                    color: Theme.muted
                    font.pixelSize: 12
                    Layout.fillWidth: true
                }
                PanelButton { objectName: "stopDeveloping"; visible: card.cancellable; text: "Stop"; onClicked: developer.cancel() }
            }
        }
    }
}
