import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Right sidebar of Develop and Film Lab (1.0 panel.build): one collapsible module per Film Lab
// module, rows generated from core/controls.inc. Film Lab shows Stock, Expired, Diffuse and Prints;
// Develop shows Light, Color, Texture and Optics.
Rectangle {
    id: root
    property string title: "DEVELOP"
    property var modules: ["Light", "Color", "Texture", "Optics"]  // shown in this order (shell.PAGES' page first)
    // The grid row of a module: its place in `modules`; hidden ones after, out of the way.
    function row(name) {
        const i = modules.indexOf(name)
        return i < 0 ? 10 + ["Stock", "Expired", "Diffuse", "Prints", "Light", "Color", "Texture", "Optics"].indexOf(name) : i + 1
    }

    color: Theme.panel

    component Heading: Label { color: Theme.muted; font.pixelSize: 11; font.letterSpacing: 1; Layout.topMargin: 4 }
    component Info: Label { color: Theme.muted; wrapMode: Text.WordWrap; Layout.fillWidth: true }
    component Rows: Repeater {
        ControlRow { required property string modelData; name: modelData }
    }
    component Group: ColumnLayout {
        property string group
        visible: { grade.revision; return grade.shown("group:" + group) }
        spacing: 6
        Layout.fillWidth: true
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        GridLayout {
            width: root.width - 24
            x: 12
            columns: 1
            rowSpacing: 10

            RowLayout {
                Layout.row: 0
                Layout.fillWidth: true
                Layout.topMargin: 10
                Label { text: root.title; color: Theme.text; font.bold: true; Layout.fillWidth: true }
                Button { objectName: "resetAll"; text: "Reset all"; onClicked: grade.preset("Clean") }
            }

            Module {
                name: "Stock"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Heading { text: "FILM STOCK" }
                ControlRow { name: "Renderer" }
                Group {
                    group: "tube"
                    Heading { text: "VIDEO TUBE   /   THREE TARGETS" }
                    Rows { model: ["Tube EV", "Traps", "Beam", "Fatigue"] }
                    Info { text: "Play a clip to build charge. Traps extend trails. Beam controls discharge. Fatigue changes the response after overload. Seeking clears the history." }
                }
                Group {
                    group: "filmcontrols"
                    ComboBox {
                        id: stockMenu
                        objectName: "stockMenu"
                        Accessible.name: "Film stock"
                        model: grade.presets
                        textRole: "name"
                        displayText: grade.presetName
                        Layout.fillWidth: true
                        onActivated: (index) => grade.preset(model[index].name)
                        delegate: ItemDelegate {
                            required property var modelData
                            required property int index
                            width: ListView.view ? ListView.view.width : implicitWidth
                            enabled: modelData.enabled
                            height: modelData.separator ? 9 : implicitHeight
                            highlighted: stockMenu.highlightedIndex === index
                            // profile_dialog.StatusDelegate: each film profile's status after its name.
                            text: modelData.status ? modelData.name + "   ·   " + modelData.status : modelData.name
                            contentItem: Item {
                                implicitHeight: modelData.separator ? 1 : label.implicitHeight
                                Rectangle { visible: modelData.separator; anchors.centerIn: parent; width: parent.width; height: 1; color: Theme.border }
                                Label { id: label; visible: !modelData.separator; text: parent.parent.text; color: parent.parent.enabled ? Theme.text : Theme.muted }
                            }
                        }
                    }
                    Button { objectName: "addProfile"; text: "Add film profile…"; onClicked: lutPicker.open() }
                    ControlRow { name: "Mix" }
                    Info {
                        objectName: "stockInfo"
                        text: { grade.revision; return grade.info("stock") }
                        ToolTip.visible: hover.hovered && ToolTip.text
                        ToolTip.text: { grade.revision; return grade.info("stockSource") }
                        HoverHandler { id: hover }
                    }
                    Group {
                        group: "gold"
                        Heading { text: "GOLD 200   /   NEGATIVE AND SCAN" }
                        Rows { model: ["Illuminant", "Dev time", "Dev temp", "Push pull", "Discrete sites"] }
                        Info { text: "Simulated lighting and development. Start at 6500 K, 100% and 38 °C. Use Direct output to inspect the scan." }
                    }
                    Group {
                        group: "instant"
                        Heading { text: "COLOUR TRANSFORM" }
                        ControlRow { name: "Camera" }
                        Button { text: "Isolate colour table"; onClicked: grade.isolate() }
                    }
                    Heading { text: "ACTIVE FILM SETTINGS" }
                    Info { text: { grade.revision; return grade.info("summary") } font.family: Theme.mono }
                    Info { objectName: "message"; id: message; color: Theme.accent; visible: text.length > 0 }
                }
            }

            Module {
                name: "Expired"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Label { text: { grade.revision; return grade.info("age") } color: Theme.text }
                Rectangle {  // 1.0 AgePad: left to right ages the roll, upward raises all three damage controls
                    id: agePad
                    objectName: "agePad"
                    implicitHeight: 151
                    Layout.fillWidth: true
                    radius: 6
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: "#193b42" }
                        GradientStop { position: .5; color: "#48413b" }
                        GradientStop { position: 1; color: "#a05135" }
                    }
                    readonly property real px: { grade.revision; return width * grade.value("Years") / 50 }
                    readonly property real py: { grade.revision; return height - height * (grade.value("Texture") + grade.value("Mottle") + grade.value("Edge Fog")) / 60 }
                    Label { text: "Damage ↑"; color: "#efe6df"; x: 8; y: 6 }
                    Label { text: "50 years"; color: "#efe6df"; anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 6 }
                    Rectangle { x: agePad.px; width: 1; height: parent.height; color: "#8cffe8cb" }
                    Rectangle { y: agePad.py; height: 1; width: parent.width; color: "#8cffe8cb" }
                    Rectangle { x: agePad.px - 7; y: agePad.py - 7; width: 14; height: 14; radius: 7; color: "#fac37e"; border.color: "#1d2021"; border.width: 2 }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.CrossCursor
                        function move(mouse, record) {
                            grade.agePad(Math.round(50 * mouse.x / width), Math.round(20 * (height - mouse.y) / height), record)
                        }
                        onPressed: (mouse) => move(mouse, true)
                        onPositionChanged: (mouse) => move(mouse, false)
                    }
                }
                ControlRow { name: "Years" }
                RowLayout {
                    Layout.fillWidth: true
                    Repeater {
                        model: ["Storage", "Character"]
                        ColumnLayout {
                            required property string modelData
                            Layout.fillWidth: true
                            Heading { text: modelData.toUpperCase() }
                            ControlRow { name: parent.modelData }
                        }
                    }
                }
                Rows { model: ["Texture", "Mottle", "Edge Fog"] }
                CheckBox {
                    objectName: "labCorrection"
                    text: { grade.revision; return grade.info("correction") }
                    checked: { grade.revision; return grade.value("Lab correction") === 1 }
                    onClicked: grade.choice("Lab correction", checked ? 1 : 0)
                }
                RowLayout {
                    Button { objectName: "newRoll"; text: "New roll"; onClicked: grade.choice("Roll", (grade.value("Roll") + 1) % 1000000) }
                    Button { text: "Fresh film"; onClicked: grade.choice("Years", 0) }
                }
            }

            Module {
                name: "Diffuse"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Heading { text: "DIFFUSION FILTER" }
                ControlRow { name: "Filter" }
                Group { group: "diffusion"; Rows { model: ["Strength", "Filter warmth"] } }
                Info { text: { grade.revision; return grade.info("filter") } }
            }

            Module {
                name: "Prints"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Heading { text: "OUTPUT" }
                ControlRow { name: "Output" }
                Info { text: { grade.revision; return grade.info("output") } }
                Group {
                    group: "cinema"
                    Heading { text: "PRINT STOCK" }
                    Rows { model: ["Paper", "Print exposure", "Print contrast"] }
                }
                Group {
                    group: "darkroom"
                    Rows { model: ["Grade", "Paper warmth"] }
                    Heading { text: "SHADOW TONER" }
                    Rows { model: ["Shadow toner", "Shadows tone"] }
                    Heading { text: "HIGHLIGHT TONER" }
                    Rows { model: ["Highlight toner", "Highlights tone"] }
                }
                Group {
                    group: "scan"
                    Heading { text: "SCANNER" }
                    Rows { model: ["White point", "Black point", "Sharpen"] }
                }
            }

            Module {
                name: "Light"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Group {
                    group: "raw"
                    Heading { text: "RAW DEVELOP" }
                    Rows { model: grade.names("RAW") }
                }
                Heading { text: "LIGHT" }
                Rows { model: grade.names("Light") }
                Heading { text: "TONE CURVE" }
                CurveEditor {}
            }

            Module {
                name: "Color"
                title: "Colour"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Heading { text: "COLOUR" }
                Rows { model: grade.names("Colour", "Color") }
                HslMixer {}
                Heading { text: "COLOUR MANAGEMENT" }
                Rows { model: grade.names("Colour", "") }
            }

            Module {
                name: "Texture"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Heading { text: "EMULSION" }
                ControlRow { name: "Physical" }
                Heading { text: "EMULSION WIDTH" }
                ControlRow { name: "Gauge" }
                Rows { model: grade.names("Emulsion") }
                Heading { text: "MOTION" }
                Rows { model: grade.names("Motion") }
                Heading { text: "FRAME" }
                Rows { model: grade.names("Frames") }
                Group {
                    group: "frameHint"
                    Info { text: "Framing crops around the center. Export dimensions stay the same." }
                }
            }

            Module {
                name: "Optics"
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Heading { text: "OPTICS" }
                Rows { model: grade.names("Optics") }
                Heading { text: "HALATION" }
                Rows { model: grade.names("Halo") }
                Heading { text: "STRAY LIGHT" }
                Rows { model: grade.names("Stray") }
            }
            Item { implicitHeight: 12; Layout.row: 20 }
        }
    }

    FileDialog {
        id: lutPicker
        title: "Choose a 3D LUT or Hald image"
        nameFilters: ["3D LUTs (*.cube *.CUBE *.png *.PNG *.tif *.TIF *.tiff *.TIFF *.lstock)", "Lumen stock (*.lstock)",
                      "Cube (*.cube *.CUBE)", "Hald images (*.png *.PNG *.tif *.TIF *.tiff *.TIFF)"]
        onAccepted: profileDialog.openFor(decodeURIComponent(selectedFile.toString().replace(/^file:\/\//, "")))
    }
    ProfileDialog { id: profileDialog; parent: Overlay.overlay }
    Connections {
        target: grade
        function onMessage(text) { message.text = text }
    }
}
