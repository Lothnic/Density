"""References for lumen-cli grain_meter (tests/test_batch.cpp): two 8-bit RGB noise patches, a
16-bit grey PNG and a uint16 .npy, and 1.0 grain_meter.compare on both pairs."""
import json

import refcommon  # noqa: F401  (1.0 modules on the path)
import numpy as np
from PIL import Image

import grain_meter

OUT = refcommon.ROOT / 'tests/ref/cli'
r = np.random.default_rng(3)
for name, sd in (('meter_a.png', 6), ('meter_b.png', 9)):
    Image.fromarray(np.clip(128 + r.normal(0, sd, (80, 72, 3)), 0, 255).astype('uint8')).save(OUT / name)
Image.fromarray(np.clip(30000 + r.normal(0, 900, (72, 80)), 0, 65535).astype('uint16')).save(OUT / 'meter_g.png')
np.save(OUT / 'meter_g.npy', np.clip(30000 + r.normal(0, 1200, (72, 80)), 0, 65535).astype('uint16'))
reports = {'rgb': grain_meter.compare(OUT / 'meter_a.png', OUT / 'meter_b.png', (4, 8, 64, 64)),
           'grey': grain_meter.compare(OUT / 'meter_g.png', OUT / 'meter_g.npy')}
(OUT / 'meter.json').write_text(json.dumps(reports, indent=1, allow_nan=False) + '\n')
