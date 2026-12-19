"""Selective color regression including seam continuity and control wiring."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
import colorsys
import numpy as np
from PyQt5.QtWidgets import QApplication, QVBoxLayout, QWidget, QSlider
import hsl

def rgb(h):
    return colorsys.hls_to_rgb((h % 360)/360, .5, .8)

x = np.array([[rgb(h) for h in hsl.centers]], dtype='f')
assert hsl.apply(x, {}) is x
assert len(hsl.controls) == 24
for i, name in enumerate(hsl.bands):
    for axis, extreme in [('Hue', 60), ('Saturation', 100), ('Lightness', 100)]:
        for v in (-extreme, extreme):
            output = hsl.apply(x, {f'{name} {axis}': v})
            expected = x.copy()
            if axis == 'Hue':
                expected[0, i] = rgb(hsl.centers[i]+v)
            elif axis == 'Saturation':
                expected[0, i] = colorsys.hls_to_rgb(hsl.centers[i]/360, .5, float(v > 0))
            else:
                expected[0, i] = float(v > 0)
            np.testing.assert_allclose(output, expected, atol=3e-6)

p = {'Red Hue': -31, 'Red Lightness': 75, 'Red Saturation': 51}
edges = np.array([[rgb(-.001), rgb(.001)]], dtype='f')
out = hsl.apply(edges, p)
np.testing.assert_allclose(out[0, 0], out[0, 1], atol=2e-5)
grays = np.repeat(np.linspace(0, 1, 256, dtype='f')[None, :, None], 3, -1)
np.testing.assert_array_equal(hsl.apply(grays, p), grays)
rng = np.random.default_rng(18)
random = rng.random((300, 517, 3), dtype=np.float32)
assert random.size > 3*131072
out = hsl.apply(random, p)
assert out.dtype == np.float32 and np.isfinite(out).all() and 0 <= out.min() <= out.max() <= 1
np.testing.assert_array_equal(out, np.concatenate([hsl.apply(row, p) for row in np.split(random, 10)]))

app = QApplication([])
class Fixture(QWidget):
    def remember(self):
        self.previous = self.p.copy()

    def sync(self):
        for key, control in self.sl.items():
            control.setValue(self.p[key])

desk = Fixture()
desk.p = {key: 0 for key, _, _ in hsl.controls}
desk.sl = {}
def slider(box, k, label):
    control = QSlider()
    control.setRange(-100, 100)
    control.valueChanged.connect(lambda v: desk.p.update({k: v}))
    desk.sl[k] = control
    box.addWidget(control)

hsl.build(desk, QVBoxLayout(desk), slider)
assert len(desk.sl) == 24 and desk.hslStack.currentIndex() == 0
desk.sl['Red Hue'].setValue(-12)
desk.hslBands.button(5).click()
assert desk.hslStack.currentIndex() == 5
desk.sl['Blue Lightness'].setValue(35)
desk.hslReset.click()
assert desk.p['Blue Lightness'] == 0 and desk.previous['Blue Lightness'] == 35
assert desk.p['Red Hue'] == -12
desk.close()
print('PASS HSL anchors, hue seam, grayscale, bounded processing, selector, isolated reset')
