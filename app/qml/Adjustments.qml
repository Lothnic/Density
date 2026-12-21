import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Lumen

// Right sidebar of Develop and Film Lab (1.0 panel.build): one module per Film Lab module, rows from
// core/controls.inc. Each module shows its few most-used controls; the rest sit under "More". One
// module is open at a time (Alt-click a header to keep others open). Film Lab shows Stock, Expired,
// Diffuse and Prints; Develop shows Light, Color, Texture and Optics.
Rectangle {
    id: root
    property string title: "Develop"
    property var modules: ["Light", "Color", "Texture", "Optics"]  // shown in this order
    // The grid row of a module: its place in `modules`; hidden ones after, out of the way.
    function row(name) {
        const i = modules.indexOf(name)
        return i < 0 ? 10 + ["Stock", "Expired", "Diffuse", "Prints", "Light", "Color", "Texture", "Optics"].indexOf(name) : i + 1
    }
    // Accordion: opening one closes the others unless Alt is held.
    function toggle(module, keepOthers) {
        if (keepOthers) { module.open = !module.open; return }
        const opening = !module.open
        for (const m of [stock, expired, diffuse, prints, light, colour, texture, optics]) m.open = false
        module.open = opening
    }
    // A panel's rows minus the essentials shown above "More".
    function rest(names, essentials) { return names.filter(n => !essentials.includes(n)) }

    color: Theme.panel

    component Heading: Label { color: Theme.faint; font.pixelSize: 10; font.weight: Font.Medium; font.letterSpacing: 1; font.capitalization: Font.AllUppercase; Layout.topMargin: 8 }
    component Info: Label { color: Theme.faint; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true }
    component Rows: Repeater {
        ControlRow { required property string modelData; name: modelData }
    }
    component Group: ColumnLayout {
        property string group
        visible: { grade.revision; return grade.shown("group:" + group) }
        spacing: 6
        Layout.fillWidth: true
    }
    component FlatButton: PanelButton {
        focusPolicy: Qt.TabFocus
        implicitHeight: 30
        font.pixelSize: 12
    }

    ScrollView {
        anchors.fill: parent
        contentWidth: availableWidth
        GridLayout {
            width: root.width - 16
            x: 8
            columns: 1
            rowSpacing: 0

            RowLayout {
                Layout.row: 0
                Layout.fillWidth: true
                Layout.topMargin: 12
                Layout.bottomMargin: 8
                Layout.leftMargin: 8
                Label { objectName: "panelTitle"; text: root.title; color: Theme.text; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold; Layout.fillWidth: true }
                FlatButton {
                    objectName: "resetAll"
                    text: "Reset all"
                    onClicked: grade.preset("Clean")
                    ToolTip.visible: hovered
                    ToolTip.text: "Return every setting to its default (undo brings it back)"
                }
            }

            Module {
                id: stock
                name: "Stock"
                title: "Film stock"
                hint: { grade.revision; return grade.info("summary") }
                open: root.modules[0] === name
                onToggled: keep => root.toggle(stock, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                ControlRow { name: "Renderer" }
                Group {
                    group: "tube"
                    Rows { model: ["Tube EV", "Traps", "Beam", "Fatigue"] }
                    Info { text: "Play a clip to build charge. Traps extend trails, Beam sets discharge, Fatigue changes the response after overload. Seeking clears the history." }
                }
                Group {
                    group: "filmcontrols"
                    PixelCombo {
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
                                Label { id: label; visible: !modelData.separator; text: parent.parent.text; color: parent.parent.enabled ? Theme.text : Theme.faint }
                            }
                        }
                    }
                    ControlRow { name: "Mix" }
                    Info {
                        objectName: "stockInfo"
                        text: { grade.revision; return grade.info("stock") }
                        ToolTip.visible: hover.hovered && ToolTip.text
                        ToolTip.text: { grade.revision; return [grade.info("stockSource"), grade.info("summary")].filter(t => t).join("\n\n") }
                        HoverHandler { id: hover }
                    }
                    Info { objectName: "message"; id: message; color: Theme.warning; visible: text.length > 0 }
                }
                more: [
                    Group {
                        group: "filmcontrols"
                        Group {
                            group: "gold"
                            Heading { text: "Negative and scan" }
                            Rows { model: ["Illuminant", "Dev time", "Dev temp", "Push pull", "Discrete sites"] }
                            Info {
                                text: {
                                    grade.revision
                                    return grade.value("Discrete sites") === 2
                                        ? "Experimental crystal statistics · CPU. Set Grain above zero in Texture. Gauge and development set the cloud size."
                                        : "Simulated lighting and development. Start at 6500 K, 100% and 38 °C. Use Direct output to inspect the scan."
                                }
                            }
                        }
                        Group {
                            group: "instant"
                            Heading { text: "Colour transform" }
                            ControlRow { name: "Camera" }
                            FlatButton {
                                text: "Colour only"
                                onClicked: grade.isolate()
                                ToolTip.visible: hovered
                                ToolTip.text: "Keep the film's colour table and reset the rest of the edit"
                            }
                        }
                        FlatButton { objectName: "addProfile"; text: "Add film profile…"; onClicked: lutPicker.open() }
                    }
                ]
            }

            Module {
                id: expired
                name: "Expired"
                title: "Expired film"
                open: root.modules[0] === name
                onToggled: keep => root.toggle(expired, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Label { text: { grade.revision; return grade.info("age") } color: Theme.muted; font.pixelSize: 12 }
                PixelBox {  // 1.0 AgePad: left to right ages the roll, upward raises all three damage controls
                    id: agePad
                    objectName: "agePad"
                    implicitHeight: 56
                    Layout.fillWidth: true
                    color: Theme.raised
                    border: Theme.line
                    Accessible.name: "Age and damage"
                    // Aged half dithered: the roll fades toward the right.
                    PixelDither { x: parent.width / 2; y: Theme.px; width: parent.width / 2 - Theme.px; height: parent.height - 2 * Theme.px; color: Theme.hover }
                    readonly property real ax: { grade.revision; return width * grade.value("Years") / 50 }
                    readonly property real ay: { grade.revision; return height - height * (grade.value("Texture") + grade.value("Mottle") + grade.value("Edge Fog")) / 60 }
                    Label { text: "Damage ↑"; color: Theme.faint; font.pixelSize: 10; x: 8; y: 5 }
                    Label { text: "Years →"; color: Theme.faint; font.pixelSize: 10; anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 6 }
                    Rectangle { x: Math.round(agePad.ax); width: Theme.px / 2; height: parent.height; color: Theme.line }
                    Rectangle { y: Math.round(agePad.ay); height: Theme.px / 2; width: parent.width; color: Theme.line }
                    PixelBox { x: Math.round(agePad.ax) - 6; y: Math.round(agePad.ay) - 6; width: 12; height: 12; color: Theme.accent; border: Theme.text; shadow: 1 }
                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.CrossCursor
                        function move(mouse, record) {
                            grade.agePad(Math.round(50 * Math.max(0, Math.min(width, mouse.x)) / width),
                                         Math.round(20 * (height - Math.max(0, Math.min(height, mouse.y))) / height), record)
                        }
                        onPressed: (mouse) => move(mouse, true)
                        onPositionChanged: (mouse) => move(mouse, false)
                    }
                }
                ControlRow { name: "Years" }
                more: [
                    ControlRow { name: "Storage" },
                    ControlRow { name: "Character" },
                    Rows { model: ["Texture", "Mottle", "Edge Fog"] },
                    PanelCheck {
                        objectName: "labCorrection"
                        text: { grade.revision; return grade.info("correction") }
                        checked: { grade.revision; return grade.value("Lab correction") === 1 }
                        onClicked: grade.choice("Lab correction", checked ? 1 : 0)
                    },
                    RowLayout {
                        FlatButton { objectName: "newRoll"; text: "New roll"; onClicked: grade.choice("Roll", (grade.value("Roll") + 1) % 1000000) }
                        FlatButton { text: "Fresh film"; onClicked: grade.choice("Years", 0) }
                    }
                ]
            }

            Module {
                id: diffuse
                name: "Diffuse"
                title: "Diffusion"
                open: root.modules[0] === name
                onToggled: keep => root.toggle(diffuse, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                ControlRow { name: "Filter" }
                Group { group: "diffusion"; ControlRow { name: "Strength" } }
                more: [
                    Group { group: "diffusion"; ControlRow { name: "Filter warmth" } },
                    Info { text: { grade.revision; return grade.info("filter") } }
                ]
            }

            Module {
                id: prints
                name: "Prints"
                title: "Print and scan"
                open: root.modules[0] === name
                onToggled: keep => root.toggle(prints, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                ControlRow { name: "Output" }
                Info { text: { grade.revision; return grade.info("output") } }
                Group { group: "cinema"; Rows { model: ["Paper", "Print exposure", "Print contrast"] } }
                Group { group: "darkroom"; Rows { model: ["Grade", "Paper warmth"] } }
                Group { group: "scan"; Rows { model: ["White point", "Black point"] } }
                more: [
                    Group {
                        group: "darkroom"
                        Heading { text: "Shadow toner" }
                        Rows { model: ["Shadow toner", "Shadows tone"] }
                        Heading { text: "Highlight toner" }
                        Rows { model: ["Highlight toner", "Highlights tone"] }
                    },
                    Group { group: "scan"; ControlRow { name: "Sharpen" } }
                ]
            }

            Module {
                id: light
                name: "Light"
                open: root.modules[0] === name
                onToggled: keep => root.toggle(light, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Group {
                    group: "raw"
                    Heading { text: "RAW develop" }
                    Rows { model: grade.names("RAW") }
                    Heading { text: "Light" }
                }
                Rows { model: ["Exposure", "Contrast", "Highlights", "Shadows"] }
                more: [
                    Rows { model: root.rest(grade.names("Light"), ["Exposure", "Contrast", "Highlights", "Shadows"]) },
                    Heading { text: "Tone curve" },
                    CurveEditor {}
                ]
            }

            Module {
                id: colour
                name: "Color"
                title: "Colour"
                open: root.modules[0] === name
                onToggled: keep => root.toggle(colour, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Rows { model: ["Warmth", "Tint", "Saturation", "Vibrance"] }
                more: [
                    Rows { model: root.rest(grade.names("Colour", "Color"), ["Warmth", "Tint", "Saturation", "Vibrance"]) },
                    Heading { text: "Colour mixer" },
                    HslMixer {},
                    Heading { text: "Colour management" },
                    Rows { model: grade.names("Colour", "") }
                ]
            }

            Module {
                id: texture
                name: "Texture"
                hint: "Grain, film width, motion and frames"
                open: root.modules[0] === name
                onToggled: keep => root.toggle(texture, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                ControlRow { name: "Physical" }
                Rows { model: ["Grain", "Size"] }
                more: [
                    Rows { model: root.rest(grade.names("Emulsion"), ["Grain", "Size"]) },
                    Heading { text: "Film width" },
                    ControlRow { name: "Gauge" },
                    Heading { text: "Motion" },
                    Rows { model: grade.names("Motion") },
                    Heading { text: "Frame" },
                    Rows { model: grade.names("Frames") },
                    Group {
                        group: "frameHint"
                        Info { text: "Framing crops around the center. Export dimensions stay the same." }
                    }
                ]
            }

            Module {
                id: optics
                name: "Optics"
                hint: "Lens, halation and stray light"
                open: root.modules[0] === name
                onToggled: keep => root.toggle(optics, keep)
                visible: root.modules.includes(name)
                Layout.row: root.row(name)
                Rows { model: ["Halation", "Bloom", "Vignette"] }
                more: [
                    Rows { model: root.rest(grade.names("Optics"), ["Halation", "Bloom", "Vignette"]) },
                    Heading { text: "Halation detail" },
                    Rows { model: grade.names("Halo") },
                    Heading { text: "Stray light" },
                    Rows { model: grade.names("Stray") }
                ]
            }
            Item { implicitHeight: 16; Layout.row: 20 }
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
