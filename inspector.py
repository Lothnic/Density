"""Inspect two full renders. Crop afterwards to retain the film gate and seed coordinates."""
from threading import Event

import numpy as np
from PyQt5.QtCore import QObject, QRunnable, Qt, QThreadPool, pyqtSignal
from PyQt5.QtGui import QImage, QPixmap
from PyQt5.QtWidgets import (
    QCheckBox, QComboBox, QDialog, QHBoxLayout, QLabel, QPushButton, QVBoxLayout
)

import stocks, filmcore, temporal
from engine import render


class Signals(QObject):
    ready = pyqtSignal(object)
    failed = pyqtSignal(str)


class PairRender(QRunnable):
    """Workers own immutable inputs and have no GUI references."""
    def __init__(self, image, settings, frame, span=0):
        super().__init__()
        self.span = span
        self.source = image
        self.settings = settings.copy()
        self.frame = frame
        self.cancel = Event()
        self.signals = Signals()

    def run(self):
        try:
            out = []
            for amount in (0, self.settings['Grain']):
                if self.cancel.is_set():
                    return
                p = self.settings | dict(Physical=1, Grain=amount)
                out.append(render(self.source, p, self.frame, span=self.span))
            if not self.cancel.is_set():
                self.signals.ready.emit(tuple(out))
        except Exception as exc:
            self.signals.failed.emit(str(exc))


class Pane(QLabel):
    pan = pyqtSignal(int, int)

    def __init__(self):
        super().__init__()
        self.setObjectName('stage')
        self.setAlignment(Qt.AlignCenter)
        self.setFixedSize(352, 276)
        self.setCursor(Qt.OpenHandCursor)
        self.anchor = None

    def mousePressEvent(self, e):
        if e.button() == Qt.LeftButton:
            self.anchor = e.pos()
            self.setCursor(Qt.ClosedHandCursor)

    def mouseMoveEvent(self, e):
        if self.anchor is not None and e.buttons() & Qt.LeftButton:
            delta = self.anchor - e.pos()
            self.anchor = e.pos()
            self.pan.emit(delta.x(), delta.y())

    def mouseReleaseEvent(self, e):
        self.anchor = None
        self.setCursor(Qt.OpenHandCursor)

    def show_pixels(self, pixels, zoom):
        h, w, _ = pixels.shape
        image = QImage(pixels.tobytes(), w, h, 3*w, QImage.Format_RGB888).copy()
        if zoom > 1:
            image = image.scaled(w*zoom, h*zoom, Qt.IgnoreAspectRatio, Qt.FastTransformation)
        pm = QPixmap.fromImage(image)
        pm.setDevicePixelRatio(self.devicePixelRatioF())
        self.setPixmap(pm)


class Inspector(QDialog):
    def __init__(self, desk):
        super().__init__(desk)
        self.setAttribute(Qt.WA_DeleteOnClose)
        self.setWindowTitle('Lumen Desk   /   Physical grain')
        self.pair = None
        p = desk.p.copy()
        photo = desk.src.photo
        frame = 0
        if photo is None:
            source, kind = desk.raw, 'Video preview'
            frame = desk.frame
            kind += f'   /   Frame {frame}'
            # Same exposure index and grain scale as the preview being inspected.
            frame = temporal.exposure(frame, desk.src.fps, p)
        else:
            # The Python fallback needs several full-frame float64 arrays.
            limit = 24000000 if filmcore.enabled() else 3000000
            if photo.width * photo.height > limit:
                source, kind = desk.raw, 'Large photo preview'
            else:
                source, kind = photo, 'Full-resolution photo'
        w, h = source.size
        self.center = [w/2, h/2]
        key = stocks.ids[p['Stock']]
        r = stocks.profiles.get(key, {})
        stock = stocks.label(r) if r else 'Digital base'
        root = QVBoxLayout(self)
        root.setContentsMargins(20, 18, 20, 18)
        root.setSpacing(12)

        top = QHBoxLayout()
        root.addLayout(top)
        title = QLabel(stock)
        title.setObjectName('title')
        top.addWidget(title)
        top.addStretch()
        top.addWidget(QLabel(f'{kind}   /   {w} × {h}'))
        info = QLabel(f"ISO {50*p.get('Grain ISO',0) or r.get('iso', 200)}    Grain {p['Grain']}    Scale {p['Size']}    "
                      f"Color {p['Chroma']}    Seed {p.get('Seed', 0)}")
        info.setObjectName('info')
        root.addWidget(info)
        tools = QHBoxLayout()
        root.addLayout(tools)
        self.zoom = QComboBox()
        self.zoom.addItems(['100%', '200%', '400%'])
        self.zoom.setCurrentIndex(1)
        self.zoom.currentIndexChanged.connect(self.redraw)
        tools.addWidget(self.zoom)
        self.difference = QCheckBox('Show difference ×8')
        self.difference.setStyleSheet(
            'QCheckBox {spacing:8px} QCheckBox::indicator {width:16px;height:16px;'
            'border:1px solid #83909a;border-radius:4px;background:#262b31}'
            'QCheckBox::indicator:checked {background:#ffc272;border-color:#ffc272}')
        self.difference.setToolTip('Middle gray marks zero change. RGB differences are amplified eight times.')
        self.difference.toggled.connect(self.redraw)
        tools.addWidget(self.difference)
        tools.addStretch()
        tools.addWidget(QLabel('Drag either pane to move both'))
        reset = QPushButton('Center')
        reset.clicked.connect(lambda: self.recenter(w, h))
        tools.addWidget(reset)

        panes = QHBoxLayout()
        root.addLayout(panes)
        self.views = [Pane(), Pane()]
        self.right_title = QLabel('Physical grain')
        for pane, heading in zip(self.views, (QLabel('Grain off'), self.right_title)):
            col = QVBoxLayout()
            panes.addLayout(col)
            col.addWidget(heading)
            col.addWidget(pane)
            pane.pan.connect(self.move_crop)
        self.metrics = QLabel('Rendering both versions…')
        self.metrics.setObjectName('info')
        self.metrics.setWordWrap(True)
        root.addWidget(self.metrics)
        footer = QHBoxLayout()
        root.addLayout(footer)
        note = ('Grain is zero. Increase Grain in Texture to see the effect.' if not p['Grain'] else
                'The comparison uses physical grain and leaves your edit unchanged.')
        footer.addWidget(QLabel(note))
        footer.addStretch()
        close = QPushButton('Close')
        close.setDefault(True)
        close.clicked.connect(self.reject)
        footer.addWidget(close)
        job = PairRender(source, p, frame, max(desk.src.size))
        job.signals.ready.connect(self.update_pair)
        job.signals.failed.connect(self.failed)
        self.finished.connect(lambda _, cancel=job.cancel: cancel.set())
        QThreadPool.globalInstance().start(job)

    def failed(self, message):
        self.metrics.setText('Could not inspect this frame. ' + message)

    def update_pair(self, pair):
        self.pair = pair
        self.redraw()

    def recenter(self, w, h):
        self.center = [w/2, h/2]
        self.redraw()

    def move_crop(self, dx, dy):
        k = self.views[0].devicePixelRatioF() / (1 << self.zoom.currentIndex())
        self.center[0] += dx*k
        self.center[1] += dy*k
        self.redraw()

    def redraw(self):
        if self.pair is None:
            return
        zoom = 1 << self.zoom.currentIndex()
        pane = self.views[0]
        scale = pane.devicePixelRatioF() / zoom
        origins = []
        for axis, (dim, viewport) in enumerate(zip(self.pair[0].size, (pane.width(), pane.height()))):
            n = min(dim, max(1, int(viewport*scale)))
            self.center[axis] = np.clip(self.center[axis], n/2, dim-n/2)
            origins.append((round(self.center[axis]-n/2), n))
        (x, w), (y, h) = origins
        self.box = x, y, x+w, y+h
        a, b = [np.asarray(im.crop(self.box)) for im in self.pair]
        delta = b.astype(np.float32) - a
        self.rms = float(np.sqrt(np.mean(delta**2)))
        diff = self.difference.isChecked()
        self.right_title.setText('Difference ×8   /   Gray = unchanged' if diff else 'Physical grain')
        pane.show_pixels(a, zoom)
        self.views[1].show_pixels((128+8*delta).clip(0, 255).astype('uint8') if diff else b, zoom)
        self.metrics.setText(f'Crop {w} × {h}   /   X {x}   Y {y}    •    RMS change {self.rms:.2f} RGB levels (0–255)')


def inspect_grain(desk):
    if desk.raw is None:
        return desk.warn('Open a photo or video first.')
    desk.stop()
    Inspector(desk).open()
