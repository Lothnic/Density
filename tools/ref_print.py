"""Reference outputs for expired stock (lab.age, lab.damage), prints and viewing modes (lab.finish),
saturation and the 8-bit encode of 1.0 engine.render. From the repo root:
  .venv/bin/python tools/ref_print.py
Writes tests/ref/print/{input,<set>}.raw/.json and stats.json, read by tests/test_print.cpp.
Mottle and edge fog draw from NumPy's generator, so they are checked by statistics over many rolls."""
import json
import numpy as np
from PIL import Image
import refcommon
import lab
import stocks
from engine import defaults, to_image

OUT = refcommon.ROOT / 'tests/ref/print'


def stock(name):
    return stocks.ids.index(next(k for k, r in stocks.profiles.items() if r['display_name'] == name))


def profile(p):
    """The stock profile dict engine.render passes to lab.age (r), and to lab.damage after Grain ISO."""
    key = stocks.ids[p['Stock']]
    r = stocks.profiles.get(key, {})
    return r, (r | dict(iso=50 * p['Grain ISO']) if p['Grain ISO'] else r)


def saturation(x, p):  # engine.render, after Python grain
    grey = (x[:, :, 0] * .2126 + x[:, :, 1] * .7152 + x[:, :, 2] * .0722)[:, :, None]
    return grey + (x - grey) * (1 + p['Saturation'] / 100)


def g(**kw):
    return defaults | {k.replace('_', ' '): v for k, v in kw.items()}


# name: (stage, grade). Stage names match the C++ Stage::name().
SETS = {
    'age_warm': ('age', g(Years=15)),
    'age_hot_teal': ('age', g(Years=50, Storage=2, Character=1, Lab_correction=1, Stock=stock('Attic 400'))),
    'age_mono': ('age', g(Years=30, Storage=0, Character=2, Stock=stock('Silverpoint 100'))),
    'damage_texture': ('damage', g(Years=40, Storage=2, Texture=20, Mottle=0, Edge_Fog=0, Grain_ISO=16)),
    'cinema_warm': ('print', g(Output=1, Paper=1, Print_exposure=40, Print_contrast=40)),
    'cinema_contrast': ('print', g(Output=1, Paper=2, Print_exposure=-40, Print_contrast=120)),
    'darkroom_hard': ('print', g(Output=2, Grade=10, Paper_warmth=-20, Shadow_toner=0, Highlight_toner=3,
                                 Shadows_tone=50, Highlights_tone=50)),
    'darkroom_soft': ('print', g(Output=2, Grade=0, Paper_warmth=20, Shadow_toner=1, Highlight_toner=2,
                                 Shadows_tone=25, Highlights_tone=40)),
    'scanner': ('print', g(Output=3, White_point=80, Black_point=20, Sharpen=40)),
    'optical': ('print', g(Output=4)),
    'led': ('print', g(Output=5, White_point=90, Sharpen=10)),
    'projector': ('print', g(Output=6, Black_point=10, Sharpen=20)),
    'saturation': ('saturation', g(Saturation=-60)),
}

# Statistics of the random damage terms: out(roll) - out(term off), pooled over ROLLS rolls.
ROLLS = 64
STATS = {'mottle': g(Years=15, Texture=0, Mottle=20, Edge_Fog=0),
         'edge': g(Years=15, Texture=0, Mottle=0, Edge_Fog=20)}


def stats(fields):
    n = np.stack(fields).astype('f8')
    corr = lambda a, b: float(np.corrcoef(a.ravel(), b.ravel())[0, 1])
    return dict(mean=float(n.mean()), std=float(n.std()),
                corr_x=corr(n[:, :, :-4], n[:, :, 4:]), corr_y=corr(n[:, :-4], n[:, 4:]))


def apply(stage, x, p):
    r, rd = profile(p)
    if stage == 'age': return lab.age(x, p, r)
    if stage == 'damage': return lab.damage(x, p, rd)
    if stage == 'print': return lab.finish(x, p)
    return saturation(x, p)


if __name__ == '__main__':
    with Image.open(refcommon.ROOT / 'Test_chart.png') as im:
        # Whole chart: grey steps, spectrum, patches, radial detail and highlights.
        x = np.asarray(im.convert('RGB').resize((96, 72), Image.Resampling.LANCZOS), dtype=np.float32) / 255
    refcommon.write(OUT / 'input', x, 'input', {})
    for name, (stage, p) in SETS.items():
        y = apply(stage, x, p)
        refcommon.write(OUT / name, y, stage, refcommon.grade(p))
        print(name, 'mean change', float(abs(y - x).mean()))
    # Encode: 8-bit to_image of an out-of-range image; precise renders clip instead.
    wide = x * 1.4 - .2
    refcommon.write(OUT / 'encode_in', wide, 'input', {})
    refcommon.write(OUT / 'encode', np.asarray(to_image(wide), dtype=np.float32) / 255, 'encode', {})
    # lab.blur with sigma > 3 takes the PIL resize path.
    refcommon.write(OUT / 'blur', lab.blur(x, 4.5), 'blur', {'sigma': 4.5})
    out = {}
    for name, p in STATS.items():
        base = lab.damage(x, p | {'Mottle': 0, 'Edge Fog': 0}, profile(p)[1])
        out[name] = stats([lab.damage(x, p | {'Roll': roll}, profile(p)[1]) - base for roll in range(ROLLS)])
    (OUT / 'stats.json').write_text(json.dumps(out, indent=1, sort_keys=True) + '\n')
    print(json.dumps(out))
