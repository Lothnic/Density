"""Interactive 8-bit RGB scope measured before the preview pixmap is scaled."""
from PIL import Image, ImageChops
import numpy as np
from PyQt5.QtCore import Qt, QPointF, QRectF, pyqtSignal
from PyQt5.QtGui import QImage, QPainter, QPainterPath, QColor, QPen
from PyQt5.QtWidgets import (
    QWidget, QVBoxLayout, QHBoxLayout, QToolButton, QLabel, QButtonGroup
)


def histogram(image):
    """Return all 256 bins per channel and unique pixels touching either endpoint."""
    rgb = image.convertToFormat(QImage.Format_RGB888)
    # Qt pads each row to a 32-bit boundary, including odd-width images.
    im = Image.frombytes('RGB', (rgb.width(), rgb.height()),
                         rgb.constBits().asstring(rgb.byteCount()),
                         'raw', 'RGB', rgb.bytesPerLine(), 1)
    bins = np.asarray(im.histogram(), dtype=np.int64).reshape(3, 256)
    r, g, b = im.split()
    any_low = ImageChops.darker(ImageChops.darker(r, g), b).histogram()[0]
    any_high = ImageChops.lighter(ImageChops.lighter(r, g), b).histogram()[-1]
    return bins, (any_low, any_high)


class Plot(QWidget):
    hovered = pyqtSignal(int)
    colors = ('#ff756e', '#62d494', '#6ca8ff')

    def __init__(self):
        super().__init__()
        self.setMouseTracking(True)
        self.setFixedHeight(78)
        self.setCursor(Qt.CrossCursor)
        self.values = None
        self.level = -1
        self.channel = -1
        self.log = False

    def chart(self):
        return QRectF(self.rect()).adjusted(5, 4, -5, -4)

    def mouseMoveEvent(self, event):
        area = self.chart()
        self.level = min(255, max(0, round((event.x()-area.left())*255/area.width())))
        self.hovered.emit(self.level)
        self.update()

    def leaveEvent(self, event):
        self.level = -1
        self.hovered.emit(-1)
        self.update()

    def paintEvent(self, event):
        p = QPainter(self)
        p.fillRect(self.rect(), QColor('#101316'))
        area = self.chart()
        if self.values is None:
            p.setPen(QColor('#91a1a9'))
            p.drawText(self.rect(), Qt.AlignCenter, 'Open media to see RGB levels')
            return
        p.setPen(QColor('#30363a'))
        for fraction in (.25, .5, .75):
            x = area.left()+fraction*area.width()
            p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()))
        p.drawLine(area.bottomLeft(), area.bottomRight())
        p.setRenderHint(QPainter.Antialiasing)
        p.setCompositionMode(QPainter.CompositionMode_Plus)
        channels = range(3) if self.channel < 0 else [self.channel]
        values = np.log1p(self.values) if self.log else self.values
        factor = area.height()/values[list(channels)].max()
        dx = area.width()/255
        for c in channels:
            path = QPainterPath()
            for i, height in enumerate(values[c]*factor):
                x, y = area.left()+i*dx, area.bottom()-height
                if i == 0:
                    path.moveTo(x, y)
                else:
                    path.lineTo(x, y)
            color = QColor(self.colors[c])
            p.setPen(QPen(color, 1.1))
            p.drawPath(path)
            path.lineTo(area.bottomRight())
            path.lineTo(area.bottomLeft())
            color.setAlpha(74)
            p.fillPath(path, color)
        if self.level >= 0:
            p.setCompositionMode(QPainter.CompositionMode_SourceOver)
            p.setPen(QColor('#f4ead5'))
            x = area.left()+dx*self.level
            p.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()))


class Scope(QWidget):
    def __init__(self):
        super().__init__()
        self.setStyleSheet("""
            QToolButton {background:#23292e;border:0;border-radius:4px;
                         color:#aeb9c1;padding:4px 8px;font-size:12px}
            QToolButton:hover {background:#374047}
            QToolButton:checked {background:#434643;color:#ffd195}
            QToolButton#fold {background:transparent;color:#efb976;font-weight:bold}
            QLabel {font:11px 'DejaVu Sans Mono';color:#b5c0c6}
        """)
        self.image = None
        self.endpoints = (0, 0)
        layout = QVBoxLayout(self)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.setSpacing(5)
        bar = QHBoxLayout()
        layout.addLayout(bar)
        bar.setSpacing(4)

        def button(name, tip):
            b = QToolButton()
            b.setText(name)
            b.setToolTip(tip)
            b.setCheckable(True)
            bar.addWidget(b)
            return b

        self.fold = button('▾   HISTOGRAM', 'Collapse or expand the preview histogram')
        self.fold.setObjectName('fold')
        self.fold.setChecked(True)
        bar.addStretch()
        self.channels = QButtonGroup(self)
        for i, label in enumerate(('RGB', 'R', 'G', 'B')):
            b = button(label, ('All channels', 'Red', 'Green', 'Blue')[i])
            self.channels.addButton(b, i)
            b.setChecked(i == 0)
        self.log = button('Log', 'Use a logarithmic count scale to see small values')
        self.plot = Plot()
        layout.addWidget(self.plot)
        self.stats = QLabel()
        layout.addWidget(self.stats)
        self.channels.buttonClicked[int].connect(self.refresh)
        self.log.toggled.connect(self.refresh)
        self.fold.toggled.connect(self.toggle)
        self.plot.hovered.connect(self.readout)
        self.clear()

    def toggle(self, shown):
        self.plot.setVisible(shown)
        self.stats.setVisible(shown)
        self.fold.setText(('▾' if shown else '▸')+'   HISTOGRAM')
        if shown and self.image is not None:
            self.measure()

    def clear(self):
        self.image = self.plot.values = None
        self.endpoints = (0, 0)
        self.refresh()

    def set_image(self, image):
        if image is None or image.isNull():
            self.clear()
            return
        if self.image is not None and image.cacheKey() == self.image.cacheKey():
            return
        self.image = QImage(image)
        if self.fold.isChecked():
            self.measure()

    def measure(self):
        self.plot.values, self.endpoints = histogram(self.image)
        self.refresh()

    def refresh(self):
        self.plot.channel = self.channels.checkedId()-1
        self.plot.log = self.log.isChecked()
        self.plot.update()
        self.readout(self.plot.level)

    def readout(self, level):
        bins = self.plot.values
        if bins is None:
            self.stats.setText('Shadows  0                               255  Highlights')
            return
        if level >= 0:
            r, g, b = bins[:, level]
            self.stats.setText(f'Level {level:3d}   R {r:,}   G {g:,}   B {b:,}')
            return
        channel = self.plot.channel
        low, high = self.endpoints if channel < 0 else bins[channel, [0, 255]]
        total = self.image.width()*self.image.height()
        label = 'Any RGB' if channel < 0 else 'RGB'[channel]

        def indicator(value):
            color = '#ffc272' if value else '#96adb7'
            percent = f'{value/total:.2%}' if not 0 < value/total < .0001 else '&lt;0.01%'
            return f'<span style="color:{color}">{percent}</span>'

        self.stats.setText(f'{label} &nbsp; • &nbsp; At 0 &nbsp;{indicator(low)}'
                           f' &nbsp; • &nbsp; At 255 &nbsp;{indicator(high)}')
        self.stats.setToolTip('Share of preview pixels at the 8-bit limits. RGB counts each pixel once '
                              'per limit. Hover over the plot to read exact channel counts.')


def install(desk, parentLayout):
    desk.scopes = Scope()
    parentLayout.addWidget(desk.scopes)
    desk.preview.ready.connect(desk.scopes.set_image)
    desk.preview.failed.connect(desk.scopes.clear)
    return desk.scopes
