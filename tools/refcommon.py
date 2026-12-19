"""Reference files for the 2.0 C++ port: <base>.raw (little-endian float32 RGB, HxWx3) plus
<base>.json {width, height, stage, seed, frame, settings}. Read by core/image.cpp."""
import json
import sys
from pathlib import Path
import numpy as np

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))  # import the 1.0 modules of this tree
SEED = 3481  # 1.0 base seed (engine.render, filmcore.process)


def grade(p):
    """Flatten a 1.0 grade dict into 2.0 Settings: numbers and strings, plus the resolved stock
    profile as profile.* (cube path relative to the repository root)."""
    import stocks
    out = {k: v for k, v in p.items() if isinstance(v, (bool, int, float, str))}
    key = stocks.ids[p.get('Stock', 0)]
    if key:
        r = stocks.profiles[key]
        if key.startswith('USER_') or stocks.private and key in stocks.private.profiles:
            raise ValueError('Reference grades use built-in stocks only')
        out.update({'profile.cube': r['cube'], 'profile.category': r.get('category', ''),
                    'profile.is_bw': bool(r.get('is_bw', False)), 'profile.iso': r.get('iso', 200),
                    'profile.grain_coeff': r.get('grain_coeff', 1),
                    'profile.halation_radius': r.get('halation_radius', 80)})
        out.update(zip(('profile.halation_red', 'profile.halation_green', 'profile.halation_blue'),
                       r.get('halation_rgb', [1, .35, .12])))
    return out


def write(base, image, stage, settings, seed=SEED, frame=0):
    image = np.ascontiguousarray(image, dtype='<f4')
    assert image.ndim == 3 and image.shape[2] == 3 and np.isfinite(image).all()
    base = Path(base)
    base.parent.mkdir(parents=True, exist_ok=True)
    image.tofile(base.with_suffix('.raw'))
    side = dict(width=image.shape[1], height=image.shape[0], stage=stage, seed=seed, frame=frame, settings=settings)
    base.with_suffix('.json').write_text(json.dumps(side, indent=1, sort_keys=True) + '\n')


def chart(x=1404, y=520, w=128, h=96):
    """A w x h crop of Test_chart.png as display float32. Default: gradient highlights over dark."""
    from PIL import Image
    with Image.open(ROOT / 'Test_chart.png') as im:
        return np.asarray(im.convert('RGB').crop((x, y, x + w, y + h)), dtype=np.float32) / 255
