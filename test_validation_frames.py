"""Preview vs export, static-frame stability, reproducibility and out-of-order rendering."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
import hashlib, random, subprocess, sys
from pathlib import Path
from tempfile import TemporaryDirectory
import numpy as np
from PIL import Image
from engine import defaults, looks, render

here = Path(__file__).resolve().parent
grain = defaults | looks['Kodak Gold 200'] | dict(Physical=1, Grain=50, Chroma=30, Seed=7, Halation=60)
static = defaults | looks['Kodak Gold 200'] | dict(Grain=0, Halation=70, Bloom=30, Filter=2,
                                                 Vignette=30, Contrast=20, **{'Curve Master 128': 9})
chart = Image.open(here/'Test_chart.png').convert('RGB')
small = chart.resize((400, 275))


def digests():
    return [hashlib.sha256(render(small, p, 5).tobytes()).hexdigest() for p in (grain, static)]


if sys.argv[1:] == ['--digest']:
    print(*digests()); sys.exit()

# Static frames: a grade without temporal effects is identical at every frame index and on repeat.
first = render(small, static, 0).tobytes()
assert all(render(small, static, k).tobytes() == first for k in (0, 1, 2, 97, 0))
# Grain repeats exactly for a given frame and animates between frames.
assert render(small, grain, 5).tobytes() == render(small, grain, 5).tobytes() != render(small, grain, 6).tobytes()
# Reproducible in a fresh process (new native context, different hash seed).
out = subprocess.run([sys.executable, __file__, '--digest'], env=os.environ | {'PYTHONHASHSEED': '123'},
                     capture_output=True, text=True, check=True).stdout.split()[-2:]
assert out == digests(), out

# Photo preview (proxy size) vs export, compared at the proxy resolution.
big = chart.resize((2600, 1800))
raw = big.copy(); raw.thumbnail((1300, 950))
exported = render(big, static); exported.thumbnail(raw.size)  # same downscale as the proxy
delta = np.abs(np.asarray(render(raw, static), int)-np.asarray(exported, int))
assert delta.mean() < 1 and np.percentile(delta, 95) <= 2, (delta.mean(), np.percentile(delta, 95))

from PyQt5.QtWidgets import QApplication
import media
from preview import Preview, Seek
app = QApplication([])


def qbytes(q):
    ptr = q.constBits(); ptr.setsize(q.sizeInBytes())
    return np.frombuffer(ptr, np.uint8).reshape(q.height(), q.bytesPerLine())[:, :q.width()*3].tobytes()


with TemporaryDirectory() as tmp:
    clip = Path(tmp)/'clip.mp4'
    subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=160x96:rate=24',
                    '-t', '1', '-c:v', 'libx264', str(clip)], check=True)
    src = media.Media(clip)
    sequential = [im.tobytes() for im in src.frames(0, src.duration)]
    # Record what export feeds the encoder, frame by frame.
    sent, engine_render = {}, media.render
    media.render = lambda im, p, frame=0: sent.setdefault(frame, engine_render(im, p, frame))
    try:
        src.export(Path(tmp)/'out.mp4', grain)
    finally:
        media.render = engine_render
    assert sorted(sent) == list(range(len(sequential))) == list(range(24))
    # Seek in shuffled order: each preview equals the exported frame with the same index.
    seek, view = Seek(None), Preview(None, render)
    order = list(range(24)); random.Random(4).shuffle(order)
    for k in order + order[:3]:
        image, frame, t = seek.process(src, k/24)
        assert frame == k and image.tobytes() == sequential[k], k
        assert qbytes(view.process(image, grain, frame, t, src)) == sent[k].tobytes(), k
print('PASS static frames stable, grain reproducible across runs and processes, '
      'photo proxy matches export, shuffled seeks reproduce exported video frames')
