import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Deliver workspace (1.0 main.Desk.export with vcodec.dialog): format first, codecs only once the
// encoders are probed, the summary of what the export writes (pixel format, bit depth, range,
// frame rate, audio), and an export queue with progress and cancel. Bind `source` and `grade` to
// the project; `start`/`end` to its in and out points.
Rectangle {
    id: root
    color: Theme.panel
    readonly property alias model: deliver
    property alias source: deliver.source
    property alias grade: deliver.grade
    property alias edit: deliver.edit    // a GradeModel: its settings and keyframes at enqueue
    property alias start: deliver.start  // in and out points of a clip
    property alias end: deliver.end

    DeliverModel { id: deliver }

    // Covers the viewer underneath: its controls and pan/zoom take no clicks or wheel through this.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }
    FileDialog {
        id: target
        title: "Choose a new file"
        fileMode: FileDialog.SaveFile
        nameFilters: deliver.formats.length ? [deliver.formats[deliver.format].label + " (*" + deliver.formats[deliver.format].ext + ")"] : []
        onAccepted: root.enqueue(selectedFile)
    }
    MessageDialog { id: warn; title: "Lumen Desk"; buttons: MessageDialog.Ok }

    function enqueue(path) {
        const message = deliver.enqueue(path)
        if (message !== "") { warn.text = message; warn.open() }
        return message
    }

    component Caption: Label { color: Theme.muted; font.pixelSize: 11; font.capitalization: Font.AllUppercase }
    component Choice: ComboBox {
        id: box
        contentItem: Label { text: box.displayText; color: box.enabled ? Theme.text : Theme.muted; leftPadding: 10; verticalAlignment: Text.AlignVCenter }
        background: Rectangle { implicitHeight: 30; radius: 5; color: Theme.raised; border.color: box.visualFocus ? Theme.accent : Theme.border }
    }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 12
        spacing: 16
        ColumnLayout {
            objectName: "settings"
            // At most half the width: the queue keeps room to read job names and status.
            Layout.preferredWidth: Math.min(Theme.adjustments, (root.width - 57) / 2)
            Layout.maximumWidth: Layout.preferredWidth
            Layout.fillHeight: true
            spacing: 8
            Caption { text: "Source" }
            Label { objectName: "sourceInfo"; text: deliver.sourceInfo; color: Theme.text; font.family: Theme.mono; Layout.fillWidth: true; wrapMode: Text.Wrap }
            Caption { text: "Format" }
            Choice {
                objectName: "format"
                Accessible.name: "Format"
                Layout.fillWidth: true
                model: deliver.formats
                textRole: "label"
                currentIndex: deliver.format
                enabled: count > 0
                onActivated: index => deliver.format = index
            }
            Caption { text: "Codec"; visible: deliver.movie }
            Choice {
                objectName: "codec"
                Accessible.name: "Codec"
                visible: deliver.movie
                Layout.fillWidth: true
                model: deliver.codecs
                textRole: "label"
                valueRole: "key"
                enabled: count > 0
                displayText: deliver.probing ? "Testing encoders…" : count ? currentText : "No working encoder"
                currentIndex: indexOfValue(deliver.codec)
                onActivated: deliver.codec = currentValue
            }
            PanelCheck {
                objectName: "audio"
                visible: deliver.movie
                text: "Include source audio"
                enabled: deliver.hasAudio
                checked: deliver.audio
                onToggled: deliver.audio = checked
            }
            Caption { text: "Writes" }
            Label {
                objectName: "summary"
                Layout.fillWidth: true
                text: deliver.summary
                color: Theme.text
                font.family: Theme.mono
                font.pixelSize: 12
                lineHeight: 1.3
                wrapMode: Text.Wrap
            }
            Item { Layout.fillHeight: true }
            PanelButton {
                objectName: "export"
                text: "Add to queue  ↗"
                primary: true
                Layout.fillWidth: true
                enabled: deliver.formats.length > 0 && (!deliver.movie || deliver.codecs.length > 0)
                onClicked: target.open()
            }
        }
        Rectangle { Layout.preferredWidth: 1; Layout.fillHeight: true; color: Theme.border }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8
            Caption { text: "Export queue" }
            ListView {
                id: queue
                objectName: "queue"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: deliver.queue
                delegate: Rectangle {
                    id: job
                    required property int index
                    required property string name
                    required property string target
                    required property string status
                    required property int progress
                    required property int state
                    width: ListView.view.width
                    height: 58
                    radius: 6
                    color: Theme.raised
                    ToolTip.visible: hover.hovered
                    ToolTip.text: job.target
                    HoverHandler { id: hover }
                    RowLayout {
                        anchors.fill: parent
                        anchors.margins: 10
                        spacing: 10
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 4
                            Label { text: job.name; color: Theme.text; elide: Text.ElideMiddle; Layout.fillWidth: true }
                            ProgressBar {
                                Layout.fillWidth: true
                                from: 0; to: 100
                                value: job.progress
                                visible: job.state === ExportQueue.Running
                                background: Rectangle { implicitHeight: 4; radius: 2; color: Theme.border }
                                contentItem: Rectangle { width: parent.visualPosition * parent.width; height: 4; radius: 2; color: Theme.accent }
                            }
                            Label {
                                text: job.status
                                color: job.state === ExportQueue.Failed ? Theme.accent : Theme.muted
                                font.family: Theme.mono; font.pixelSize: 11
                                elide: Text.ElideRight; Layout.fillWidth: true
                            }
                        }
                        PanelButton {
                            text: "Cancel"
                            visible: job.state === ExportQueue.Queued || job.state === ExportQueue.Running
                            onClicked: deliver.queue.cancel(job.index)
                        }
                    }
                }
            }
        }
    }
}
