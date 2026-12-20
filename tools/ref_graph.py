"""Graph-level references: the whole 1.0 engine.render(precise=True) on the chart crop, CPU film
core. Only modules ported to 2.0 are active (colour.to_working, tube, tonal path, optics, gold, film
stage, saturation).
Run ./build.sh first, then from the repo root:  .venv/bin/python tools/ref_graph.py
Writes tests/ref/graph/{input,<set>}.raw/.json, read by tests/test_graph.cpp."""
import os
os.environ.pop('LUMEN_PRIVATE_ASSETS', None)
os.environ['LUMEN_BACKEND'] = 'cpu'
import refcommon
import filmcore
import stocks
from engine import defaults, render
import numpy as np
from PIL import Image

OUT = refcommon.ROOT / 'tests/ref/graph'


def stock(name):
    return stocks.ids.index(next(k for k, r in stocks.profiles.items() if r['display_name'] == name))


SETS = {
    # Tone look into a colour stock with halation and physical grain, then saturation.
    'look': (3, dict(Exposure=4, Warmth=26, Contrast=14, Shadows=12, Highlights=-18, Tint=-12, Vibrance=25,
                     Saturation=12, Fade=9, Stock=stock('Clearwater 100'), Mix=80, Halation=40, Physical=1,
                     Grain=32, Size=4, Chroma=20, Seed=7, **{'Curve Master 64': -10, 'Orange Hue': 10})),
    # Non-default input space and a monochrome stock without grain.
    'space': (0, {'Input space': 1, 'Contrast': 30, 'Midtones': 20, 'Stock': stock('Silverpoint 100'),
                  'Halation': 20, 'Saturation': -20}),
    # Renderer 1: exposure, bloom and halation into the gold film model (grain off: deterministic).
    'gold': (2, {'Renderer': 1, 'Stock': stock('Harvest 200'), 'Size': 4, 'Grain': 0, 'Exposure': -5,
                 'Bloom': 30, 'Halation': 30, 'Saturation': 10}),
    # Renderer 2: tube read of a non-sRGB input space (1.0 converts inside tube.Target.read).
    'tube': (0, {'Renderer': 2, 'Input space': 1}),
    # Display P3 input with HSL and curves, which amplify to_working's 8-bit rounding on near-neutrals.
    'p3': (0, {'Input space': 2, 'Aqua Lightness': -67, 'Orange Hue': -57, 'Curve Master 64': 150 - 64}),
}

if __name__ == '__main__':
    assert filmcore.library(), 'Run ./build.sh first'
    x = refcommon.chart()
    refcommon.write(OUT / 'input', x, 'input', {})
    im = Image.fromarray((x * 255 + .5).astype('uint8'))
    for name, (frame, change) in SETS.items():
        p = defaults | change
        y = render(im, p, frame=frame, precise=True)
        if p['Renderer'] == 2:  # the tube returns an 8-bit image
            y = np.asarray(y, dtype='f') / 255
        refcommon.write(OUT / name, y, 'graph', refcommon.grade(p), frame=frame)
        print(name, 'mean change', float(abs(y - x).mean()))
