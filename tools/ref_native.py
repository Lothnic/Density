"""Reference outputs for the native film stage (halation, physical grain, stock cube) from the
1.0 path, filmcore.process on the CPU backend. Run ./build.sh first, then from the repo root:
  .venv/bin/python tools/ref_native.py
Writes tests/ref/native/{input,<set>}.raw/.json, read by tests/test_native.cpp."""
import os
os.environ.pop('LUMEN_PRIVATE_ASSETS', None)
import refcommon
import filmcore
import stocks
from engine import defaults, looks

OUT = refcommon.ROOT / 'tests/ref/native'


def stock(name):
    return stocks.ids.index(next(k for k, r in stocks.profiles.items() if r['display_name'] == name))


SETS = {
    # Built-in physical stock: cube, halation and grain with chroma.
    'harvest': (7, defaults | looks['Harvest 200'] | dict(Physical=1, Seed=123, Chroma=40)),
    # Reversal stock at partial mix, all halation controls, resolved dye clouds on a small gauge.
    'slide': (3, defaults | dict(Stock=stock('Clearwater 100'), Mix=60, Halation=70, Physical=1, Grain=50,
                                 Size=7, Chroma=20, Gauge=2, Crispness=30, **{
                                     'Halation threshold': 30, 'Clip boost': 50, 'Broad halo': 40,
                                     'AH backing': 20, 'Dye diffusion': 20})),
    # Monochrome stock: one grain layer, ISO override and tonal grain gains.
    'mono': (0, defaults | dict(Stock=stock('Silverpoint 100'), Physical=1, Grain=64, Seed=9, Gauge=1, **{
        'Grain ISO': 8, 'Grain shadows': 150, 'Grain midtones': 80, 'Grain highlights': 120})),
}

if __name__ == '__main__':
    assert filmcore.library(), 'Run ./build.sh first'
    x = refcommon.chart()
    refcommon.write(OUT / 'input', x, 'input', {})
    for name, (frame, p) in SETS.items():
        y = filmcore.process(x, p, frame=frame, backend='cpu', tile=512)
        refcommon.write(OUT / name, y, 'film', refcommon.grade(p), frame=frame)
        print(name, 'mean change', float(abs(y - x).mean()))
