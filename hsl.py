"""Circular HSL mixer for display RGB. All band decisions use the incoming hue."""
from functools import lru_cache

import numpy as np

bands = ('Red', 'Orange', 'Yellow', 'Green', 'Aqua', 'Blue', 'Purple', 'Magenta')
centers = (0, 30, 60, 120, 180, 240, 270, 315)
axes = ('Hue', 'Saturation', 'Lightness')
controls = [(f'{band} {axis}', -limit, limit) for band in bands
            for axis, limit in zip(axes, (60, 100, 100))]


@lru_cache(maxsize=8)
def _wheel(settings):
    # Each pair of adjacent anchors forms a cubic blend with zero end slopes.
    anchors = np.asarray(settings, dtype=np.float32).reshape(-1, 3)
    anchors /= np.array([60, 100, 100], dtype=np.float32)
    stops = np.array((*centers, 360)) * 10
    table = np.empty((3601, 3), np.float32)
    for i, (a, b) in enumerate(zip(stops, stops[1:])):
        t = np.arange(b-a, dtype=np.float32)[:, None] / (b-a)
        blend = t*t*(3-2*t)
        table[a:b] = anchors[i]*(1-blend) + anchors[(i+1) % len(bands)]*blend
    table[-1] = table[0]
    return table


def _rows(x, wheel):
    r, g, b = np.moveaxis(x.clip(0, 1), -1, 0)
    top = np.maximum(np.maximum(r, g), b)
    bottom = np.minimum(np.minimum(r, g), b)
    chroma = top-bottom
    light = (top+bottom)*.5
    # Hue in sixths of a turn. The protective mask fades out near neutral RGB.
    d = np.maximum(chroma, 1e-7)
    hue = np.where(top == r, (g-b)/d,
                   np.where(top == g, (b-r)/d+2, (r-g)/d+4))
    hue = np.where(hue < 0, hue+6, hue)
    cursor = np.minimum(hue*600, 3599.9998)
    left = cursor.astype(np.int32)
    f = (cursor-left.astype(np.float32))[..., None]
    adjustment = wheel[left]*(1-f)+wheel[left+1]*f
    amount = np.minimum(chroma*16, 1)
    adjustment *= (amount*amount*(3-2*amount))[..., None]
    shift, sat, lift = np.moveaxis(adjustment, -1, 0)

    s = chroma/np.maximum(1-np.abs(2*light-1), 1e-7)
    s = (s+sat*np.where(sat > 0, 1-s, s)).clip(0, 1)
    light += lift*np.where(lift > 0, 1-light, light)
    amplitude = s*np.minimum(light, 1-light)
    active = (shift != 0) | (sat != 0) | (lift != 0)
    rgb = np.empty_like(x)
    for i, offset in enumerate((0, 4, 2)):
        k = np.remainder(hue+shift+offset, 6)
        triangular = np.minimum(2*k-3, 9-2*k).clip(-1, 1)
        rgb[..., i] = np.where(active, (light-amplitude*triangular).clip(0, 1), x[..., i])
    return rgb


def apply(x, p):
    settings = tuple(p.get(key, 0) for key, _, _ in controls)
    if not any(settings):
        return x
    table = _wheel(settings)
    # Bound intermediate memory on full-size photo exports.
    step = max(1, 131072 // max(x.shape[1], 1))
    out = np.empty_like(x)
    for y in range(0, x.shape[0], step):
        out[y:y+step] = _rows(x[y:y+step], table)
    return out


def build(d, layout, slider):
    from PyQt5.QtCore import Qt
    from PyQt5.QtWidgets import (QButtonGroup, QHBoxLayout, QLabel, QPushButton,
                                 QStackedWidget, QVBoxLayout, QWidget)

    header = QHBoxLayout()
    layout.addLayout(header)
    title = QLabel()
    title.setObjectName('head')
    header.addWidget(title)
    header.addStretch()
    d.hslReset = QPushButton('Reset band')
    header.addWidget(d.hslReset)
    row = QHBoxLayout()
    row.setSpacing(6)
    layout.addLayout(row)
    d.hslBands = QButtonGroup(d)
    d.hslStack = QStackedWidget()
    layout.addWidget(d.hslStack)
    colors = ('ef5858', 'f69942', 'ead644', '61cf78', '58dbdb', '498def', '945add', 'df53ad')
    for index, (name, color) in enumerate(zip(bands, colors)):
        swatch = QPushButton()
        swatch.setFixedSize(28, 28)
        swatch.setCursor(Qt.PointingHandCursor)
        swatch.setToolTip(name)
        swatch.setAccessibleName(name + ' HSL band')
        swatch.setCheckable(True)
        swatch.setStyleSheet(
            'QPushButton{background:#'+color+';border:3px solid #16191c;border-radius:14px;padding:0}'
            'QPushButton:hover{border-color:#82929c}'
            'QPushButton:checked{border-color:#fff}')
        row.addWidget(swatch)
        d.hslBands.addButton(swatch, index)
        page = QWidget()
        box = QVBoxLayout(page)
        box.setContentsMargins(0, 0, 0, 0)
        box.setSpacing(8)
        for axis, unit in zip(axes, ('°', '%', '%')):
            slider(box, f'{name} {axis}', f'{axis} ({unit})')
        d.hslStack.addWidget(page)

    def select(index):
        d.hslStack.setCurrentIndex(index)
        title.setText('HSL   /   '+bands[index].upper())

    def reset():
        band = bands[d.hslStack.currentIndex()]
        keys = [f'{band} {axis}' for axis in axes]
        if any(d.p[k] for k in keys):
            d.remember()
            d.p.update(dict.fromkeys(keys, 0))
            d.sync()

    d.hslReset.clicked.connect(reset)
    d.hslBands.buttonClicked[int].connect(select)
    d.hslBands.button(0).setChecked(True)
    select(0)
