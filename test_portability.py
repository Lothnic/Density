import os, shutil, sys, tempfile, warnings
from pathlib import Path
import portable, filmcore, userstocks

home = Path.home()
env = dict(os.environ)
real = sys.platform
try:
    sys.platform = 'win32'
    os.environ['LOCALAPPDATA'] = r'C:\Users\a\AppData\Local'
    assert portable.data_dir() == Path(r'C:\Users\a\AppData\Local')
    del os.environ['LOCALAPPDATA']; os.environ['APPDATA'] = 'R'
    assert portable.data_dir() == Path('R')
    sys.platform = 'darwin'
    assert portable.data_dir() == home / 'Library' / 'Application Support'
    sys.platform = 'linux'
    os.environ.pop('XDG_DATA_HOME', None)
    assert portable.data_dir() == home / '.local' / 'share'
    os.environ['XDG_DATA_HOME'] = '/x'
    os.environ.pop('LUMEN_PROFILE_DIR', None)
    assert userstocks.location() == Path('/x/LumenDesk/films')
finally:
    sys.platform = real
    os.environ.clear(); os.environ.update(env)
print('PASS data dir per OS')

with tempfile.TemporaryDirectory() as d:
    root, portable.root = portable.root, Path(d)
    try:
        assert portable.tool('ffmpeg') == (shutil.which('ffmpeg') or 'ffmpeg')
        assert portable.tool('no-such-tool-xyz') == 'no-such-tool-xyz'
        (Path(d) / 'bin').mkdir()
        exe = Path(d) / 'bin' / 'ffprobe'
        exe.write_text('#!/bin/sh\n'); exe.chmod(0o755)
        assert portable.tool('ffprobe') == str(exe)
    finally:
        portable.root = root
print('PASS ffmpeg lookup: bundled bin/ then PATH')

built = next((filmcore.root / d / 'liblumencore.so' for d in ('build', 'bin')
              if (filmcore.root / d / 'liblumencore.so').is_file()), None)
with tempfile.TemporaryDirectory() as d:
    root, filmcore.root = filmcore.root, Path(d)
    try:
        (Path(d) / 'bin').mkdir()
        (Path(d) / 'bin' / 'lumencore.dll').write_bytes(b'MZ not a library')
        filmcore.library.cache_clear()
        with warnings.catch_warnings(record=True):
            warnings.simplefilter('always')
            assert filmcore.library() is None  # only a broken candidate: Python fallback
        if built:
            shutil.copy(built, Path(d) / 'bin' / 'liblumencore.so')
            (Path(d) / 'bin' / 'liblumencore.so').rename(Path(d) / 'bin' / 'liblumencore.dylib')
            (Path(d) / 'bin' / 'liblumencore.so').write_bytes(b'broken')
            filmcore.library.cache_clear()
            with warnings.catch_warnings(record=True) as w:
                warnings.simplefilter('always')
                assert filmcore.library() is not None  # skips the broken .so, loads the next one
            assert w
    finally:
        filmcore.root = root
        filmcore.library.cache_clear()
print('PASS native loader falls through broken candidates')
