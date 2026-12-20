import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Lumen

// 1.0 profile_dialog.ProfileDialog: film simulation details for a LUT, then main.Desk.add_profile.
Dialog {
    id: dialog
    property string path
    property string error  // the last install error, shown by the caller

    objectName: "profileDialog"
    title: "Add film profile"
    modal: true
    width: 484
    anchors.centerIn: Overlay.overlay
    standardButtons: Dialog.Ok | Dialog.Cancel

    function openFor(file) {
        path = file
        const f = grade.profileFields(file)
        name.text = f.name
        kind.currentIndex = Math.max(0, kind.indexOfValue(f.kind))
        iso.value = f.iso
        grain.value = Math.round(f.grain * 100)
        source.text = f.source
        open()
        name.forceActiveFocus()
        name.selectAll()
    }

    Component.onCompleted: {
        const ok = standardButton(Dialog.Ok)
        ok.text = "Add profile"
        ok.enabled = Qt.binding(() => name.text.trim().length > 0)
    }
    onAccepted: error = grade.addProfile(path, name.text, iso.value, kind.currentValue, grain.value / 100, source.text)

    ColumnLayout {
        anchors.fill: parent
        spacing: 10
        Label { text: dialog.path.split("/").pop(); color: Theme.muted; elide: Text.ElideMiddle; Layout.fillWidth: true }
        GridLayout {
            columns: 2
            columnSpacing: 18
            rowSpacing: 10
            Layout.fillWidth: true
            Label { text: "Name" }
            TextField { id: name; objectName: "name"; maximumLength: 64; placeholderText: "Name shown in Film"; Layout.fillWidth: true }
            Label { text: "Type" }
            ComboBox {
                id: kind
                objectName: "kind"
                Accessible.name: "Type"
                textRole: "text"
                valueRole: "kind"
                model: [{ text: "Creative", kind: "creative" }, { text: "Color negative", kind: "negative" },
                        { text: "Color positive / slide", kind: "positive" }, { text: "Black and white", kind: "mono" }]
                Layout.fillWidth: true
            }
            Label { text: "ISO" }
            SpinBox { id: iso; objectName: "iso"; from: 6; to: 6400; value: 200; editable: true; Layout.fillWidth: true }
            Label { text: "Grain factor" }
            SpinBox {  // hundredths: 0-2 in steps of 0.05, two decimals
                id: grain
                objectName: "grain"
                from: 0
                to: 200
                stepSize: 5
                value: 100
                editable: true
                textFromValue: (v) => (v / 100).toFixed(2) + " ×"
                valueFromText: (t) => Math.round(parseFloat(t) * 100)
                Layout.fillWidth: true
            }
            Label { text: "Source" }
            TextField { id: source; objectName: "source"; maximumLength: 120; placeholderText: "Creator, scan or collection (optional)"; Layout.fillWidth: true }
        }
        Label {
            text: "Use a 3D .cube or Hald PNG/TIFF with sRGB input and output only. ISO and grain tune the simulation. Importing a LUT does not verify a match to real film."
            wrapMode: Text.WordWrap
            color: Theme.muted
            Layout.fillWidth: true
        }
    }
}
