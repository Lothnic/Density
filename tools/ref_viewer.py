"""Viewer references from 1.0: scopes.histogram and Scope readouts, and inspector.Inspector crop,
RMS, metrics and difference pixels (redraw/move_crop run on a stand-in dialog with 1.0's pane size).
Run from the repository root: .venv/bin/python tools/ref_viewer.py"""
import json
import os
from types import SimpleNamespace

import refcommon  # noqa: F401  (puts the 1.0 modules on the path)
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
import numpy as np
from PIL import Image
from PyQt5.QtGui import QImage
from PyQt5.QtWidgets import QApplication

OUT = refcommon.ROOT / 'tests/ref/viewer'
OUT.mkdir(parents=True, exist_ok=True)
app = QApplication([])
import scopes
from inspector import Inspector
from preview import to_qimage

out = {'scopes': [], 'inspector': []}

# Scopes: the chart and an odd-width noise image (Qt pads its rows).
noise = Image.fromarray(np.random.default_rng(5).integers(0, 256, (23, 37, 3), dtype='uint8'))
noise.save(OUT / 'noise.png')
for name in ('Test_chart.png', 'tests/ref/viewer/noise.png'):
    q = QImage(str(refcommon.ROOT / name))
    bins, ends = scopes.histogram(q)
    scope = scopes.Scope()
    scope.set_image(q)
    texts = []
    for i in range(4):
        scope.channels.button(i).click()
        texts.append(scope.stats.text())
    scope.readout(200)
    texts.append(scope.stats.text())
    out['scopes'].append(dict(image=name, bins=bins.tolist(), low=ends[0], high=ends[1], readouts=texts))

# Inspector crop maths on two 8-bit renders: a smooth image and the same with noise added.
y, x = np.mgrid[0:330, 0:421]
a = np.stack([x * 255 // 420, y * 255 // 329, (x + y) % 256], -1).astype('uint8')
b = np.clip(a + np.random.default_rng(9).integers(-20, 21, a.shape), 0, 255).astype('uint8')
Image.fromarray(a).save(OUT / 'pair0.png')
Image.fromarray(b).save(OUT / 'pair1.png')


class PaneStub:
    def __init__(self): self.shown = None
    def devicePixelRatioF(self): return 1.0
    def width(self): return 352
    def height(self): return 276
    def show_pixels(self, pixels, zoom): self.shown = pixels


d = SimpleNamespace(pair=(Image.fromarray(a), Image.fromarray(b)), views=[PaneStub(), PaneStub()],
                    center=[421 / 2, 330 / 2], right_title=SimpleNamespace(setText=lambda t: setattr(d, 'title', t)),
                    metrics=SimpleNamespace(setText=lambda t: setattr(d, 'text', t)))
d.zoom = SimpleNamespace(value=1, currentIndex=lambda: d.zoom.value)
d.difference = SimpleNamespace(value=False, isChecked=lambda: d.difference.value)
d.redraw = lambda: Inspector.redraw(d)
steps = [('zoom', 0), ('zoom', 1), ('zoom', 2), ('pan', [33, -17]), ('pan', [7.5, 3.25]), ('difference', True),
         ('zoom', 1), ('pan', [-99999, 99999]), ('zoom', 2), ('pan', [99999, -99999])]
for op, arg in steps:
    if op == 'zoom':
        d.zoom.value = arg
        d.redraw()
    elif op == 'difference':
        d.difference.value = arg
        d.redraw()
    else:
        Inspector.move_crop(d, *arg)
    out['inspector'].append(dict(op=op, arg=arg, box=list(d.box), rms=d.rms, metrics=d.text, title=d.title,
                                 centre=list(map(float, d.center))))
Image.fromarray(d.views[1].shown).save(OUT / 'difference.png')  # right pane after the last step
(OUT / 'viewer.json').write_text(json.dumps(out) + '\n')
print('wrote', OUT)
