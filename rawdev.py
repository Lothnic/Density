"""Camera RAW import through rawpy (LibRaw).

LibRaw demosaics with the camera white balance and highlight clipping into 16-bit
linear camera RGB, rotated to the stored orientation. The grade keys below adjust
the camera multipliers and exposure in linear light before the display encode,
so all three at zero reproduce the developed image exactly.
"""
import os
from functools import lru_cache
import numpy as np
from PIL import Image
import lab

EXTS = ('.dng', '.cr2', '.cr3', '.nef', '.arw', '.raf', '.orf', '.rw2')
FILTER = 'Camera RAW (' + ' '.join('*' + e for e in EXTS) + ')'
controls = [('RAW exposure', -40, 40), ('RAW temp', -100, 100), ('RAW tint', -100, 100)]
KEYS = [k for k, _, _ in controls]


def is_raw(path):
    return str(path).lower().endswith(EXTS)


@lru_cache(maxsize=2)  # ponytail: two developed files per session (~150 MB each at 24 MP); raise for RAW+compare workflows
def develop(path, mtime):
    """(uint16 HxWx3 linear camera RGB with camera WB, 3x3 camera->linear sRGB)."""
    try:
        import rawpy
    except ImportError:
        raise ValueError('RAW files need rawpy. Install it with: pip install rawpy') from None
    try:
        with rawpy.imread(path) as raw:
            cam = raw.postprocess(use_camera_wb=True, output_color=rawpy.ColorSpace.raw, gamma=(1, 1),
                                  no_auto_bright=True, output_bps=16, highlight_mode=rawpy.HighlightMode.Clip,
                                  user_flip=None)
            m = np.array(raw.color_matrix, dtype=np.float32)[:, :3]
    except rawpy.LibRawError as e:
        raise ValueError(f'Cannot decode RAW file: {e}') from None
    if not m.any():
        m = np.eye(3, dtype=np.float32)
    # Rows of LibRaw's rgb_cam sum to 1, so camera white stays white.
    return cam, m / m.sum(1, keepdims=True)


@lru_cache(maxsize=4)
def _linear(path, mtime, size):
    cam, m = develop(path, mtime)
    x = cam.astype(np.float32) / 65535
    if (cam.shape[1], cam.shape[0]) != size:
        x = lab.resize(x, *size)
    return x, m


def gains(p):
    t, g = p.get('RAW temp', 0) / 200, p.get('RAW tint', 0) / 200
    e = np.array([t, -g, -t], dtype=np.float32)
    return 2 ** (e - e.mean())


def encode(path, mtime, size, p):
    x, m = _linear(path, mtime, size)
    x = np.clip(x * gains(p), 0, 1) @ m.T * 2 ** (p.get('RAW exposure', 0) / 10)
    im = Image.fromarray((lab.display(x) * 255 + .5).astype('uint8'))
    im.info['raw'] = (path, mtime)
    return im


def load(path):
    """8-bit sRGB proof of the camera development. The linear source stays cached."""
    path = os.path.realpath(path)
    mtime = os.stat(path).st_mtime_ns
    cam, _ = develop(path, mtime)
    return encode(path, mtime, (cam.shape[1], cam.shape[0]), {})


def apply(im, p):
    """Redevelop a RAW proof (or its thumbnail) with the grade's RAW keys."""
    key = im.info.get('raw')
    if not key or not any(p.get(k, 0) for k in KEYS):
        return im
    return encode(*key, im.size, p)


def build(d, l, slider, group):
    from PyQt5.QtWidgets import QLabel
    g = group(l, 'raw')
    head = QLabel('RAW DEVELOP')
    head.setObjectName('head')
    g.addWidget(head)
    for k in KEYS:
        slider(g, k, {'RAW temp': 'RAW temperature'}.get(k))


def refresh(d):
    src = getattr(d, 'src', None)
    d.groups['raw'].setVisible(bool(src and src.photo and is_raw(src.path)))
    d.sl['RAW exposure'][1].setText(f"{d.p['RAW exposure'] / 10:+.1f}")
