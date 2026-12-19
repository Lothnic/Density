"""Reference outputs for frames.py, temporal.py, tube.py and lab.damage from the 1.0 path.
From the repo root: .venv/bin/python tools/ref_frames.py
Writes tests/ref/frames/*.raw/.json, read by tests/test_frames.cpp. Sets named *_stat use NumPy
randomness that 2.0 replaces with a counter hash; the test compares their statistics only."""
import numpy as np
from PIL import Image
import refcommon
import frames
import lab
import temporal
from engine import defaults
from tube import Target

OUT = refcommon.ROOT / 'tests/ref/frames'


def pil(x):
    return Image.fromarray(np.clip(x * 255 + .5, 0, 255).astype('uint8'))


def flt(im):
    return np.asarray(im, dtype=np.float32) / 255


FRAMES = {
    'gate': dict(**{'Frame style': 1, 'Gate glow': 40, 'Gate softness': 50, 'Frame corners': 10}),
    'sprockets': dict(**{'Frame style': 2, 'Hole glow': 60, 'Hole warmth': 50, 'Frame border': -30,
                         'Frame corners': 20, 'Gate glow': 20}),
    'super8': dict(**{'Frame style': 3, 'Gate leaks': 60, 'Hole glow': 30, 'Hole warmth': 100,
                      'Frame border': 60, 'Gate softness': 100, 'Frame corners': 50}),
    'portrait': {'Frame style': 2},
    'instant': {'Frame style': 4, 'Instant sheen': 50},
    'rough_stat': {'Frame style': 1, 'Gate roughness': 100, 'Seed': 4},
    'super8_stat': {'Frame style': 3, 'Gate flicker': 100, 'Hole glow': 50, 'Seed': 2},
    'instant_stat': {'Frame style': 4, 'Instant texture': 100, 'Instant chemistry': 100,
                     'Instant scratches': 30, 'Instant margin': 20, 'Seed': 8},
}

if __name__ == '__main__':
    # Sizes keep the lane under 2 MB: frames on 96x72 (portrait 72x96), the rest on 64x48.
    x = refcommon.chart(w=96, h=72)
    tall = refcommon.chart(w=72, h=96)
    refcommon.write(OUT / 'input', x, 'input', {})
    refcommon.write(OUT / 'input_tall', tall, 'input', {})
    for name, q in FRAMES.items():
        p = defaults | q
        src = tall if name == 'portrait' else x
        refcommon.write(OUT / name, flt(frames.apply(pil(src), p, frame=5)), 'frames', refcommon.grade(p), frame=5)

    x = refcommon.chart(w=64, h=48)
    refcommon.write(OUT / 'input_small', x, 'input', {})
    # temporal: dust and scratches as engine.render calls them with a film clock.
    p = defaults | {'Dust': 100, 'Film fps': 24, 'Dust life': 6, 'Seed': 5}
    refcommon.write(OUT / 'dust_stat', flt(temporal.dust(pil(x), p, 10)), 'dust', refcommon.grade(p), frame=10)
    p = defaults | {'Scratches': 100, 'Scratch drift': 50, 'Seed': 7}
    refcommon.write(OUT / 'scratches_stat', flt(temporal.scratches(pil(x), p, 12)), 'scratches', refcommon.grade(p), frame=12)
    # Weave: engine.render's transform for the offsets 1.0 draws (stored as weave.a/b).
    for name, frame, q in [('weave', 9, {'Weave': 100, 'Jitter': 60, 'Breathing': 80, 'Film fps': 24, 'Seed': 3}),
                           ('weave_plain', 40, {'Weave': 30, 'Film fps': 24})]:
        p = defaults | q
        w, h = x.shape[1], x.shape[0]
        m = p['Weave'] * .00008
        a, b = temporal.weave(p, frame, m)
        z = p['Breathing'] * .00016 * (1 + np.sin(frame * .095)); j = p['Jitter'] * .00008
        out = pil(x).transform((w, h), Image.Transform.AFFINE, (1 - 2 * m - 2 * z, 0, (a + z) * w, 0, 1 - 2 * m - 2 * j - 2 * z,
                               (b + z + j * (1 + np.sin(frame * 1.72))) * h), Image.Resampling.BILINEAR)
        refcommon.write(OUT / name, flt(out), 'weave', refcommon.grade(p) | {'weave.a': float(a), 'weave.b': float(b)}, frame=frame)

    # tube: one fresh read (engine.render), then a target carried over reads as video export does.
    p = defaults | {'Renderer': 2}
    refcommon.write(OUT / 'tube', flt(Target().read(pil(x), p)), 'tube', refcommon.grade(p))
    p = defaults | {'Renderer': 2, 'Tube EV': 15, 'Traps': 100, 'Fatigue': 100, 'Beam': 0}
    t = Target()
    for i, dt in enumerate([1 / 24, 1 / 24, .1]):
        refcommon.write(OUT / f'tube_seq{i}', flt(t.read(pil(x), p, dt)), 'tube', refcommon.grade(p) | {'dt': dt})
    wide = np.repeat(np.linspace(0, 1, 1000, dtype='f')[None, :, None], 24, axis=0)[:8] * np.array([1, .7, .4], dtype='f')
    refcommon.write(OUT / 'input_wide', wide, 'input', {})
    p = defaults | {'Renderer': 2, 'Tube EV': 10}
    refcommon.write(OUT / 'tube_wide', flt(Target().read(pil(wide), p)), 'tube', refcommon.grade(p))

    # lab.damage as engine.render calls it (stock 0: no profile; Grain ISO overrides the speed).
    for name, q in [('damage', {'Years': 30, 'Storage': 2, 'Texture': 20, 'Mottle': 0, 'Edge Fog': 0}),
                    ('damage_iso', {'Years': 8, 'Character': 1, 'Grain ISO': 16, 'Mottle': 0, 'Edge Fog': 0}),
                    ('damage_stat', {'Years': 50, 'Storage': 2, 'Roll': 3})]:
        p = defaults | q
        r = {'iso': 50 * p['Grain ISO']} if p['Grain ISO'] else {}
        refcommon.write(OUT / name, np.asarray(lab.damage(x, p, r), dtype='f'), 'damage', refcommon.grade(p))
    print('wrote', OUT)
