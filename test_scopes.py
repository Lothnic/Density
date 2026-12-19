"""Measure padded rows, clipping, hovering, display modes and deferred updates."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
from types import SimpleNamespace
import numpy as np
from PIL import Image
from PyQt5.QtCore import Qt, QObject, pyqtSignal
from PyQt5.QtGui import QImage
from PyQt5.QtWidgets import QApplication, QWidget, QVBoxLayout
from PyQt5.QtTest import QTest
from preview import to_qimage
import scopes


class Signals(QObject):
    ready = pyqtSignal(QImage)
    failed = pyqtSignal(str)


app = QApplication([])
panel = QWidget()
panel.setFixedWidth(410)
desk = SimpleNamespace(preview=Signals())
scope = scopes.install(desk, QVBoxLayout(panel))
panel.show()
app.processEvents()
raw = np.array([[[0, 0, 0], [5, 7, 255], [255, 0, 10]],
                [[1, 2, 3], [255, 255, 255], [90, 60, 4]]], dtype='uint8')
image = to_qimage(Image.fromarray(raw))
desk.preview.ready.emit(image)
assert scope.endpoints == (2, 3)
assert '33.33%' in scope.stats.text() and '50.00%' in scope.stats.text()
for i in range(3):
    assert np.array_equal(scope.plot.values[i], np.bincount(raw[:, :, i].ravel(), minlength=256))
previous = scope.plot.values
scope.set_image(image)
assert scope.plot.values is previous
scope.channels.button(1).click()
assert '16.67%' in scope.stats.text() and '33.33%' in scope.stats.text()
scope.log.click()
assert scope.plot.channel == 0 and scope.plot.log
panel.grab()
QTest.mouseMove(scope.plot, scope.plot.rect().center())
assert 'Level' in scope.stats.text()
scope.fold.click()
assert scope.plot.isHidden()
second = to_qimage(Image.new('RGB', (17, 20), 'white')).convertToFormat(QImage.Format_ARGB32)
desk.preview.ready.emit(second)
assert scope.plot.values is previous
scope.fold.click()
assert scope.endpoints == (0, 340) and scope.plot.values[0, 255] == 340
desk.preview.failed.emit('error')
assert scope.plot.values is None
panel.close()
print('PASS RGB bins, clipping, channel, log, hover, collapse, signal and reset')
