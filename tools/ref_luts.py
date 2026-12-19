"""References for the LUT lane from 1.0 lutio.load, stocks.sample and the stock registry
(stocks.ids/profiles, userstocks.read). Run from the repo root:
  .venv/bin/python tools/ref_luts.py
Writes tests/ref/luts/, read by tests/test_luts.cpp:
  input, wide           chart crop and an out-of-range copy with exact grid nodes in row 0
  <set>                 stocks.sample(table, input) for built-in cubes and a Hald
  table_<hald>          lutio.load of generated 8/16-bit PNG/TIFF Halds, as (n*n, n) images
  cases.json            lutio.load verdicts (error text or table) for edge-case and bad files in bad/
  films/                user profiles (one installed through userstocks.install) plus damaged ones
  stocks.json           stocks.ids and each profile's fields and grade() keys; user tables"""
import json
import os
import shutil
import struct
import subprocess
import tempfile
os.environ.pop('LUMEN_PRIVATE_ASSETS', None)
import refcommon
OUT = refcommon.ROOT / 'tests/ref/luts'
FILMS = OUT / 'films'
BAD = OUT / 'bad'
os.environ['LUMEN_PROFILE_DIR'] = str(FILMS)  # before stocks scans it
import numpy as np
from PIL import Image, ImageCms
from PIL.PngImagePlugin import PngInfo
import lutio
import userstocks


def rel(path):
    return str(path.relative_to(refcommon.ROOT))


def user(table, **m):
    """Write a profile the way userstocks.install does, without the .cube round trip."""
    m = userstocks.meta(**m)
    raw = np.asarray(table, dtype='<f4').tobytes()
    key = userstocks.digest(m, raw)
    (FILMS / (key + '.rgb')).write_bytes(raw)
    (FILMS / (key + '.json')).write_text(json.dumps(m), encoding='utf-8')
    return key


def profiles():
    rng = np.random.default_rng(1)
    with tempfile.TemporaryDirectory() as tmp:
        cube = os.path.join(tmp, 'scan.cube')
        lutio.save_cube(cube, rng.random((3, 3, 3, 3)).astype('f'))
        userstocks.install(cube, 'Ünïcode 𝄞 scan', 400, 'negative', .7, 'scan · 2026', current={})
    user(rng.random((2, 2, 2, 3)), name='  Padded mono  ', iso=125, kind='mono', grain=1, source='',
         edge=2, status='Calibrated', reference='datasheet')
    tiny = user(rng.random((2, 2, 2, 3)), name='Tiny "quoted" \\ name', iso=6, kind='creative', grain=1e-05,
                source='synthetic', edge=2)
    # Damaged: a valid record under someone else's key fails the digest; a bad name fails the ID check.
    shutil.copy(FILMS / (tiny + '.json'), FILMS / ('USER_' + '0' * 64 + '.json'))
    shutil.copy(FILMS / (tiny + '.rgb'), FILMS / ('USER_' + '0' * 64 + '.rgb'))
    (FILMS / 'USER_bad.json').write_text('{}')


def cube(name, text):
    path = BAD / name
    path.write_bytes(text if isinstance(text, bytes) else text.encode())
    return path


def rows(n):
    """Identity table rows, red fastest."""
    v = np.indices((n, n, n))[::-1].reshape(3, -1).T / (n - 1)
    return [f'{r:.6g} {g:.6g} {b:.6g}\n' for r, g, b in v]


def ffmpeg(raw, size, fmt, path):
    subprocess.run(['ffmpeg', '-v', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', fmt, '-s', f'{size}x{size}', '-i', '-',
                    '-frames:v', '1', str(path)], input=raw, check=True)


def hald(key, level):
    n = level * level
    ident = (np.indices((n, n, n))[::-1].transpose(1, 2, 3, 0) / (n - 1)).astype('f')
    return stocks.sample(stocks.table(key), ident).reshape(level**3, level**3, 3)


def bad_files():
    """Each file's verdict comes from lutio.load itself."""
    files = [
        cube('edge.cube', '\ufeffTITLE "Ünï # x"\r\n# comment\r\nlut_3d_size 2\r\nDOMAIN_MIN 0 0 -0\rDOMAIN_MAX 1 1 1e0\n'
             '+0.5 .25 1.\n0e0\t1E-1\x0b0.125 # row\n' + ''.join(rows(2)[2:])),
        cube('range.cube', 'LUT_3D_INPUT_RANGE 0 1\nLUT_3D_SIZE 0002\n' + ''.join(rows(2))),
        cube('before.cube', '0 0 0\n'),
        cube('missing.cube', '# only a comment\n'),
        cube('size66.cube', 'LUT_3D_SIZE 66\n'),
        cube('sizefloat.cube', 'LUT_3D_SIZE 3.0\n'),
        cube('dup.cube', 'LUT_3D_SIZE 2\nLUT_3D_SIZE 2\n'),
        cube('misplaced.cube', 'LUT_3D_SIZE 2\n0 0 0\nTITLE late\n'),
        cube('lut1d.cube', 'LUT_1D_SIZE 4\n'),
        cube('mixed.cube', 'LUT_3D_INPUT_RANGE 0 1\nDOMAIN_MIN 0 0 0\n'),
        cube('domain.cube', 'DOMAIN_MAX 1 1 2\n'),
        cube('domainword.cube', 'DOMAIN_MIN 0 0 x\n'),
        cube('nan.cube', 'LUT_3D_SIZE 2\nnan 0 1\n'),
        cube('inf.cube', 'LUT_3D_SIZE 2\n0 1e999 0\n'),
        cube('negative.cube', 'LUT_3D_SIZE 2\n-0.1 0 0\n'),
        cube('two.cube', 'LUT_3D_SIZE 2\n0 0\n'),
        cube('underscore.cube', 'LUT_3D_SIZE 2\n0_5 0 0\n'),
        cube('extra.cube', 'LUT_3D_SIZE 2\n' + ''.join(rows(2)) + '1 1 1\n'),
        cube('short.cube', 'LUT_3D_SIZE 2\n' + ''.join(rows(2)[:-1])),
        cube('long.cube', '#' + 'x' * 8192 + '\n'),
        cube('latin1.cube', b'TITLE \xe9\n'),
        cube('empty.cube', b''),
        cube('wrong.txt', 'LUT_3D_SIZE 2\n'),
    ]
    rgb = (np.indices((4, 4, 4))[::-1].transpose(1, 2, 3, 0) * 85).astype('uint8').reshape(8, 8, 3)
    im = Image.fromarray(rgb)
    im.resize((10, 10)).save(BAD / 'size.png')
    im.convert('L').save(BAD / 'gray.png')
    im.convert('P').save(BAD / 'palette.png')
    im.save(BAD / 'trns.png', transparency=(0, 0, 0))
    for name, value in [('gamma.png', 100000), ('gamma_ok.png', 45455)]:
        info = PngInfo()
        info.add(b'gAMA', struct.pack('>I', value))
        im.save(BAD / name, pnginfo=info)
    alpha = np.dstack([rgb, np.full((8, 8), 255, 'uint8')])
    Image.fromarray(alpha).save(BAD / 'opaque.tif')
    alpha[3, 5, 3] = 0
    Image.fromarray(alpha).save(BAD / 'alpha.png')
    exif = Image.Exif()
    exif[274] = 6
    im.save(BAD / 'rotated.tif', exif=exif)
    im.save(BAD / 'pages.tif', save_all=True, append_images=[im])
    lab = ImageCms.ImageCmsProfile(ImageCms.createProfile('LAB')).tobytes()
    srgb = ImageCms.ImageCmsProfile(ImageCms.createProfile('sRGB')).tobytes()
    im.save(BAD / 'icc_lab.png', icc_profile=lab)
    im.save(BAD / 'icc_srgb.tif', icc_profile=srgb)
    im.save(BAD / 'icc_lab.tif', icc_profile=lab)
    im.save(BAD / 'icc_srgb.png', icc_profile=srgb)
    im.save(BAD / 'tiff_named.png', format='TIFF')
    files += [BAD / f for f in ['size.png', 'gray.png', 'palette.png', 'trns.png', 'gamma.png', 'gamma_ok.png',
                                'opaque.tif', 'alpha.png', 'rotated.tif', 'pages.tif', 'icc_lab.png',
                                'icc_srgb.tif', 'icc_lab.tif', 'icc_srgb.png', 'tiff_named.png']]
    cases = []
    for path in files:
        try:
            t = lutio.load(path)
            cases.append(dict(file=rel(path), error=None, edge=len(t), table=t.ravel().tolist()))
        except ValueError as e:
            cases.append(dict(file=rel(path), error=str(e)))
    (OUT / 'cases.json').write_text(json.dumps(dict(cases=cases), indent=0, ensure_ascii=False) + '\n')


if __name__ == '__main__':
    shutil.rmtree(OUT, ignore_errors=True)
    FILMS.mkdir(parents=True)
    BAD.mkdir()
    profiles()
    import stocks  # scans FILMS now

    x = refcommon.chart()
    wide = x * 1.6 - .3
    wide[0] = (np.arange(128) % 33 / 32)[:, None]  # exact Night/Gold grid nodes, 0 and 1
    refcommon.write(OUT / 'input', x, 'input', {})
    refcommon.write(OUT / 'wide', wide, 'input', {})

    # Halds generated from built-in tables: 8-bit PNG, 16-bit TIFF via FFmpeg, 16-bit RGBA PNG, 8-bit RGBA TIFF.
    halds = {'hald8.png': hald('PORTRAIT_160', 4), 'hald16.tif': hald('EXPIRED_400', 3),
             'hald16a.png': hald('REEL_8', 2), 'hald8a.tif': hald('SLIDE_100', 2)}
    for name, t in halds.items():
        path = OUT / name
        if name == 'hald8.png':
            Image.fromarray((t * 255 + .5).astype('uint8')).save(path)
        elif name == 'hald8a.tif':
            Image.fromarray(np.dstack([(t * 255 + .5).astype('uint8'), np.full(t.shape[:2], 255, 'uint8')])).save(path)
        elif name == 'hald16.tif':
            ffmpeg((t * 65535 + .5).astype('<u2').tobytes(), len(t), 'rgb48le', path)
        else:
            q = np.dstack([(t * 65535 + .5).astype('<u2'), np.full(t.shape[:2], 65535, '<u2')])
            ffmpeg(q.tobytes(), len(t), 'rgba64le', path)
        table = lutio.load(path)
        n = len(table)
        refcommon.write(OUT / ('table_' + path.stem), table.reshape(n * n, n, 3), 'hald', {'file': rel(path)})

    SETS = {'gold': ('Gold200_Physical_Preview.cube', 'input', x), 'night': ('Night500T.cube', 'input', x),
            'mono': ('MonoCine250.cube', 'input', x), 'slide_wide': ('Slide100.cube', 'wide', wide),
            'hald8_sample': (rel(OUT / 'hald8.png'), 'input', x)}
    for name, (path, source, image) in SETS.items():
        y = stocks.sample(lutio.load(refcommon.ROOT / path), image)
        refcommon.write(OUT / name, y, 'lut', {'cube': path, 'input': source})

    bad_files()

    registry = []
    for i, key in enumerate(stocks.ids[1:], 1):
        r = stocks.profiles[key]
        entry = dict(key=key, display_name=r['display_name'], kind=r.get('kind', ''), source=r.get('source', ''),
                     status=r.get('status', 'Experimental'), reference=r.get('reference', 'none'),
                     custom=bool(r.get('custom')), strength=r['halation_strength'], bloom=r['bloom'])
        if key.startswith('USER_'):
            entry['grade'] = {'Stock': i, 'profile.cube': rel(FILMS / (key + '.rgb')), 'profile.category': r['category'],
                              'profile.is_bw': r['is_bw'], 'profile.iso': r['iso'], 'profile.grain_coeff': r['grain_coeff'],
                              'profile.halation_radius': r['halation_radius'],
                              **dict(zip(('profile.halation_red', 'profile.halation_green', 'profile.halation_blue'),
                                         r['halation_rgb']))}
            entry['table'] = stocks.table(key).ravel().tolist()
        else:
            entry['grade'] = refcommon.grade({'Stock': i})
        registry.append(entry)
    (OUT / 'stocks.json').write_text(json.dumps(dict(stocks=registry), indent=1, ensure_ascii=False) + '\n')
    print('stocks', stocks.ids[1:])
    total = sum(f.stat().st_size for f in OUT.rglob('*') if f.is_file())
    print(f'{total / 1e6:.2f} MB')
