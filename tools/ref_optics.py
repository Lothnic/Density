"""Reference outputs for the optics stage (vintage lens, lab.diffuse, straylight, bloom with the
Python halation, vignette, acutance) from 1.0 engine.render. Run from the repo root:
  .venv/bin/python tools/ref_optics.py
engine.render runs for real; the stage's input is taken where hsl.apply returns and its output
where lab.age is called, so the references are exactly the 1.0 code between the two.
Writes tests/ref/optics/{input,wide_input,<set>}.raw/.json, read by tests/test_optics.cpp."""
import os
os.environ.pop('LUMEN_PRIVATE_ASSETS', None)
import numpy as np
from PIL import Image
import refcommon
import engine
import hsl
import lab
import stocks
from engine import defaults

OUT = refcommon.ROOT / 'tests/ref/optics'
GOLD = stocks.ids.index('GOLD_200')  # Renderer 1 (the only path with Python halation) requires it
SIM = dict(Renderer=1, Stock=GOLD)

SETS = {
    # name: (frame, grade, crop)
    'lens': (0, {'Vintage Lens': 100, 'Vignette': 100, 'Acutance': 50}, None),
    'mist': (0, dict(Filter=1), None),
    # Untinted parts (glow *= tint), strongest filter, warm extreme; bloom weights by the pre-filter luma.
    'cinebloom': (0, {'Filter': 5, 'Strength': 80, 'Filter warmth': 20, 'Bloom': 50}, None),
    'leak': (12, {'Leak': 100, 'Leak warmth': -20, 'Leak spread': 40, 'Roll': 7}, None),
    'burn': (3, {'Burn': 100, 'Burn warmth': 20, 'Burn reach': 40, 'Leak': 30, 'Leak spread': 4, 'Roll': 999999}, None),
    'bloom': (0, dict(Bloom=100), None),
    'halation': (0, SIM | {'Halation': 100, 'Bloom': 30, 'Halation threshold': 30, 'Clip boost': 50,
                           'Broad halo': 40, 'AH backing': 20, 'Gauge': 2}, None),
    'halation_max': (5, SIM | {'Halation': 100, 'Halation threshold': 95, 'Clip boost': 100,
                               'Broad halo': 100, 'Gauge': 3}, None),
    # Long side over 800: the bloom downscale and the lab.blur downscale both run.
    'wide': (1, SIM | {'Filter': 3, 'Bloom': 60, 'Halation': 50, 'Broad halo': 50, 'Vintage Lens': 50,
                       'Leak': 50, 'Vignette': 30}, (300, 540, 1000, 12)),
}


class Stop(Exception):
    pass


def run(im, p, frame):
    """(input, output) of the optics block inside engine.render."""
    seen = {}
    apply, age = hsl.apply, lab.age

    def start(x, q):
        seen['in'] = apply(x, q).copy()
        return seen['in'].copy()

    def stop(x, q, r):
        seen['out'] = x.copy()
        raise Stop

    hsl.apply, lab.age = start, stop
    try:
        engine.render(im, p, frame)
    except Stop:
        pass
    finally:
        hsl.apply, lab.age = apply, age
    return seen['in'], seen['out']


def crop(x, y, w, h):
    with Image.open(refcommon.ROOT / 'Test_chart.png') as im:
        return im.convert('RGB').crop((x, y, x + w, y + h))


if __name__ == '__main__':
    chart = crop(1404, 520, 128, 96)  # refcommon.chart()
    first = None
    for name, (frame, q, box) in SETS.items():
        p = defaults | q
        x, y = run(crop(*box) if box else chart, p, frame)
        if box:
            refcommon.write(OUT / 'wide_input', x, 'input', {})
        elif first is None:
            first = x
            refcommon.write(OUT / 'input', x, 'input', {})
        else:
            assert np.array_equal(first, x)
        refcommon.write(OUT / name, y, 'optics', refcommon.grade(p), frame=frame)
        print(f'{name:14s} mean change {float(abs(y - x).mean()):.4f}  max {float(y.max()):.3f}')
