"""Workspace switching, Tab collapse, status area, panel registration and theme."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
os.environ.setdefault('LUMEN_LIBRARY_DIR', __import__('tempfile').mkdtemp())
import tempfile, subprocess as sp
from pathlib import Path
from PIL import Image
from PyQt5.QtCore import Qt
from PyQt5.QtWidgets import QApplication, QLabel
from PyQt5.QtTest import QTest
from main import Desk
import shell

app = QApplication([])
desk = Desk()
desk.show()
app.processEvents()
s = desk.shell
desk.warn = lambda e: (_ for _ in ()).throw(AssertionError(e))
assert [s.tabs.tabText(i) for i in range(s.tabs.count())] == shell.WORKSPACES
assert s.workspace == 'Film Lab' and s.right.isVisible() and not s.left.isVisible()
assert desk.pages.currentIndex() == 0 and desk.film.currentIndex() == 0
s.show('Develop')
assert desk.pages.tabText(desk.pages.currentIndex()) == 'Light'
assert desk.styleSheet() == shell.theme() and '#d9a45f' in desk.styleSheet()

s.show('Library')
assert s.left.isVisible() and not s.right.isVisible()
s.show('Film Lab')
assert desk.pages.currentIndex() == 0 and desk.film.tabText(desk.film.currentIndex()) == 'Stock'
s.show('Deliver')
assert desk.film.tabText(desk.film.currentIndex()) == 'Prints'
s.show('Motion')
assert desk.pages.tabText(desk.pages.currentIndex()) == 'Texture'

# Registered panels appear only in their workspace; a left-only panel opens the left sidebar.
extra = QLabel('timeline')
s.add(extra, 'Motion', 'left')
assert extra.isVisible() and s.left.isVisible() and s.right.isVisible()
s.show('Develop')
assert not extra.isVisible() and not s.left.isVisible()

# Tab hides both sidebars and restores them; the state survives a workspace switch.
QTest.keyClick(desk, Qt.Key_Tab)
assert s.collapsed and not s.right.isVisible()
s.show('Motion')
assert not s.left.isVisible() and not s.right.isVisible()
QTest.keyClick(desk, Qt.Key_Tab)
assert s.left.isVisible() and s.right.isVisible()
# Tab in a text field moves focus instead of collapsing; the Library workspace shows the library panel.
s.show('Library')
assert desk.library.isVisible()
desk.library.query.setFocus()
QTest.keyClick(desk.library.query, Qt.Key_Tab)
assert not s.collapsed and s.left.isVisible()
s.show('Film Lab')
assert not desk.library.isVisible()

# Status area: histogram toggle, resolution, playback rate and renderer.
s.histogram.click()
assert not desk.scopes.isVisible()
s.histogram.click()
assert desk.scopes.isVisible()
assert s.resolution.text() == '—' and s.rate.text() == 'Still'
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)/'in.png'
    Image.new('RGB', (64, 48), 'gray').save(path)
    desk.load(str(path))
    assert s.resolution.text() == '64 × 48' and s.rate.text() == 'Still'
    clip = str(Path(tmp)/'in.mp4')
    sp.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=160x90:rate=25', '-t', '0.5', '-c:v', 'libx264',
            '-pix_fmt', 'yuv420p', clip], check=True)
    desk.load(clip)
    assert s.resolution.text() == '160 × 90' and s.rate.text() == 'Playback 12 fps  /  source 25 fps'
    desk.stop()
assert desk.backend.text() and desk.backend.parentWidget() is s.histogram.parentWidget()

# Existing shortcuts still reach their buttons.
before = desk.compare.isChecked()
QTest.keyClick(desk, Qt.Key_B)
QTest.qWait(250)  # button shortcuts use animateClick
assert desk.compare.isChecked() != before
desk.close()
print('PASS workspaces, sidebar registration, Tab collapse, status area, theme, shortcuts')
