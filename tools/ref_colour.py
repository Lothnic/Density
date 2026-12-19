"""Reference outputs for colour.py (input/output transforms, ICC profiles, video tags).
Run from the repo root: .venv/bin/python tools/ref_colour.py
Writes tests/ref/colour/{input,in_<space>,out_<space>}.raw/.json, <space>.icc and strings.json,
read by tests/test_colour.cpp."""
import colorsys
import json
import numpy as np
from PIL import Image
import refcommon
import colour
from engine import defaults

OUT = refcommon.ROOT / 'tests/ref/colour'


def chart():
    """8-bit levels: hue sweeps at full and half saturation over value, a grey ramp and pure 0/255,
    so every space hits out-of-gamut clipping and both ends of the transfer curves."""
    h, w = 96, 128
    x = np.zeros((h, w, 3))
    for j in range(h):
        for i in range(w):
            band = j * 4 // h
            v = (j % (h // 4) + 1) / (h // 4)
            x[j, i] = (i / (w - 1),) * 3 if band == 3 else colorsys.hsv_to_rgb(i / w, (1, .5, 1)[band], v ** (1, 1, 2)[band])
    x[:, :4] = 0
    x[:, -4:] = 1
    return (x * 255 + .5).astype('uint8')


def safe(name):
    return name.replace(' ', '_').replace('.', '')


if __name__ == '__main__':
    a = chart()
    im = Image.fromarray(a)
    refcommon.write(OUT / 'input', a / 255, 'input', {})
    # Defaults are the identity for both directions; every other space is one set per direction.
    for i, name in enumerate(colour.INPUTS[1:], 1):
        p = defaults | {'Input space': i}
        y = np.asarray(colour.to_working(im, p), 'f') / 255
        refcommon.write(OUT / f'in_{safe(name)}', y, 'colour.to_working', refcommon.grade(p))
    for i, name in enumerate(colour.OUTPUTS[1:], 1):
        p = defaults | {'Output space': i}
        y = np.asarray(colour.to_output(im, p), 'f') / 255
        refcommon.write(OUT / f'out_{safe(name)}', y, 'colour.to_output', refcommon.grade(p))
    for name in colour.OUTPUTS:
        (OUT / f'{safe(name)}.icc').write_bytes(colour.icc(name))
    strings = {f'video{i}': colour.video_filter({'Output space': i}) for i in range(len(colour.OUTPUTS))}
    strings |= {f'describe{i}{j}': colour.describe({'Input space': i, 'Output space': j})
                for i in range(len(colour.INPUTS)) for j in range(len(colour.OUTPUTS))}
    (OUT / 'strings.json').write_text(json.dumps(strings, indent=1, ensure_ascii=False) + '\n')
