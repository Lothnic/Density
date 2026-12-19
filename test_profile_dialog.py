"""Exercise LUT metadata entry without using disk or the native file picker."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
from unittest.mock import patch
from PyQt5.QtCore import QTimer
from PyQt5.QtWidgets import QApplication, QFileDialog, QWidget
from profile_dialog import FILTERS, ProfileDialog, choose

app = QApplication([])
parent = QWidget()
for ext in ('cube', 'png', 'tif', 'tiff'):
    assert '*.' + ext in FILTERS and '*.' + ext.upper() in FILTERS
with patch.object(QFileDialog, 'getOpenFileName', return_value=('', '')):
    assert choose(parent) is None

path = '/test/Evening_Light.cube'
with patch.object(QFileDialog, 'getOpenFileName', return_value=(path, '')):
    QTimer.singleShot(0, lambda: app.activeModalWidget().reject())
    assert choose(parent) is None

    def set_values():
        d = app.activeModalWidget()
        d.name.setText('  Autumn  ')
        d.iso.setValue(800)
        d.kind.setCurrentIndex(d.kind.findData('positive'))
        d.grain.setValue(1.25)
        d.source.setText('  Personal scan ')
        d.confirm.click()

    QTimer.singleShot(0, set_values)
    assert choose(parent) == (path, 'Autumn', 800, 'positive', 1.25, 'Personal scan')

d = ProfileDialog(parent, path)
assert d.values() == (path, 'Evening Light', 200, 'creative', 1., 'User import')
assert {d.kind.itemData(i) for i in range(d.kind.count())} == {'mono', 'positive', 'negative', 'creative'}
d.name.setText('   ')
assert not d.confirm.isEnabled()
d.name.setText('Test')
assert d.confirm.isEnabled()
d.grain.setValue(-1)
assert d.values()[4] == 0
d.grain.setValue(3)
assert d.values()[4] == 2
d.close()
print('PASS LUT file selection, cancel, defaults, metadata, grain limits and blank-name guard')
