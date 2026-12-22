import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick3D
import Lumen

// Microscope workspace: click the frame to pick a region; the crystal engine renders it with the
// frame seed and full-image coordinates. 2D modes show rendered samples; Crystals and Cross-section
// show the listed crystals of a small sub-volume as idealised shapes (illustrative geometry).
Rectangle {
    id: root
    color: Theme.window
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

    // Zoom is relative to Fit. Storing the focus in image coordinates keeps the selected
    // detail in place across resizes. Only an explicit pick requests new crystal samples.
    component ZoomPane: Item {
        id: pane
        clip: true
        property bool picking: false
        property bool orbit: false
        property real sourceWidth: width
        property real sourceHeight: height
        property real zoom: 1
        property real focusX: .5
        property real focusY: .5
        property real pitch: -30
        property real yaw: 35
        readonly property real ratio: zoom * Math.min(width / Math.max(1, sourceWidth), height / Math.max(1, sourceHeight))
        readonly property real drawWidth: sourceWidth * ratio
        readonly property real drawHeight: sourceHeight * ratio
        readonly property real offsetX: width / 2 - bounded(focusX, width, drawWidth) * drawWidth
        readonly property real offsetY: height / 2 - bounded(focusY, height, drawHeight) * drawHeight
        signal picked(real u, real v)

        function bounded(value, viewport, size) {
            if (size <= viewport) return .5
            const edge = viewport / (2 * size)
            return Math.max(edge, Math.min(1 - edge, value))
        }
        function fit() {
            zoom = 1
            focusX = focusY = .5
            pitch = -30
            yaw = 35
        }
        function zoomAt(factor, px, py) {
            if (drawWidth <= 0 || drawHeight <= 0) return
            const u = (px - offsetX) / drawWidth, v = (py - offsetY) / drawHeight
            zoom = Math.max(1, Math.min(32, zoom * factor))
            focusX = bounded(u + (width / 2 - px) / drawWidth, width, drawWidth)
            focusY = bounded(v + (height / 2 - py) / drawHeight, height, drawHeight)
        }
        function pan(dx, dy) {
            if (drawWidth <= 0 || drawHeight <= 0) return
            focusX = bounded((width / 2 - offsetX - dx) / drawWidth, width, drawWidth)
            focusY = bounded((height / 2 - offsetY - dy) / drawHeight, height, drawHeight)
        }
        function selectAt(px, py) {
            if (!picking || drawWidth <= 0 || drawHeight <= 0) return
            const u = (px - offsetX) / drawWidth, v = (py - offsetY) / drawHeight
            if (u >= 0 && v >= 0 && u <= 1 && v <= 1) picked(u, v)
        }
        MouseArea {
            id: gestures
            objectName: pane.picking ? "framePicker" : pane.objectName + "Gestures"
            anchors.fill: parent
            z: 2
            acceptedButtons: Qt.LeftButton | Qt.MiddleButton
            cursorShape: dragging ? Qt.ClosedHandCursor : pane.picking ? Qt.CrossCursor
                       : pane.orbit || pane.zoom > 1 ? Qt.OpenHandCursor : Qt.ArrowCursor
            property bool dragging: false
            property bool rotating: false
            property point last
            onPressed: m => {
                dragging = false
                rotating = pane.orbit && m.button === Qt.LeftButton && !(m.modifiers & Qt.ControlModifier)
                last = Qt.point(m.x, m.y)
            }
            onPositionChanged: m => {
                if (!pressed) return
                const dx = m.x - last.x, dy = m.y - last.y
                if (!dragging && Math.hypot(dx, dy) < Qt.styleHints.startDragDistance) return
                dragging = true
                if (rotating) {
                    pane.pitch = Math.max(-90, Math.min(90, pane.pitch - dy * .4))
                    pane.yaw -= dx * .4
                } else pane.pan(dx, dy)
                last = Qt.point(m.x, m.y)
            }
            onReleased: m => {
                if (!dragging && m.button === Qt.LeftButton) pane.selectAt(m.x, m.y)
                dragging = false
            }
            onCanceled: dragging = false
            onDoubleClicked: m => {
                if (!pane.picking) {
                    if (pane.zoom === 1) pane.zoomAt(2, m.x, m.y)
                    else pane.fit()
                }
            }
            onWheel: w => {
                const steps = w.angleDelta.y ? w.angleDelta.y / 360 : w.pixelDelta.y / 240
                pane.zoomAt(Math.pow(2, steps), w.x, w.y)
                w.accepted = true
            }
        }
        PinchHandler {
            target: null
            onScaleChanged: delta => pane.zoomAt(delta, centroid.position.x, centroid.position.y)
            onTranslationChanged: delta => pane.pan(delta.x, delta.y)
        }
    }

    component ZoomBar: RowLayout {
        id: bar
        required property ZoomPane pane
        required property string name
        Layout.fillWidth: true
        spacing: 4
        PanelButton {
            objectName: bar.name + "Fit"
            text: "Fit"
            Accessible.name: "Fit " + bar.name
            Layout.preferredWidth: 50
            onClicked: bar.pane.fit()
        }
        PanelButton {
            objectName: bar.name + "Out"
            text: "−"
            Accessible.name: "Zoom out " + bar.name
            Layout.preferredWidth: 40
            enabled: bar.pane.zoom > 1
            onClicked: bar.pane.zoomAt(.5, bar.pane.width / 2, bar.pane.height / 2)
        }
        Caption {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: Number(bar.pane.zoom.toFixed(2)) + "×"
            font.family: Theme.mono
        }
        PanelButton {
            objectName: bar.name + "In"
            text: "+"
            Accessible.name: "Zoom in " + bar.name
            Layout.preferredWidth: 40
            enabled: bar.pane.zoom < 32
            onClicked: bar.pane.zoomAt(2, bar.pane.width / 2, bar.pane.height / 2)
        }
    }

    // A video seek refreshes the same source. Reset only for different media.
    property string currentSource: backend.source
    onCurrentSourceChanged: {
        framePane.fit()
        detailPane.fit()
        crystalPane.fit()
    }
    onViewChanged: crystalPane.fit()

    RowLayout {
        anchors.fill: parent
        anchors.margins: 8
        spacing: 8

        // Full frame: click picks the region, the salmon box locates it.
        ColumnLayout {
            Layout.preferredWidth: 280
            Layout.maximumWidth: 280
            Layout.fillWidth: false
            Layout.fillHeight: true
            Caption { text: "Frame · click to inspect · drag to pan" }
            ZoomPane {
                id: framePane
                objectName: "framePane"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(300, 280 * sourceHeight / Math.max(1, sourceWidth))
                sourceWidth: backend.fullWidth
                sourceHeight: backend.fullHeight
                picking: true
                onPicked: (u, v) => backend.pick(u, v)
                Image {
                    id: frame
                    objectName: "microscopeFrame"
                    x: framePane.offsetX
                    y: framePane.offsetY
                    width: framePane.drawWidth
                    height: framePane.drawHeight
                    smooth: framePane.ratio < 1
                    source: backend.frameUrl
                    cache: false
                }
                Rectangle {
                    objectName: "locator"
                    x: frame.x + (backend.region.x + backend.region.width / 2) * framePane.ratio - width / 2
                    y: frame.y + (backend.region.y + backend.region.height / 2) * framePane.ratio - height / 2
                    width: Math.max(4, backend.region.width * framePane.ratio) + 4
                    height: Math.max(4, backend.region.height * framePane.ratio) + 4
                    color: "transparent"
                    border.color: Theme.secondary
                    border.width: 2
                    visible: backend.region.width > 0
                }
            }
            ZoomBar { name: "frame"; pane: framePane }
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
            ZoomPane {
                id: detailPane
                objectName: "detailPane"
                anchors.fill: parent
                anchors.margins: 8
                visible: !backend.threeD
                sourceWidth: Math.max(0, sample.sourceSize.width)
                sourceHeight: Math.max(0, sample.sourceSize.height)
                Image {
                    id: sample
                    objectName: "microscopeImage"
                    x: detailPane.offsetX
                    y: detailPane.offsetY
                    width: detailPane.drawWidth
                    height: detailPane.drawHeight
                    smooth: false
                    cache: false
                    source: backend.imageUrl
                }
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
                                     : root.view === "Side" ? Qt.vector3d(0, 0, 0)
                                     : Qt.vector3d(crystalPane.pitch, crystalPane.yaw, 0)
                        // Narrow the field of view rather than flying through the front crystals.
                        PerspectiveCamera {
                            z: Math.max(150, 1.6 * view3d.box.length() * Math.max(1, view3d.height / Math.max(1, view3d.width)))
                            readonly property real tangent: Math.tan(Math.PI / 6) / crystalPane.zoom
                            readonly property real units: 2 * z * tangent / Math.max(1, view3d.height)
                            fieldOfView: 360 / Math.PI * Math.atan(tangent)
                            x: ((crystalPane.width - crystalPane.drawWidth) / 2 - crystalPane.offsetX) * units
                            y: (crystalPane.offsetY - (crystalPane.height - crystalPane.drawHeight) / 2) * units
                        }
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
            ZoomPane {
                id: crystalPane
                objectName: "crystalPane"
                anchors.fill: parent
                visible: backend.threeD
                orbit: root.view === "Orbit"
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
                id: scaleBar
                objectName: "scaleBar"
                anchors { left: parent.left; bottom: parent.bottom; margins: 16 }
                spacing: 4
                // Choose a 1, 2, 5 × 10^n length that stays readable even at maximum zoom.
                readonly property real pixelsPerUm: backend.umPerPixel > 0 ? detailPane.ratio / backend.umPerPixel : 0
                readonly property real lengthUm: {
                    if (pixelsPerUm <= 0) return 0
                    const target = Math.min(backend.scaleBarUm, detailPane.width / (4 * pixelsPerUm))
                    if (target <= 0) return 0
                    const unit = Math.pow(10, Math.floor(Math.log10(target)))
                    return Number(((target >= 5 * unit ? 5 : target >= 2 * unit ? 2 : 1) * unit).toPrecision(3))
                }
                Rectangle {
                    objectName: "micronBar"
                    visible: !backend.threeD && sample.status === Image.Ready
                    width: scaleBar.lengthUm * scaleBar.pixelsPerUm
                    height: 3
                    color: Theme.secondary
                }
                Label {
                    color: Theme.canvasText
                    background: Rectangle { color: Qt.alpha(Theme.canvas, .88) }
                    padding: 4
                    font.family: Theme.mono
                    font.pixelSize: 12
                    text: backend.threeD ? (backend.boxSize.x >= 20 ? "10 µm" : "2 µm") + "   box " + backend.boxSize.x.toFixed(0) + " × "
                                           + backend.boxSize.y.toFixed(0) + " × " + backend.boxSize.z.toFixed(0) + " µm"
                                         : scaleBar.lengthUm + " µm   ·   " + backend.magnification + "× sample  ("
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
            Caption { text: "Sample magnification" }
            ComboBox {
                objectName: "magnification"
                Accessible.name: "Magnification"
                Layout.fillWidth: true
                model: backend.magnifications.map(m => m + "×")
                currentIndex: backend.magnifications.indexOf(backend.magnification)
                onActivated: i => backend.magnification = backend.magnifications[i]
            }
            Caption { text: "Display zoom · scroll or pinch" }
            ZoomBar { name: "detail"; pane: backend.threeD ? crystalPane : detailPane }
            Caption {
                text: crystalPane.visible && crystalPane.orbit ? "Drag to rotate · Ctrl-drag to pan" : "Drag to pan · double-click to toggle"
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
                        // Share the column: a button's default 100 px each pushed the panel past the window edge.
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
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
