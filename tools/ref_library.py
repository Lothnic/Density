"""1.0 library cache for test_library: library.json + library.sqlite written by 1.0 library.scan over
a small folder (a photo, a video, a project whose media moved away), plus the rows 1.0 search() returns.
The folder is deleted afterwards, so 2.0 must read the cache with every file missing."""
import json
import os
import shutil
import subprocess as sp
from pathlib import Path

os.environ['QT_QPA_PLATFORM'] = 'offscreen'
import refcommon  # noqa: F401  (puts the 1.0 modules on the path)

OUT = refcommon.ROOT / 'tests' / 'ref' / 'library'
SRC = Path('/tmp/lumen-ref-library-1.0')  # absolute paths end up in the cache
shutil.rmtree(SRC, ignore_errors=True)
os.environ['LUMEN_LIBRARY_DIR'] = str(SRC / 'data')
from PIL import Image  # noqa: E402
import library  # noqa: E402

shots = SRC / 'shots'
shots.mkdir(parents=True)
Image.new('RGB', (64, 48), 'red').save(shots / 'beach.png')
sp.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=160x90:rate=24', '-t', '1', '-c:v', 'libx264',
        str(shots / 'clip.mp4')], check=True)
(shots / 'old.lumen').write_text(json.dumps(dict(version=4, media=str(shots / 'beach.png'), settings={})))
(shots / 'gone.lumen').write_text(json.dumps(dict(version=4, media=str(SRC / 'gone' / 'x.png'), settings={})))
library.add(shots)
assert library.scan() == []
rows = library.search()
OUT.mkdir(parents=True, exist_ok=True)
for name in ('library.json', 'library.sqlite'):
    shutil.copy(SRC / 'data' / name, OUT / name)
(OUT / 'search.json').write_text(json.dumps(rows, indent=1))
# library.fingerprint over files of pattern bytes (i * 7 + 3) & 255: below 64 KiB, below 128 KiB, above.
prints = {}
for n in (10, 100000, 300000):
    f = SRC / f'{n}.bin'
    f.write_bytes(bytes((i * 7 + 3) & 255 for i in range(n)))
    prints[n] = library.fingerprint(f)
(OUT / 'fingerprints.json').write_text(json.dumps(prints, indent=1))
shutil.rmtree(SRC)
print(f'{len(rows)} rows -> {OUT}')
