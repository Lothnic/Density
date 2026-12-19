"""Reference outputs for the tonal path (exposure through HSL, and saturation) from 1.0.
From the repo root:  .venv/bin/python tools/ref_tone.py
Writes tests/ref/tone/*, read by tests/test_tone.cpp.

render_*: engine.render(precise=True) on the chart. Every other module stays at its default,
  so the output is the tonal path plus saturation, clipped to [0, 1].
curves_*, hsl_*: curves.apply / hsl.apply on a synthetic hue sweep that reaches outside [0, 1].
flicker.json: statistics of the 1.0 flicker draw (NumPy generator, matched statistically)."""
import json
import numpy as np
import refcommon
import curves
import hsl
import temporal
from engine import defaults, render
from PIL import Image

OUT = refcommon.ROOT / 'tests/ref/tone'
CURVE = {f'Curve {c} {v}': 0 for c in curves.CHANNELS for v in curves.ANCHORS}

RENDER = {
    'render_defaults': {},
    'render_look': dict(Exposure=4, Warmth=26, Contrast=14, Shadows=12, Highlights=-18, Midtones=10, Tint=-12,
                        Vibrance=25, Saturation=12, Fade=9, **{'Curve Master 64': -10, 'Curve Master 192': 12,
                                                              'Curve Red 128': 8, 'Orange Hue': 10, 'Blue Saturation': -40}),
    'render_high': dict(Exposure=30, Warmth=100, Shadows=100, Highlights=-100, Midtones=100, Whites=-100, Blacks=100,
                        Tint=-100, Vibrance=100, Push=16, Flash=100, Analogize=200, Contrast=100, Fade=100, Saturation=100,
                        **{'Curve Master 64': 60, 'Curve Master 128': -128, 'Curve Green 192': 63, 'Curve Blue 64': -64,
                           'Red Hue': 60, 'Yellow Saturation': 100, 'Aqua Lightness': -100, 'Purple Hue': -60}),
    'render_low': dict(Exposure=-30, Warmth=-100, Shadows=-100, Highlights=100, Midtones=-100, Whites=100, Blacks=-100,
                       Tint=100, Vibrance=-100, Push=5, Contrast=-100, Saturation=-100, Analogize=60,
                       **{'Curve Red 64': 120, 'Curve Red 192': -150, 'Green Lightness': 100, 'Magenta Saturation': -100}),
}
CURVES = {
    'curves_mixed': {'Curve Master 64': 30, 'Curve Master 128': 20, 'Curve Red 192': -40, 'Curve Blue 64': 50},
    # Inversions between anchors and a channel with no master.
    'curves_invert': {'Curve Green 64': 191, 'Curve Green 128': -128, 'Curve Green 192': -192, 'Curve Blue 128': 127},
}
HSL = {
    'hsl_mixed': {'Red Hue': 20, 'Orange Saturation': 40, 'Yellow Lightness': -30, 'Aqua Hue': -15, 'Blue Saturation': -60,
                  'Magenta Lightness': 25},
    'hsl_extreme': {f'{b} {a}': (60 if a == 'Hue' else 100) * (1 if i % 2 else -1)
                    for i, b in enumerate(hsl.bands) for a in hsl.axes},
}


def sweep(w=128, h=96):
    """Hue across, saturation and value down; the last quarter of rows spans -0.15..1.15."""
    hue = np.linspace(0, 6, w, endpoint=False, dtype='f')[None, :]
    t = np.linspace(0, 1, h, dtype='f')[:, None]
    k = np.stack([np.remainder(hue + o, 6) for o in (0, 4, 2)], axis=2)
    tri = np.clip(np.minimum(k, 4 - k), 0, 1)
    x = (1 - t[..., None] * tri) * (.15 + .85 * (1 - t[..., None] * .3))
    x[3 * h // 4:] = x[3 * h // 4:] * 1.3 - .15
    x[0, :8] = [.5, .5, .5]  # neutral
    return x.astype('f')


def flicker_stats():
    legacy = np.array([np.random.default_rng(3481 + e).normal() for e in range(4000)])
    film = np.array([temporal.flicker({'Seed': 5}, e) for e in range(4000)])
    lag = lambda v, k: float(np.corrcoef(v[:-k], v[k:])[0, 1])
    return {'legacy_mean': float(legacy.mean()), 'legacy_sd': float(legacy.std()), 'legacy_lag1': lag(legacy, 1),
            'film_mean': float(film.mean()), 'film_sd': float(film.std()), 'film_lag1': lag(film, 1), 'film_lag3': lag(film, 3)}


if __name__ == '__main__':
    x = refcommon.chart()
    refcommon.write(OUT / 'input', x, 'input', {})
    im = Image.fromarray((x * 255 + .5).astype('uint8'))
    for name, change in RENDER.items():
        p = defaults | change
        y = render(im, p, precise=True) if change else x
        refcommon.write(OUT / name, y, 'tone', refcommon.grade(p))
        print(name, 'mean change', float(abs(y - x).mean()))
    s = sweep()
    refcommon.write(OUT / 'sweep', s, 'input', {})
    for name, change in CURVES.items():
        y = curves.apply(s, CURVE | change)
        refcommon.write(OUT / name, y, 'curves', CURVE | change)
        print(name, 'mean change', float(abs(y - s).mean()))
    for name, change in HSL.items():
        y = hsl.apply(s, change)
        refcommon.write(OUT / name, y, 'hsl', change)
        print(name, 'mean change', float(abs(y - s).mean()))
    (OUT / 'flicker.json').write_text(json.dumps(flicker_stats(), indent=1, sort_keys=True) + '\n')
