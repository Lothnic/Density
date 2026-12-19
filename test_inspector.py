"""Offscreen verification for full-resolution and preview grain inspection."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
from pathlib import Path
import tempfile
from time import monotonic
from types import SimpleNamespace

import numpy as np
from PIL import Image
from PyQt5.QtCore import QThreadPool
from PyQt5.QtWidgets import QApplication
from PyQt5.QtTest import QTest

from main import Desk
from engine import render
from inspector import Inspector

app = QApplication([])
desk = Desk()
desk.show()


def inspect():
    desk.inspectGrain.click()
    dlg = next(d for d in desk.findChildren(Inspector) if d.isVisible())
    deadline = monotonic()+25
    while dlg.pair is None and monotonic() < deadline:
        QTest.qWait(10)
        assert 'Could not' not in dlg.metrics.text(), dlg.metrics.text()
    assert dlg.pair is not None
    return dlg


with tempfile.TemporaryDirectory() as tmp:
    src = Path(tmp)/'still.png'
    image = Image.fromarray(np.random.default_rng(21).integers(64, 192, (260, 1350, 3), dtype='uint8'))
    image.save(src)
    desk.load(str(src))
    desk.preset('Kodak Gold 200')
    desk.choice('Seed', 825)
    state = desk.p.copy()
    dlg = inspect()
    assert dlg.pair[0].size == image.size != desk.raw.size
    assert dlg.rms > 0
    for im, amount in zip(dlg.pair, [0, state['Grain']]):
        assert im.tobytes() == render(image, state | dict(Physical=1, Grain=amount)).tobytes()
    widths = []
    for i in range(3):
        dlg.zoom.setCurrentIndex(i)
        x, y, end, bottom = dlg.box
        widths.append(end-x)
        a, b = [np.asarray(im.crop(dlg.box), dtype='f') for im in dlg.pair]
        assert abs(dlg.rms - np.sqrt(np.mean((b-a)**2))) < 1e-6
    assert widths[0] > widths[1] > widths[2]
    dlg.move_crop(-99999, 99999)
    assert dlg.box[0] == 0 and dlg.box[3] == image.height
    dlg.difference.click()
    assert 'Difference' in dlg.right_title.text()
    dlg.reject()
    assert desk.p == state
    desk.src = SimpleNamespace(photo=None, fps=24, size=(90, 80))
    desk.frame = 107
    desk.raw = image.crop((0, 0, 90, 80))
    dlg = inspect()
    assert dlg.pair[1].tobytes() == render(desk.raw, state | dict(Physical=1), 107).tobytes()
    dlg.close()
    desk.choice('Grain', 0)
    dlg = inspect()
    assert dlg.rms == 0
    dlg.close()
    desk.inspectGrain.click()
    next(d for d in desk.findChildren(Inspector) if d.isVisible()).close()
    QTest.qWait(20)
    assert QThreadPool.globalInstance().waitForDone(10000)
    desk.close()
print('PASS full-size still, frame seed, unmodified settings, zoom, pan, difference, RMS and early close')
