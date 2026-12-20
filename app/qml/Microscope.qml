import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick3D
import QtQuick3D.Helpers
import Lumen

// Microscope workspace: click the frame to pick a region; the crystal engine renders it with the
// frame seed and full-image coordinates. 2D modes show rendered samples; Crystals and Cross-section
// show the listed crystals of a small sub-volume as idealised shapes (illustrative geometry).
Rectangle {
    id: root
    color: Theme.canvas
    property string view: "Orbit"  // 3D camera: Orbit, Top, Side
    readonly property var backend: MicroscopeBackend

    // Covers the viewer underneath: its controls and pan/zoom take no clicks or wheel through this.
    MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }

    function start() {
        backend.active = visible  // hidden: grade edits do not start renders
        if (visible && backend.imageUrl === "" && !backend.busy) backend.pick(.5, .5)
    }
    onVisibleChanged: start()
    Component.onCompleted: start()

    component Caption: Label { color: Theme.muted; font.pixelSize: 12 }

    RowLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8

        // Full frame: click picks the region, the amber box locates it.
        ColumnLayout {
            Layout.preferredWidth: 280
            Layout.maximumWidth: 280
            Layout.fillWidth: false
            Layout.fillHeight: true
            Caption { text: "Frame · click to inspect" }
            Item {
                Layout.fillWidth: true
                Layout.preferredHeight: frame.paintedHeight > 0 ? frame.paintedHeight : 190
                Image {
                    id: frame
                    objectName: "microscopeFrame"
                    anchors.fill: parent
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    source: backend.frameUrl
                    cache: false
                }
                Rectangle {
                    objectName: "locator"
                    readonly property real k: frame.paintedWidth / Math.max(1, backend.fullWidth)
                    x: (frame.width - frame.paintedWidth) / 2 + backend.region.x * k - 2
                    y: (frame.height - frame.paintedHeight) / 2 + backend.region.y * k - 2
                    width: Math.max(4, backend.region.width * k) + 4
                    height: Math.max(4, backend.region.height * k) + 4
                    color: "transparent"
                    border.color: Theme.accent
                    border.width: 2
                    visible: backend.region.width > 0
                }
                MouseArea {
                    objectName: "framePicker"
                    anchors.fill: parent
                    cursorShape: Qt.CrossCursor
                    onClicked: mouse => {
                        const ox = (frame.width - frame.paintedWidth) / 2, oy = (frame.height - frame.paintedHeight) / 2
                        backend.pick((mouse.x - ox) / frame.paintedWidth, (mouse.y - oy) / frame.paintedHeight)
                    }
                }
            }
            Caption {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: backend.info
                font.family: Theme.mono
            }
            Item { Layout.fillHeight: true }
        }

        // Inspection view.
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Theme.canvas
            Image {
                id: sample
                objectName: "microscopeImage"
                anchors.fill: parent
                anchors.margins: 8
                visible: !backend.threeD
                fillMode: Image.PreserveAspectFit
                smooth: false
                cache: false
                source: backend.imageUrl
            }
            Loader {
                id: scene
                objectName: "microscope3d"
                anchors.fill: parent
                active: backend.threeD
                sourceComponent: View3D {
                    id: view3d
                    environment: SceneEnvironment { backgroundMode: SceneEnvironment.Color; clearColor: Theme.canvas }
                    readonly property vector3d box: backend.boxSize.times(10)
                    Node {
                        id: origin
                        eulerRotation: root.view === "Top" ? Qt.vector3d(-90, 0, 0)
                                     : root.view === "Side" ? Qt.vector3d(0, 0, 0) : Qt.vector3d(-30, 35, 0)
                        PerspectiveCamera { id: camera; z: Math.max(150, 1.6 * view3d.box.length()) }
                    }
                    OrbitCameraController {
                        origin: origin
                        camera: camera
                        enabled: root.view === "Orbit"
                    }
                    DirectionalLight { eulerRotation: Qt.vector3d(-50, 30, 0); ambientColor: Qt.rgba(.35, .35, .35, 1) }
                    Model {
                        source: "#Cube"
                        instancing: CrystalInstances { backend: MicroscopeBackend }
                        materials: PrincipledMaterial { baseColor: "white"; roughness: .5; alphaMode: PrincipledMaterial.Blend }
                    }
                    Model {  // scale bar along the front bottom edge
                        source: "#Cube"
                        readonly property real len: backend.boxSize.x >= 20 ? 100 : 20
                        position: Qt.vector3d(-view3d.box.x / 2 + len / 2, -view3d.box.z / 2 - 4, view3d.box.y / 2 + 4)
                        scale: Qt.vector3d(len / 100, .02, .02)
                        materials: PrincipledMaterial { baseColor: Theme.accent; lighting: PrincipledMaterial.NoLighting }
                    }
                }
            }
            // Badge: what the view shows, rendered sample or illustrative geometry.
            Label {
                objectName: "sampleKind"
                anchors { left: parent.left; top: parent.top; margins: 12 }
                text: backend.sampleKind
                color: backend.threeD ? Theme.accent : Theme.text
                font.pixelSize: 12
                width: Math.min(implicitWidth, parent.width - 24)  // stays inside the view
                wrapMode: Text.Wrap
                background: Rectangle { color: Qt.alpha(Theme.window, 0.85); radius: 4 }
                padding: 4
            }
            // um scale bar (2D: bar over the painted image; 3D: the amber bar in the scene).
            Column {
                objectName: "scaleBar"
                anchors { left: parent.left; bottom: parent.bottom; margins: 16 }
                spacing: 4
                Rectangle {
                    visible: !backend.threeD && sample.status === Image.Ready
                    width: backend.umPerPixel > 0 ? backend.scaleBarUm / backend.umPerPixel * sample.paintedWidth / Math.max(1, sample.sourceSize.width) : 0
                    height: 3
                    color: Theme.accent
                }
                Label {
                    color: Theme.text
                    font.family: Theme.mono
                    font.pixelSize: 12
                    text: backend.threeD ? (backend.boxSize.x >= 20 ? "10 µm" : "2 µm") + "   box " + backend.boxSize.x.toFixed(0) + " × "
                                           + backend.boxSize.y.toFixed(0) + " × " + backend.boxSize.z.toFixed(0) + " µm"
                                         : backend.scaleBarUm + " µm   ·   " + backend.magnification + "×  ("
                                           + backend.umPerPixel.toFixed(3) + " µm/px)"
                }
            }
            BusyIndicator { anchors.centerIn: parent; running: backend.busy; visible: running }
            Label {
                anchors.centerIn: parent
                visible: backend.error !== ""
                text: backend.error
                color: Theme.accent
            }
        }

        // Controls.
        ColumnLayout {
            Layout.preferredWidth: 220
            Layout.maximumWidth: 220
            Layout.fillWidth: false
            Layout.fillHeight: true
            spacing: 6
            Caption { text: "Mode" }
            ComboBox {
                objectName: "mode"
                Accessible.name: "Mode"
                Layout.fillWidth: true
                model: backend.modes
                currentIndex: backend.modes.indexOf(backend.mode)
                onActivated: i => backend.mode = backend.modes[i]
            }
            Caption { text: "Magnification" }
            ComboBox {
                objectName: "magnification"
                Accessible.name: "Magnification"
                Layout.fillWidth: true
                model: backend.magnifications.map(m => m + "×")
                currentIndex: backend.magnifications.indexOf(backend.magnification)
                onActivated: i => backend.magnification = backend.magnifications[i]
            }
            Caption { text: "Layer" }
            ComboBox {
                objectName: "layer"
                Accessible.name: "Layer"
                Layout.fillWidth: true
                model: ["All layers"].concat(backend.layerNames)
                // Only these modes isolate a layer; the others render every layer.
                enabled: ["Crystals", "Cross-section", "Dye clouds", "Density", "Developed"].includes(backend.mode)
                currentIndex: backend.layer + 1
                // The backend may refuse (Density/Developed show one layer): re-bind to what it kept.
                onActivated: i => { backend.layer = i - 1; currentIndex = Qt.binding(() => backend.layer + 1) }
            }
            Switch {
                objectName: "positive"
                palette.dark: Theme.fill
                text: "Positive"
                visible: backend.mode === "Negative"
                checked: backend.positive
                onToggled: backend.positive = checked
            }
            Switch {
                objectName: "developed"
                palette.dark: Theme.fill
                text: checked ? "After development" : "Before development"
                visible: backend.threeD
                checked: backend.developed
                onToggled: backend.developed = checked
            }
            Caption { text: "View"; visible: backend.threeD }
            ButtonGroup { id: viewGroup }  // exclusive: clicking the active view keeps it checked
            RowLayout {
                visible: backend.threeD
                Repeater {
                    model: ["Orbit", "Top", "Side"]
                    Button {
                        required property string modelData
                        objectName: "view" + modelData
                        text: modelData
                        checkable: true
                        ButtonGroup.group: viewGroup
                        checked: root.view === modelData
                        onClicked: root.view = modelData
                    }
                }
            }
            Caption {
                visible: backend.threeD
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: backend.instanceCount + " of " + backend.crystalTotal + " crystals shown (limit " + backend.crystalLimit + ")"
            }
            Item { Layout.fillHeight: true }
            Caption { text: backend.device; font.family: Theme.mono; Layout.fillWidth: true; elide: Text.ElideRight }
        }
    }
}
