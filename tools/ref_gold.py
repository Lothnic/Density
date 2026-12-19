"""Reference outputs for the Gold 200 physical renderer (1.0 gold_physics.render, Renderer 1).
Run from the repository root with the 1.0 venv:  .venv/bin/python tools/ref_gold.py [--mass]
Writes tests/ref/gold/{input,<set>}.raw/.json, read by tests/test_gold.cpp.
--mass prints gold_physics.MASS as the C++ table in core/film/gold.cpp."""
import sys
import refcommon
import gold_physics as g
from filmcore import GATES

OUT = refcommon.ROOT / 'tests/ref/gold'
BASE = dict(Renderer=1, Exposure=0, Mix=100, Grain=0, Halation=0, **{
    'AH backing': 0, 'Push pull': 0, 'Gauge': 0, 'Illuminant': 65, 'Dev time': 100, 'Dev temp': 38,
    'Size': 4, 'Discrete sites': False, 'Seed': 0})
SETS = {
    # Every deterministic branch: ev, illuminant, halation blur, push, development, partial mix.
    'colour': BASE | dict(Exposure=5, Mix=80, Halation=60, Gauge=3, Illuminant=52, **{
        'AH backing': 25, 'Push pull': 1, 'Dev time': 110, 'Dev temp': 36}),
    # Stochastic grain, variance path and discrete binomial path (matched statistically).
    'grain': BASE | dict(Grain=60, Seed=7, Gauge=3),
    # Nominal colour path (exposure, latent mean, scanner inversion, shoulder); grain baseline.
    'nograin': BASE | dict(Gauge=3),
    'discrete': BASE | dict(Grain=60, Seed=7, Gauge=3, **{'Discrete sites': True}),
}


def render(x, p):
    return g.render(x, ev=p['Exposure'] / 10, mix=p['Mix'] / 100, grain=p['Grain'] / 100,
                    halo=p['Halation'] / 100 * (1 - p['AH backing'] / 100), push=p['Push pull'],
                    seed=refcommon.SEED + p['Seed'], gate=GATES[p['Gauge']], kelvin=100 * p['Illuminant'],
                    time_pct=p['Dev time'], temp_c=p['Dev temp'], size=p['Size'], discrete=p['Discrete sites'])


if __name__ == '__main__':
    if '--mass' in sys.argv:
        for r in g.MASS:
            print('    {%s},' % ', '.join('%.9gf' % v for v in r))
        sys.exit()
    x = refcommon.chart()
    refcommon.write(OUT / 'input', x, 'input', {})
    for name, p in SETS.items():
        y = render(x, p)
        refcommon.write(OUT / name, y, 'gold', p)
        print(name, 'mean change', float(abs(y - x).mean()))
