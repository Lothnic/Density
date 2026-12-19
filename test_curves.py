"""Check point values, monotonicity, channel order and gesture undo."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
import numpy as np
from PyQt5.QtCore import Qt
from PyQt5.QtWidgets import QWidget, QVBoxLayout, QApplication
from PyQt5.QtTest import QTest
import curves as c

defaults = {k: 0 for k, lo, hi in c.controls}
ramp = np.linspace(0, 1, 256, dtype='f')[None, :, None].repeat(3, axis=2)
assert c.apply(ramp, defaults) is ramp
for channel, keys in enumerate(c.KEYS):
    p = defaults | dict(zip(keys, [-21, 0, 32]))
    out = c.apply(ramp, p)
    assert out.dtype == np.float32 and np.all(np.diff(out, axis=1) >= 0)
    for j in range(3):
        if channel in (0, j+1):
            np.testing.assert_allclose(out[0,[0,64,128,192,255],j]*255, [0,43,128,224,255], atol=1e-4)
        else:
            np.testing.assert_array_equal(out[:,:,j], ramp[:,:,j])
    p.update(zip(keys, [191, -128, 63]))
    extreme = c.apply(ramp, p)
    assert np.all(np.isfinite(extreme)) and extreme.max() <= 1 and extreme.min() >= 0
p = {c.KEYS[0][1]:64, c.KEYS[1][2]:23}
out = c.apply(ramp, p)
np.testing.assert_allclose(out[0,128]*255, [215,192,192], atol=1e-4)
np.testing.assert_array_equal(c.apply(ramp*0-1, p), ramp*0-1)
np.testing.assert_array_equal(c.apply(ramp*0+2, p), ramp*0+2)


class Desk(QWidget):
    def __init__(self):
        super().__init__()
        self.p = defaults.copy()
        self.history = []
        c.build(self, QVBoxLayout(self))

    def remember(self):
        self.history.append(self.p.copy())

    def sync(self):
        c.refresh(self)


app = QApplication([])
d = Desk()
d.resize(382, 360)
d.show()
app.processEvents()
d.curveChannel.setCurrentIndex(2)
pad = d.curvePad
QTest.mousePress(pad, Qt.LeftButton, pos=pad.pos_at(128, 160).toPoint())
QTest.mouseRelease(pad, Qt.LeftButton, pos=pad.pos_at(128, 190).toPoint())
assert len(d.history)==1 and d.history[0]==defaults
key = c.KEYS[2][1]
assert abs(d.p[key]-62)<=1
prev = d.p[key]
QTest.keyClick(pad, Qt.Key_Down, Qt.ShiftModifier)
assert d.p[key]==prev-10
QTest.keyClick(pad, Qt.Key_Delete)
assert d.p==defaults
QTest.keyClick(pad, Qt.Key_Left)
QTest.keyClick(pad, Qt.Key_Up)
assert d.p[c.KEYS[2][0]] == 1
d.curveChannel.setCurrentIndex(3)
assert not d.curveReset.isEnabled()
d.curveChannel.setCurrentIndex(2)
d.curveReset.click()
assert d.p==defaults
d.close()
print('PASS curves, monotone anchors, channel isolation, master order, bounds, drag history, keyboard and reset')
