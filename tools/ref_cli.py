"""References for lumen-cli (tests/test_cli.cpp, tests/test_batch.cpp): the 1.0 test_batch photo,
1.0 batch.py's outputs for it, and engine.looks. Run with LUMEN_BACKEND=cpu after ./build.sh."""
import contextlib
import io
import json
from tempfile import TemporaryDirectory
from pathlib import Path
import shutil

import refcommon  # noqa: F401  (1.0 modules on the path)
import numpy as np
from PIL import Image

import batch
from engine import looks

OUT = refcommon.ROOT / 'tests/ref/cli'
OUT.mkdir(parents=True, exist_ok=True)
(OUT / 'looks.json').write_text(json.dumps(list(looks.items()), indent=1) + '\n')
im = Image.fromarray(np.random.default_rng(3).integers(0, 256, (56, 96, 3), dtype='uint8'))
im.save(OUT / 'input.png')
with TemporaryDirectory() as folder:
    root = Path(folder)
    grade = root / 'grade.lumen'
    grade.write_text(json.dumps(dict(version=4, settings=dict(looks['Kodak Gold 200'], Physical=1, Seed=59, Grain=37),
                                     media='missing', range=[99, 100])))
    runs = {'gold.png': ['--preset', 'Kodak Gold 200', '--physical', '--seed', '59', '--grain', '37'],
            'project.png': ['--project', str(grade), '--classic', '--seed', '0', '--grain', '0']}
    for name, flags in runs.items():
        out = io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
            assert batch.main(['-o', str(root / name), *flags, str(OUT / 'input.png')]) == 0
        shutil.copyfile(out.getvalue().strip(), OUT / name)
