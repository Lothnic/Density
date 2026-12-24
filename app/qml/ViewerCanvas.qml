import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window
import Lumen

// Central canvas: graded preview (image://viewer), zoom/pan, the zoom chip (fit, 100 %, grain
// inspector), split and original compare (set from the top bar), and the empty-state card until
// media is opened. State and maths live in the C++ `viewer`.
Rectangle {
    id: root
    color: Theme.canvas
    readonly property real toolbarWidth: chip.implicitWidth + 24  // the narrowest width the zoom chip fits
    // Other workspaces overlay this canvas. Their shortcuts and gestures must
    // never change the normal photo underneath them.
    readonly property bool interactive: !inspector.visible && (typeof desk === "undefined" ||
        (desk.hasMedia && (desk.workspace === 1 || desk.workspace === 2 ||
                           (desk.workspace === 3 && !transport.loaded))))
    function stepZoom(factor) { viewer.zoomBy(factor, area.width / 2, area.height / 2) }
    readonly property bool film: typeof developer !== "undefined"  // the app; some tests show the canvas alone
    readonly property bool narrow: area.width < chip.width + develop.width + 48
    signal openRequested()
    signal demoRequested()

    component CanvasButton: Button {
        id: tb
        focusPolicy: Qt.NoFocus  // Space and the arrows stay with the transport
        property string tip
        ToolTip.text: tip
        ToolTip.visible: hovered && tip !== ""
        ToolTip.delay: 450
        implicitHeight: 26
        font.pixelSize: 13
        leftPadding: 8
        rightPadding: 8
        contentItem: Label {
            text: tb.text
            color: tb.checked ? Theme.accentInk : tb.hovered ? Theme.text : Theme.muted
            font: tb.font
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: PixelBox { implicitWidth: 40; visible: tb.hovered || tb.checked; color: tb.checked ? Theme.accentSoft : Theme.hover; border: tb.checked ? Theme.accent : Theme.hover }
    }

    component SideLabel: Label {
        y: Math.max(0, viewer.imageRect.y) + 10
        color: Theme.text
        font.pixelSize: 12
        font.weight: Font.Medium
        padding: 5; leftPadding: 8; rightPadding: 8
        background: PixelBox { color: Theme.window }
    }

    Binding { target: viewer; property: "dpr"; value: Screen.devicePixelRatio }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Item {
            id: area
            objectName: "area"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            Binding { target: viewer; property: "viewport"; value: Qt.size(area.width, area.height) }
            readonly property real splitX: viewer.compare === 2 ? viewer.split * width : 0

            Image {  // original (input colour transform only): under the graded image in split mode
                objectName: "original"
                visible: viewer.compare !== 0
                x: viewer.imageRect.x; y: viewer.imageRect.y
                width: viewer.imageRect.width; height: viewer.imageRect.height
                source: viewer.generation > 0 ? "image://viewer/original/" + viewer.generation : ""
                cache: false
                smooth: viewer.zoom * viewer.dpr < 1
            }
            Item {
                x: area.splitX
                width: area.width - area.splitX
                height: area.height
                clip: true
                visible: viewer.compare !== 1
                Image {
                    objectName: "graded"
                    x: viewer.imageRect.x - area.splitX; y: viewer.imageRect.y
                    width: viewer.imageRect.width; height: viewer.imageRect.height
                    source: viewer.generation > 0 ? "image://viewer/graded/" + viewer.generation : ""
                    cache: false
                    smooth: viewer.zoom * viewer.dpr < 1
                }
            }
            // "Develop film": the negative fills in over the photo, tile by tile, and turns into the picture.
            Item {
                id: negative
                objectName: "negative"
                readonly property bool running: root.film && developer.running && !developer.exporting
                x: viewer.imageRect.x; y: viewer.imageRect.y
                width: viewer.imageRect.width; height: viewer.imageRect.height
                // Stays until the picture is on the canvas, then clears.
                opacity: running || (root.film && viewer.developed && viewer.busy) ? 1 : 0
                visible: opacity > 0
                Behavior on opacity { enabled: negative.opacity === 1 && viewer.developed; NumberAnimation { duration: 1100; easing.type: Easing.InOutQuad } }
                Image {
                    anchors.fill: parent
                    source: negative.visible ? "image://developer/negative/" + developer.generation : ""
                    cache: false
                    smooth: viewer.zoom * viewer.dpr < 1
                }
                Rectangle {  // the tile that just finished
                    objectName: "developedTile"
                    visible: negative.running && developer.progress > 0 && developer.progress < 1
                    x: developer.tile.x * parent.width; y: developer.tile.y * parent.height
                    width: Math.max(4, developer.tile.width * parent.width); height: Math.max(4, developer.tile.height * parent.height)
                    color: "transparent"
                    border { width: Theme.px; color: Theme.secondary }
                }
            }
            MouseArea {
                anchors.fill: parent
                objectName: "photoGestures"
                enabled: root.interactive
                acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                cursorShape: viewer.imageRect.width <= width && viewer.imageRect.height <= height
                             ? Qt.ArrowCursor : pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                property point last
                onPressed: (m) => last = Qt.point(m.x, m.y)
                onPositionChanged: (m) => { viewer.pan(m.x - last.x, m.y - last.y); last = Qt.point(m.x, m.y) }
                onDoubleClicked: (m) => {
                    if (!viewer.fit) viewer.fitView()
                    else viewer.zoomBy(viewer.zoom * viewer.dpr < 1 ? 1 / (viewer.zoom * viewer.dpr) : 2, m.x, m.y)
                }
                onWheel: (w) => {
                    const dy = w.angleDelta.y || w.pixelDelta.y * 2
                    if (dy) viewer.zoomBy(Math.pow(2, dy / 360), w.x, w.y)
                }
            }
            PinchHandler {
                enabled: root.interactive
                target: null
                onScaleChanged: delta => {
                    if (active) viewer.zoomBy(delta, centroid.position.x, centroid.position.y)
                }
                onTranslationChanged: delta => {
                    if (active) viewer.pan(delta.x, delta.y)
                }
            }
            Rectangle {  // split divider, over the photo only
                objectName: "divider"
                visible: viewer.compare === 2
                x: area.splitX - 1; width: 2
                y: Math.max(0, viewer.imageRect.y)
                height: Math.min(area.height, viewer.imageRect.y + viewer.imageRect.height) - y
                color: Theme.accent
                PixelBox {  // the grip
                    anchors.centerIn: parent
                    width: 20; height: 28
                    color: grip.containsMouse || grip.pressed ? Theme.hover : Theme.panel
                    border: Theme.accent
                    Row {
                        anchors.centerIn: parent
                        spacing: 2
                        Repeater { model: 2; Rectangle { width: 2; height: 10; color: Theme.text } }
                    }
                }
                MouseArea {
                    id: grip
                    anchors.fill: parent
                    anchors.margins: -10
                    hoverEnabled: true
                    cursorShape: Qt.SplitHCursor
                    onPositionChanged: (m) => { if (pressed) viewer.split = mapToItem(area, m.x, m.y).x / area.width }
                }
            }
            // Which side is which: on either side of the divider, or alone while the original shows.
            SideLabel {
                objectName: "beforeLabel"
                visible: viewer.compare === 1 || (viewer.compare === 2 && area.splitX > width + 24)
                x: viewer.compare === 1 ? Math.max(0, viewer.imageRect.x) + 12 : area.splitX - width - 12
                text: viewer.compare === 1 ? "Original" : "Before"
            }
            SideLabel {
                objectName: "afterLabel"
                visible: viewer.compare === 2 && area.width - area.splitX > width + 24
                x: area.splitX + 12
                text: "After"
            }
            Label {
                anchors.centerIn: parent
                visible: viewer.error !== "" || viewer.generation === 0
                text: viewer.error !== "" ? "Preview failed. Try another setting." : "Developing preview…"
                color: Theme.canvasText
                font.pixelSize: 13
            }
            Label {
                objectName: "previewQuality"
                anchors.left: chip.left
                anchors.bottom: chip.top
                anchors.bottomMargin: 6
                visible: !viewer.fit && !viewer.error && (viewer.busy || viewer.proxyPreview)
                text: viewer.busy ? "Rendering…" : "Preview resolution"
                color: Theme.text
                font.pixelSize: 12
                padding: 6
                background: PixelBox { color: Theme.window }
            }
            DevelopingCard {
                objectName: "developingCard"
                visible: negative.running
                // Below the tiles at first; above them once they come down to it.
                readonly property real low: chip.y - height - 12
                readonly property bool reached: negative.y + (developer.tile.y + developer.tile.height) * negative.height > low
                anchors.horizontalCenter: parent.horizontalCenter
                y: reached ? 12 : low
                width: Math.min(implicitWidth, area.width - 24)
                Behavior on y { enabled: negative.running && developer.progress > 0; NumberAnimation { duration: 350; easing.type: Easing.InOutQuad } }
            }
            // Develop the photo for real, whatever the film. Afterwards it says what is on the canvas.
            PanelButton {
                id: develop
                objectName: "developFilm"
                visible: root.film && developer.available && !developer.running && !viewer.developed
                anchors { right: parent.right; rightMargin: 12; bottom: root.narrow ? chip.top : parent.bottom; bottomMargin: 12 }
                text: (root.film && developer.otherFilm) ? "Develop on Harvest 200" : "Develop film"
                glyph: "clock"
                primary: true
                onClicked: developer.start()
                ToolTip.visible: hovered
                ToolTip.delay: 450
                ToolTip.text: (root.film && developer.otherFilm)
                    ? "Develops every crystal of the negative while you watch. Only Harvest 200 can do this, so the photo changes to it. Undo brings your film back."
                    : "Develops every crystal of the negative while you watch. The preview shows the average grain."
            }
            Label {
                objectName: "developedNote"
                visible: root.film && viewer.developed && !viewer.busy && !developer.running
                anchors { right: parent.right; rightMargin: 12; bottom: root.narrow ? chip.top : parent.bottom; bottomMargin: 12 }
                text: "Developed crystal by crystal"
                color: Theme.text
                font.pixelSize: 12
                padding: 8
                background: PixelBox { color: Theme.window; border: Theme.accent }
            }
            // Zoom and grain inspection, bottom left.
            PixelBox {
                id: chip
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 12
                implicitWidth: chipRow.implicitWidth + 12
                implicitHeight: 34
                width: implicitWidth
                height: implicitHeight
                color: Theme.window
                border: Theme.line
                shadow: 1
                MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }
                RowLayout {
                    id: chipRow
                    anchors.centerIn: parent
                    spacing: 2
                    CanvasButton {
                        objectName: "fit"; text: "Fit"; checked: viewer.fit
                        tip: "Fit photo to window  ·  Ctrl+0"
                        onClicked: viewer.fitView()
                    }
                    CanvasButton {
                        objectName: "actual"; text: "100%"
                        checked: !viewer.fit && Math.abs(viewer.zoom * viewer.dpr - 1) < 0.0001
                        tip: "Actual pixel size  ·  Ctrl+1"
                        onClicked: viewer.actualSize()
                    }
                    Rectangle { implicitWidth: Theme.px; implicitHeight: 16; color: Theme.line }
                    CanvasButton {
                        objectName: "zoomOut"; text: "−"; font.pixelSize: 18
                        Accessible.name: "Zoom out"
                        tip: "Zoom out  ·  Ctrl+−"
                        Layout.preferredWidth: 30
                        autoRepeat: true
                        onClicked: root.stepZoom(1 / Math.SQRT2)
                    }
                    Label {
                        objectName: "zoomLabel"
                        text: Math.round(viewer.zoom * viewer.dpr * 100) + "%"
                        color: Theme.text; font.pixelSize: 13
                        Layout.preferredWidth: 50
                        horizontalAlignment: Text.AlignHCenter
                    }
                    CanvasButton {
                        objectName: "zoomIn"; text: "+"; font.pixelSize: 18
                        Accessible.name: "Zoom in"
                        tip: "Zoom in  ·  Ctrl++"
                        Layout.preferredWidth: 30
                        autoRepeat: true
                        onClicked: root.stepZoom(Math.SQRT2)
                    }
                    Rectangle { implicitWidth: Theme.px; implicitHeight: 16; color: Theme.line }
                    CanvasButton { objectName: "inspect"; text: "Inspect grain"; onClicked: { viewer.inspectGrain(); inspector.open() } }
                }
            }
            // Nothing opened yet: the demo chart shows, with a way in.
            PixelBox {
                objectName: "emptyState"
                visible: typeof desk !== "undefined" && !desk.hasMedia && (desk.workspace === 1 || desk.workspace === 2)
                anchors.centerIn: parent
                width: emptyColumn.implicitWidth + 56
                height: emptyColumn.implicitHeight + 72
                color: Theme.panel
                border: Theme.line
                shadow: 3
                MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons; onWheel: w => w.accepted = true }
                // A dithered title band across the top of the card.
                PixelDither { x: 2 * Theme.px; y: 2 * Theme.px; width: parent.width - 4 * Theme.px; height: 20; color: Theme.dither }
                ColumnLayout {
                    id: emptyColumn
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 24
                    spacing: 12
                    Label { text: "Open a photo or drop one here"; color: Theme.heading; font.family: Theme.pixel; font.features: Theme.plainLetters; font.pixelSize: 20; font.weight: Font.DemiBold; Layout.alignment: Qt.AlignHCenter }
                    Label { text: "Then pick a film on the left. It shows your photo on each one."; color: Theme.text; font.pixelSize: 13; Layout.alignment: Qt.AlignHCenter }
                    Label { text: "Photos, camera RAW files and video clips. Your originals are never changed."; color: Theme.muted; font.pixelSize: 12; Layout.alignment: Qt.AlignHCenter }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 8
                        PanelButton { objectName: "emptyOpen"; enabled: !desk.opening; text: desk.opening ? "Opening…" : "Open…"; glyph: "folder"; primary: true; onClicked: root.openRequested() }
                        PanelButton { objectName: "emptyDemo"; text: "Try it on a test chart"; onClicked: root.demoRequested() }
                    }
                }
            }
        }
    }

    Shortcut { enabled: root.interactive; sequence: "Ctrl+0"; onActivated: viewer.fitView() }
    Shortcut { enabled: root.interactive; sequence: "Ctrl+1"; onActivated: viewer.actualSize() }
    Shortcut { enabled: root.interactive; sequences: ["Ctrl++", "Ctrl+="]; onActivated: root.stepZoom(Math.SQRT2) }
    Shortcut { enabled: root.interactive; sequence: "Ctrl+-"; onActivated: root.stepZoom(1 / Math.SQRT2) }

    InspectorDialog { id: inspector; objectName: "inspector" }
}
