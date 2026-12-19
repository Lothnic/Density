"""Keyframes for numeric grade settings.

A clip stores {setting: [[seconds, value, easing], ...]} sorted by time. The easing of a
keyframe shapes the segment that leaves it. Rendering time t always goes through
evaluate(), which returns a fresh settings dict, so preview, seek and export agree and
frames can be rendered in any order.
"""
from PyQt5.QtCore import Qt
from PyQt5.QtGui import QColor, QPainter
from PyQt5.QtWidgets import QSlider, QStyle, QStyleOptionSlider, QToolButton
import lab
from engine import limits

EASINGS = ('linear', 'ease-in-out', 'hold')


def numeric():
    # Menus (stock, renderer, gauge...) are choices, not quantities.
    return set(limits) - set(lab.other) - {'Frame style'}


def clean(data):
    """Validate keyframes read from a project. Missing (v1-v4) means none."""
    if not isinstance(data, dict):
        raise ValueError('Invalid keyframes')
    out, ok = {}, numeric()
    for k, keys in data.items():
        if k not in ok or not isinstance(keys, list):
            raise ValueError(f'Invalid keyframes for {k!r}')
        lo, hi = limits[k]
        rows = []
        for row in keys:
            if not (isinstance(row, list) and len(row) == 3):
                raise ValueError(f'Invalid keyframe for {k!r}')
            t, v, e = row
            if type(t) not in (int, float) or not 0 <= t < 1e6 or type(v) != int or not lo <= v <= hi or e not in EASINGS:
                raise ValueError(f'Invalid keyframe for {k!r}')
            rows.append([round(float(t), 3), v, e])
        if rows:
            out[k] = sorted(rows)
    return out


def value(keys, t):
    if t <= keys[0][0]:
        return keys[0][1]
    for (t0, v0, e), (t1, v1, _) in zip(keys, keys[1:]):
        if t < t1:
            s = (t - t0) / (t1 - t0)
            if e == 'hold':
                return v0
            if e == 'ease-in-out':
                s = s * s * (3 - 2 * s)
            return round(v0 + (v1 - v0) * s)
    return keys[-1][1]


def evaluate(p, kf, t):
    """Immutable-by-copy snapshot of the grade at media time t (seconds)."""
    return p | {k: value(keys, t) for k, keys in kf.items()}


def at(keys, t):
    return next((i for i, row in enumerate(keys) if abs(row[0] - t) < .0005), None)


def put(kf, k, t, v, easing=None):
    """Add or replace the keyframe of k at t."""
    keys = kf.setdefault(k, [])
    i = at(keys, t)
    if i is None:
        keys.append([round(t, 3), v, easing or 'linear']);keys.sort()
    else:
        keys[i][1] = v
        if easing:keys[i][2] = easing


def toggle(kf, k, t, v):
    keys = kf.get(k, [])
    i = at(keys, t)
    if i is None:
        put(kf, k, t, v)
    else:
        del keys[i]
        if not keys:del kf[k]


def cycle(kf, k, t):
    i = at(kf.get(k, []), t)
    if i is not None:
        row = kf[k][i];row[2] = EASINGS[(EASINGS.index(row[2]) + 1) % len(EASINGS)]


def times(kf):
    return sorted({row[0] for keys in kf.values() for row in keys})


# Desktop UI: a toggle per slider and markers on the scrubber.

def button(d, k):
    b = QToolButton();b.setText('◇');b.setCheckable(True);b.setEnabled(False);b.setAutoRaise(True)
    b.setToolTip('Keyframe at the playhead. Right-click a keyframe to cycle linear, ease-in-out and hold.')
    b.clicked.connect(lambda: d.key_toggle(k))
    b.setContextMenuPolicy(Qt.CustomContextMenu)
    b.customContextMenuRequested.connect(lambda _: d.key_ease(k))
    d.keybuttons[k] = b
    return b


def refresh(d, t, video):
    for k, b in d.keybuttons.items():
        i = at(d.kf.get(k, []), t)
        b.setEnabled(video);b.setChecked(i is not None)
        b.setText('◆' if i is not None else '◈' if k in d.kf else '◇')
        if i is not None:b.setToolTip(f'Keyframe · {d.kf[k][i][2]}. Click to remove, right-click to change easing.')
    d.pos.update()


class Scrubber(QSlider):
    def __init__(self, desk):
        super().__init__(Qt.Horizontal);self.desk = desk

    def paintEvent(self, e):
        super().paintEvent(e)
        if not self.desk.kf:return
        opt = QStyleOptionSlider();self.initStyleOption(opt)
        groove = self.style().subControlRect(QStyle.CC_Slider, opt, QStyle.SC_SliderGroove, self)
        handle = self.style().subControlRect(QStyle.CC_Slider, opt, QStyle.SC_SliderHandle, self)
        g = QPainter(self);g.setPen(QColor('#ffc272'))
        span = groove.width() - handle.width()
        for t in times(self.desk.kf):
            x = groove.x() + handle.width() // 2 + QStyle.sliderPositionFromValue(self.minimum(), self.maximum(), round(t * 1000), span)
            g.drawLine(x, 2, x, self.height() - 3)
