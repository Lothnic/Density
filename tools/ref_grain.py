"""Reference outputs for the 1.0 Python classic grain (engine.render, non-physical branch) and
grain_meter.measure. From the repo root:
  .venv/bin/python tools/ref_grain.py
Writes tests/ref/grain/, read by tests/test_grain.cpp:
  input            chart crop
  <set>            engine.render(precise=True) with only grain controls set
  <set>_cells      the NumPy normal grids the render drew, layers stacked vertically (mono, then R, G, B)
  flat             a flat grey patch (118/255) with grain (statistics and grain_meter)
  meter.json       grain_meter.measure of flat, flattened to "<channel>.<field>" keys
The cells let the C++ stage reproduce the render exactly; its own noise comes from a hash."""
import json
import os
os.environ.pop('LUMEN_PRIVATE_ASSETS', None)
import refcommon
import numpy as np
from PIL import Image
import engine
import filmcore
import grain_meter
import stocks
from engine import defaults

OUT = refcommon.ROOT / 'tests/ref/grain'
filmcore.enabled = lambda: False  # physical grain is the native stage's lane; classic grain only


def stock(name):
    return stocks.ids.index(next(k for k, r in stocks.profiles.items() if r['display_name'] == name))


# name: (frame, span, grade). Mix=0 keeps the stock cube out while its grain profile applies.
SETS = {
    # Default grain controls, Seed 0 (1.0 reuses the frame generator after its flicker draw).
    'default': (3, 0, defaults | dict(Grain=32, Size=4)),
    # Stock profile with ISO override, chroma, gauge, all response controls, proxy span.
    'chroma': (5, 512, defaults | dict(Stock=stock('Lamplight 500T'), Mix=0, Grain=70, Size=7, Chroma=40, Seed=123,
                                       Gauge=3, Crispness=30, **{'Grain ISO': 8, 'Dye diffusion': 20,
                                       'Grain shadows': 150, 'Grain midtones': 80, 'Grain highlights': 120})),
    # Extremes: one cell per pixel, full chroma, zero shadow gain, maximum diffusion.
    'fine': (0, 0, defaults | dict(Grain=100, Size=1, Chroma=100, Seed=9999, Gauge=4, **{
        'Dye diffusion': 100, 'Grain shadows': 0, 'Grain midtones': 200, 'Grain highlights': 200})),
    # Extremes: largest cells on Super 8, full crispness.
    'coarse': (2, 0, defaults | dict(Stock=stock('Homereel 50'), Mix=0, Grain=100, Size=10, Seed=1, Gauge=3,
                                     Crispness=100)),
}


class Recorder:
    """Wraps a NumPy generator and keeps every 2-D standard_normal draw (the grain grids)."""
    def __init__(self, g, log):
        self.g, self.log = g, log

    def standard_normal(self, shape, **k):
        n = self.g.standard_normal(shape, **k)
        if len(shape) == 2:
            self.log.append(n)
        return n

    def __getattr__(self, name):
        return getattr(self.g, name)


def render(x, p, frame, span):
    log, make = [], np.random.default_rng
    np.random.default_rng = lambda seed: Recorder(make(seed), log)
    try:
        im = Image.fromarray(np.round(x * 255).astype('uint8'))
        return engine.render(im, p, frame, precise=True, span=span), log
    finally:
        np.random.default_rng = make


if __name__ == '__main__':
    x = refcommon.chart()
    refcommon.write(OUT / 'input', x, 'input', {})
    for name, (frame, span, p) in SETS.items():
        y, cells = render(x, p, frame, span)
        settings = refcommon.grade(p) | {'span': span}
        refcommon.write(OUT / name, y, 'grain', settings, frame=frame)
        stack = np.concatenate(cells)[..., None].repeat(3, 2)
        refcommon.write(OUT / (name + '_cells'), stack, 'cells', {'layers': len(cells)}, frame=frame)
        print(name, 'grid', cells[0].shape, 'layers', len(cells), 'mean change', float(abs(y - x).mean()))
    flat = np.full((96, 128, 3), 118 / 255, np.float32)
    p = defaults | dict(Grain=70, Size=5, Gauge=3, Chroma=30, Seed=77)  # cells ~2.6 px: real correlation
    y, _ = render(flat, p, 0, 0)
    refcommon.write(OUT / 'flat', y, 'grain', refcommon.grade(p))
    m = grain_meter.measure(y.astype(np.float64) * 255)
    meter = {}
    for ch, v in m['channels'].items():
        for k in ('mean', 'rms', 'trend_span', 'clipped_fraction'):
            meter[f'{ch}.{k}'] = v[k]
        for axis in 'xy':
            for lag, c in zip(grain_meter.LAGS, v['acf_' + axis]):
                meter[f'{ch}.acf_{axis}.{lag}'] = c
    meter.update({'corr.' + k: v for k, v in m['correlation'].items()})
    (OUT / 'meter.json').write_text(json.dumps(meter, indent=1, sort_keys=True) + '\n')
    print('flat rms', m['channels']['G']['rms'])
