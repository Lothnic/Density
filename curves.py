"""Display-RGB point curves. Master precedes individual red, green and blue."""
from functools import lru_cache
import numpy as np
from scipy.interpolate import PchipInterpolator
from PyQt5.QtCore import Qt, QPointF, QRectF
from PyQt5.QtGui import QColor, QPainter, QPainterPath, QPen
from PyQt5.QtWidgets import QWidget, QLabel, QComboBox, QPushButton, QHBoxLayout

CHANNELS = ('Master', 'Red', 'Green', 'Blue')
COLORS = ('#ffd096', '#ff8980', '#81d9aa', '#87baff')
ANCHORS = (64, 128, 192)
KEYS = tuple(tuple(f'Curve {c} {v}' for v in ANCHORS) for c in CHANNELS)
controls = [(key, -v, 255-v) for keys in KEYS for key, v in zip(keys, ANCHORS)]
STEPS = 255*16


def offsets(p, channel):
    return tuple(p.get(key, 0) for key in KEYS[channel])


@lru_cache(maxsize=96)
def _table(values):
    # Include all anchors exactly. PCHIP also permits intentional inversions
    # between nodes while keeping each segment within the two adjacent levels.
    levels = np.array((0, *ANCHORS, 255), dtype=float)
    targets = levels.copy()
    targets[1:-1] += values
    f = PchipInterpolator(levels, targets)
    result = np.clip(f(np.arange(STEPS+1)/16)/255, 0, 1).astype('f')
    result.flags.writeable = False
    return result


def _map(x, table):
    z = np.clip(x, 0., 1.) * STEPS
    lo = np.minimum(z.astype('i'), STEPS-1)
    z -= lo
    return table[lo] + (table[lo+1] - table[lo])*z


@lru_cache(maxsize=96)
def _combined(master, single):
    if not any(single):
        return _table(master)
    if not any(master):
        return _table(single)
    return _map(_table(master), _table(single))


def apply(x, p):
    """Keep neutral channels and unclipped working values intact."""
    master = offsets(p, 0)
    if not any(master) and not any(p.get(k, 0) for ch in KEYS[1:] for k in ch):
        return x
    result = x.copy()
    for c in range(3):
        single = offsets(p, c+1)
        if not any(master) and not any(single):
            continue
        lut = _combined(master, single)
        # Bound temporary allocations when grading high-resolution stills.
        for row in range(0, x.shape[0], 256):
            source = x[row:row+256, :, c]
            dest = result[row:row+256, :, c]
            np.copyto(dest, _map(source, lut), where=(source > 0) & (source < 1))
    return result


class CurvePad(QWidget):
    def __init__(self, desk):
        super().__init__()
        self.desk = desk
        self.channel = 0
        self.point = 1
        self.dragging = False
        self.recorded = False
        self.setFixedHeight(178)
        self.setCursor(Qt.CrossCursor)
        self.setFocusPolicy(Qt.StrongFocus)
        self.setAccessibleName('Tone curve')
        self.setToolTip('Drag vertically. Left and right select a point. Up and down change the level. Shift steps by 10. Delete resets a point.')

    def area(self):
        return QRectF(10, 10, self.width()-20, self.height()-20)

    def pos_at(self, x, y):
        r = self.area()
        return QPointF(r.left()+x*r.width()/255, r.bottom()-y*r.height()/255)

    def select(self, channel):
        self.channel = channel
        refresh(self.desk)

    def paintEvent(self, event):
        painter = QPainter(self)
        painter.setRenderHint(QPainter.Antialiasing)
        r = self.area()
        painter.setPen(Qt.NoPen)
        painter.setBrush(QColor('#101418'))
        painter.drawRoundedRect(r, 5, 5)
        painter.setPen(QPen(QColor('#30373c'), 1))
        for x in ANCHORS:
            painter.drawLine(self.pos_at(x, 0), self.pos_at(x, 255))
            painter.drawLine(self.pos_at(0, x), self.pos_at(255, x))
        painter.setPen(QPen(QColor('#555d65'), 1, Qt.DashLine))
        painter.drawLine(r.bottomLeft(), r.topRight())
        values = offsets(self.desk.p, self.channel)
        path = QPainterPath(r.bottomLeft())
        for i, v in enumerate(_table(values)[::16]):
            path.lineTo(self.pos_at(i, float(v)*255))
        tint = QColor(COLORS[self.channel])
        painter.setPen(QPen(tint, 2))
        painter.drawPath(path)
        for i, (x, delta) in enumerate(zip(ANCHORS, values)):
            center = self.pos_at(x, x+delta)
            painter.setBrush(tint if i == self.point else QColor('#16191c'))
            painter.drawEllipse(center, 5., 5.)
            if i == self.point and self.hasFocus():
                painter.setBrush(Qt.NoBrush)
                painter.drawEllipse(center, 8., 8.)

    def set_level(self, level):
        key = KEYS[self.channel][self.point]
        value = min(255, max(0, int(level))) - ANCHORS[self.point]
        if value == self.desk.p.get(key, 0):
            refresh(self.desk)
            return
        if not self.dragging or not self.recorded:
            self.desk.remember()
            self.recorded = True
        self.desk.p[key] = value
        self.desk.sync()

    def drag(self, event):
        r = self.area()
        self.set_level(round((r.bottom()-event.y())*255/r.height()))

    def mousePressEvent(self, event):
        if event.button() == Qt.LeftButton:
            self.point = min(range(3), key=lambda i: abs(self.pos_at(ANCHORS[i], 0).x()-event.x()))
            self.dragging, self.recorded = True, False
            self.drag(event)

    def mouseMoveEvent(self, event):
        if self.dragging and event.buttons() & Qt.LeftButton:
            self.drag(event)

    def mouseReleaseEvent(self, event):
        if event.button() == Qt.LeftButton and self.dragging:
            self.drag(event)
            self.dragging = False

    def keyPressEvent(self, event):
        key = event.key()
        if key in (Qt.Key_Left, Qt.Key_Right):
            self.point = (self.point + (1 if key == Qt.Key_Right else -1)) % 3
            refresh(self.desk)
        elif key in (Qt.Key_Up, Qt.Key_Down):
            delta = 10 if event.modifiers() & Qt.ShiftModifier else 1
            value = ANCHORS[self.point] + offsets(self.desk.p, self.channel)[self.point]
            self.set_level(value + (delta if key == Qt.Key_Up else -delta))
        elif key in (Qt.Key_Delete, Qt.Key_Backspace):
            self.set_level(ANCHORS[self.point])
        else:
            super().keyPressEvent(event)

    def reset(self):
        if any(offsets(self.desk.p, self.channel)):
            self.desk.remember()
            self.desk.p.update(dict.fromkeys(KEYS[self.channel], 0))
            self.desk.sync()


def build(d, l):
    heading = QLabel('TONE CURVE')
    heading.setObjectName('head')
    l.addWidget(heading)
    row = QHBoxLayout()
    l.addLayout(row)
    d.curveChannel = QComboBox()
    d.curveChannel.addItems(CHANNELS)
    row.addWidget(d.curveChannel, 1)
    d.curveReset = QPushButton('Reset channel')
    row.addWidget(d.curveReset)
    d.curvePad = CurvePad(d)
    l.addWidget(d.curvePad)
    d.curveDetail = QLabel()
    d.curveDetail.setObjectName('info')
    l.addWidget(d.curveDetail)
    d.curveChannel.currentIndexChanged.connect(d.curvePad.select)
    d.curveReset.clicked.connect(d.curvePad.reset)
    refresh(d)


def refresh(d):
    pad = d.curvePad
    channel = pad.channel
    values = offsets(d.p, channel)
    x = ANCHORS[pad.point]
    d.curveDetail.setText(f'In {x:3d}   Out {x+values[pad.point]:3d}   /   Drag or use arrows')
    d.curveReset.setEnabled(any(values))
    pad.update()
