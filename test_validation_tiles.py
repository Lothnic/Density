"""Tile boundaries: the full engine output (diffusion, bloom, halation, physical grain, stock)
is bit-identical for every native tile size, on CPU and Vulkan, so no tile seams exist."""
from functools import partial
import numpy as np
from PIL import Image
import filmcore
from engine import defaults, looks, render

backends = ['cpu']
try:
    filmcore.device('vulkan'); backends.append('vulkan')
except RuntimeError as exc:
    print(f'SKIP Vulkan unavailable ({exc})')

h, w = 300, 700
x = np.random.default_rng(3).integers(0, 200, (h, w, 3), dtype=np.uint8)
# Bright bars straddle every candidate tile edge so halation and diffusion cross junctions.
for edge in (16, 64, 127, 128, 254, 256, 381, 512):
    x[:, edge-3:edge+3] = 255
    if edge < h:
        x[edge-3:edge+3] = 255
image = Image.fromarray(x)
grade = defaults | looks['Kodak Gold 200'] | dict(Physical=1, Grain=60, Size=6, Chroma=40, Seed=9,
                                                Halation=90, Bloom=30, Filter=2, Strength=80)
process = filmcore.process
try:
    for backend in backends:
        outputs = {}
        for tile in (16, 64, 127, 256, 512, 1024):
            filmcore.process = partial(process, backend=backend, tile=tile)
            outputs[tile] = np.asarray(render(image, grade, frame=17))
        whole = outputs.pop(1024)  # one tile covers the image: the seam-free reference
        assert whole.std() > 1
        for tile, out in outputs.items():
            assert np.array_equal(out, whole), (backend, tile, np.abs(out.astype(int)-whole).max())
finally:
    filmcore.process = process
print(f'PASS no tile seams through diffusion, bloom, halation and grain at 6 tile sizes on {", ".join(backends)}')
