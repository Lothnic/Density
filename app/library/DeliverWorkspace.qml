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
    property alias filmDeveloper: deliver.developer  // shows photos that develop every crystal
    property alias start: deliver.start  // in and out points of a clip
    property alias end: deliver.end

    signal finished(string text)         // an export ended: one line saying how

    DeliverModel { id: deliver }
    Connections {
        target: deliver.queue
        function onFinished(row) {
            const at = deliver.queue.index(row, 0)
            root.finished(deliver.queue.data(at, Qt.UserRole + 4))  // ExportQueue.StatusRole
        }
    }
    function folderOf(path) { return path.replace(/[\\/][^\\/]*$/, "") }
    function url(path) { return "file://" + (path.startsWith("/") ? "" : "/") + path.split(/[\\/]/).map(encodeURIComponent).join("/") }
    function save() {
        target.selectedFile = deliver.suggestion()
        target.open()
    }

    // Covers the viewer underneath: its controls and pan/zoom take no clicks or wheel through this.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }
    FileDialog {
        id: target
        title: "Export to"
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

    component Caption: Label { color: Theme.heading; font.pixelSize: 13; font.weight: Font.Medium; Layout.topMargin: 6 }
    RowLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 16
        ColumnLayout {
            objectName: "settings"
            // At most half the width: the queue keeps room to read job names and status.
            Layout.preferredWidth: Math.min(Theme.adjustments, (root.width - 65) / 2)
            Layout.maximumWidth: Layout.preferredWidth
            Layout.fillHeight: true
            spacing: 8
            Label { text: "Export"; color: Theme.text; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold }
            Caption { text: "Your file"; Layout.topMargin: 0 }
            Label { objectName: "sourceInfo"; text: deliver.sourceInfo; color: Theme.muted; font.pixelSize: 13; Layout.fillWidth: true; wrapMode: Text.Wrap }
            Caption { text: "Format" }
            PixelCombo {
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
            PixelCombo {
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
            Caption { text: "What you get" }
            Label {
                objectName: "summary"
                Layout.fillWidth: true
                text: deliver.summary
                color: Theme.muted
                font.pixelSize: 12
                lineHeight: 1.3
                wrapMode: Text.Wrap
            }
            PanelButton {
                objectName: "export"
                text: "Save as…"
                glyph: "export"
                primary: true
                Layout.topMargin: 10
                enabled: deliver.formats.length > 0 && (!deliver.movie || deliver.codecs.length > 0)
                onClicked: root.save()
            }
            Item { Layout.fillHeight: true }
        }
        Rectangle { Layout.preferredWidth: Theme.px; Layout.fillHeight: true; color: Theme.border }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8
            Caption { text: "Exports"; Layout.topMargin: 32 }
            // An export that develops every crystal: its negative and what the engine is doing.
            Loader {
                id: film
                active: deliver.developer !== null && deliver.developer.running && deliver.developer.exporting
                visible: active
                Layout.fillWidth: true
                Layout.preferredHeight: active ? item.implicitHeight : 0
                sourceComponent: ColumnLayout {
                    spacing: 8
                    Image {
                        objectName: "exportNegative"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(root.height * 0.42, 420)
                        fillMode: Image.PreserveAspectFit
                        source: developer.progress > 0 ? "image://developer/negative/" + developer.generation : ""  // nothing to see before the first tile
                        cache: false
                    }
                    DevelopingCard { cancellable: false; Layout.fillWidth: true }
                }
            }
            ListView {
                id: queue
                objectName: "queue"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 6
                model: deliver.queue
                delegate: PixelBox {
                    id: job
                    required property int index
                    required property string name
                    required property string target
                    required property string status
                    required property int progress
                    required property int state
                    readonly property bool done: state === ExportQueue.Done
                    width: ListView.view.width
                    height: jobColumn.implicitHeight + 20
                    color: Theme.raised
                    border: state === ExportQueue.Failed ? Theme.error : done ? Theme.accent : Theme.line
                    HoverHandler { id: hover }
                    ToolTip.visible: hover.hovered
                    ToolTip.delay: 700
                    ToolTip.text: job.target
                    ColumnLayout {
                        id: jobColumn
                        anchors { left: parent.left; right: parent.right; top: parent.top; margins: 10 }
                        spacing: 6
                        Label { text: job.name; color: Theme.text; font.weight: Font.Medium; elide: Text.ElideMiddle; Layout.fillWidth: true }
                        ProgressBar {
                            id: bar
                            Layout.fillWidth: true
                            from: 0; to: 100
                            value: job.progress
                            visible: job.state === ExportQueue.Running
                            Accessible.name: "Exporting " + job.name
                            background: PixelBox { implicitHeight: 5 * Theme.px; px: 1; color: Theme.panel }
                            contentItem: Item { Rectangle { width: Math.round(bar.visualPosition * parent.width / Theme.px) * Theme.px; height: parent.height; color: Theme.accent } }
                        }
                        Label {
                            text: job.done ? "Saved in " + root.folderOf(job.target) : job.status
                            color: job.state === ExportQueue.Failed ? Theme.error : Theme.muted
                            font.pixelSize: 12
                            wrapMode: Text.Wrap
                            maximumLineCount: 3
                            elide: Text.ElideRight
                            Layout.fillWidth: true
                        }
                        RowLayout {
                            visible: job.done || job.state <= ExportQueue.Running
                            spacing: 8
                            PanelButton { objectName: "openResult"; visible: job.done; text: "Open"; Accessible.name: "Open " + job.name; onClicked: Qt.openUrlExternally(root.url(job.target)) }
                            PanelButton { objectName: "showFolder"; visible: job.done; text: "Show folder"; glyph: "folder"; Accessible.name: "Show the folder of " + job.name; onClicked: Qt.openUrlExternally(root.url(root.folderOf(job.target))) }
                            PanelButton { visible: !job.done; text: "Cancel"; Accessible.name: "Cancel " + job.name; onClicked: deliver.queue.cancel(job.index) }
                        }
                    }
                }
                Label {
                    visible: queue.count === 0
                    width: parent.width
                    text: "Nothing exported yet. Finished files show up here, with a button to open them."
                    color: Theme.faint
                    font.pixelSize: 12
                    wrapMode: Text.WordWrap
                }
            }
        }
    }
}
