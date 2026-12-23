"""Read normalized, display-referred sRGB tables, laid out as [blue, green, red, RGB].

Both .cube rows and Hald pixels advance red fastest. Untagged inputs are
assumed to be sRGB. A normalized .cube cannot by itself identify a log encoding.
"""
from io import BytesIO, StringIO
import errno
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

import numpy as np
from PIL import Image
from portable import tool

MAX_BYTES = 32 * 1024 * 1024
_HALD = {'.png': 'PNG', '.tif': 'TIFF', '.tiff': 'TIFF'}
_DOMAINS = {'DOMAIN_MIN': (0., 0., 0.), 'DOMAIN_MAX': (1., 1., 1.),
            'LUT_3D_INPUT_RANGE': (0., 1.)}


def _cube(data):
    try:
        stream = StringIO(data.decode('utf-8-sig'), newline=None)
    except UnicodeError as error:
        raise ValueError('A .cube must be UTF-8 text') from error
    headers = set()
    rows = None
    count = 0
    for line_no, raw in enumerate(stream, 1):
        if len(raw) > 8192:
            raise ValueError(f'Line {line_no} exceeds 8192 characters')
        fields = raw.partition('#')[0].split()
        if not fields:
            continue
        key = fields[0].upper()
        if key.startswith('LUT_1D'):
            raise ValueError('1D shapers and combined 1D/3D transforms are unsupported')
        if key in _DOMAINS or key in ('TITLE', 'LUT_3D_SIZE'):
            if count or key in headers:
                raise ValueError(f'Duplicate or misplaced {key} on line {line_no}')
            headers.add(key)
            if key == 'TITLE':
                continue
            if key == 'LUT_3D_SIZE':
                if len(fields) != 2 or not fields[1].isdecimal() or not 2 <= int(fields[1]) <= 65:
                    raise ValueError('LUT_3D_SIZE must be an integer from 2 to 65')
                n = int(fields[1])
                rows = np.empty((n**3, 3), dtype=np.float32)
            else:
                if 'LUT_3D_INPUT_RANGE' in headers and headers & {'DOMAIN_MIN', 'DOMAIN_MAX'}:
                    raise ValueError('Mixed input domain declarations are unsupported')
                if tuple(map(float, fields[1:])) != _DOMAINS[key]:
                    raise ValueError(f'Unsupported {key}. Supply a normalized 0–1 domain')
            continue
        if rows is None:
            raise ValueError(f'Expected LUT_3D_SIZE before line {line_no}')
        if count >= len(rows):
            raise ValueError(f'Extra data after {len(rows)} RGB rows')
        try:
            if len(fields) != 3 or '_' in raw.partition('#')[0]:
                raise ValueError
            row = tuple(map(float, fields))
        except ValueError as error:
            raise ValueError(f'Expected three RGB numbers on line {line_no}') from error
        if not all(0 <= v <= 1 for v in row):
            raise ValueError(f'Line {line_no} needs finite RGB values in the range 0–1')
        rows[count] = row
        count += 1
    if rows is None:
        raise ValueError('Missing LUT_3D_SIZE')
    if count != len(rows):
        raise ValueError(f'Expected {len(rows)} RGB rows, read {count}')
    return rows.reshape(n,n,n,3)


def _decode16(data, fmt, side):
    # Pillow's ordinary RGB conversion drops the low byte. Decode a private
    # snapshot so FFmpeg sees exactly the file whose dimensions we validated.
    with TemporaryDirectory() as tmp:
        src = Path(tmp) / ('table.' + fmt.lower())
        src.write_bytes(data)
        cmd = [tool('ffmpeg'), '-nostdin', '-v', 'error', '-f', 'image2', '-pattern_type', 'none',
               '-max_pixels', '262144', '-c:v', fmt.lower(), '-i', str(src),
               '-frames:v', '1', '-f', 'rawvideo', '-pix_fmt', 'rgba64be', 'pipe:1']
        try:
            raw = subprocess.check_output(cmd, stderr=subprocess.DEVNULL, timeout=15)
        except (OSError, subprocess.SubprocessError) as error:
            raise ValueError('Could not decode the 16-bit Hald. Check the image and FFmpeg.') from error
    if len(raw) != side*side*8:
        raise ValueError('Unexpected 16-bit Hald dimensions')
    return np.frombuffer(raw, dtype='>u2').reshape(side,side,4)


def _hald(data, fmt):
    with Image.open(BytesIO(data), formats=[fmt]) as im:
        level = next((k for k in range(2,9) if im.size == (k**3,k**3)), None)
        if not level:
            raise ValueError('Expected a square Hald at level 2–8, from 8×8 through 512×512')
        if im.mode not in ('RGB','RGBA') or 'transparency' in im.info:
            raise ValueError('Expected opaque RGB Hald data')
        if getattr(im, 'n_frames', 1) != 1 or im.getexif().get(274, 1) != 1:
            raise ValueError('Hald data must be a single image in normal orientation')
        if 'gamma' in im.info and abs(im.info['gamma'] - .45455) > .005:
            raise ValueError('Unsupported Hald transfer function. Supply an sRGB image')
        if im.info.get('icc_profile'):
            from PIL import ImageCms
            profile = ImageCms.ImageCmsProfile(BytesIO(im.info['icc_profile']))
            if 'srgb' not in ImageCms.getProfileDescription(profile).lower():
                raise ValueError('Unsupported Hald profile. Supply an sRGB image')
        if fmt == 'PNG':
            bits = data[24]  # IHDR bit depth
        else:
            depths = im.tag_v2.get(258, ())
            if len(set(depths)) != 1 or im.tag_v2.get(262) != 2:
                raise ValueError('Expected a uniform RGB TIFF bit depth')
            bits = depths[0]
        if bits == 8:
            pixels = np.asarray(im)
        elif bits == 16:
            pixels = _decode16(data, fmt, im.width)
        else:
            raise ValueError('Only 8-bit and 16-bit Hald images are supported')
        maximum = (1 << bits) - 1
        if pixels.shape[-1] == 4 and not np.all(pixels[...,3] == maximum):
            raise ValueError('Hald pixels must be opaque')
        n = level**2
        result = np.ascontiguousarray(pixels[...,:3], dtype=np.float32)
        result /= maximum
        return result.reshape(n,n,n,3)


def load(path):
    """Load a .cube or square PNG/TIFF Hald as contiguous float32 RGB."""
    src = Path(path)
    suffix = src.suffix.lower()
    if suffix != '.cube' and suffix not in _HALD:
        raise ValueError('Choose a .cube or a square Hald PNG/TIFF')
    if not src.is_file() or not 0 < src.stat().st_size <= MAX_BYTES:
        raise ValueError('Expected a nonempty regular LUT file up to 32 MiB')
    with src.open('rb') as stream:
        data = stream.read(MAX_BYTES+1)
    if len(data) > MAX_BYTES:
        raise ValueError('LUT exceeds 32 MiB')
    if suffix == '.cube':
        return _cube(data)
    try:
        return _hald(data, _HALD[suffix])
    except (OSError, SyntaxError, Image.DecompressionBombError) as error:
        raise ValueError('Unreadable Hald image') from error


def publish(tmp, target):
    """Move a finished file to a new path without replacing an existing one.

    os.link refuses to overwrite. Filesystems without hard links (FAT/exFAT, many network
    mounts; Windows FAT reports EINVAL) fall back to reserving the name with O_EXCL and replacing that empty file."""
    try:
        os.link(tmp, target)
    except OSError as e:
        if e.errno not in (errno.EPERM, errno.ENOTSUP, errno.EOPNOTSUPP, errno.EXDEV, errno.EMLINK, errno.EINVAL):
            raise
        os.close(os.open(target, os.O_CREAT | os.O_EXCL | os.O_WRONLY))
        try:
            os.replace(tmp, target)
        except BaseException:
            os.unlink(target)
            raise


def save_cube(path, t):
    """Write a normalized 3D table in red-fastest order. Never replace a file."""
    dst = Path(path)
    if dst.suffix.lower() != '.cube':
        raise ValueError('Use a .cube output filename')
    if dst.exists() or dst.is_symlink():
        raise FileExistsError(dst)
    table = np.asarray(t)
    if table.ndim != 4 or not 2 <= len(table) <= 65 or table.shape != (len(table),)*3 + (3,):
        raise ValueError('Expected an N×N×N×3 table with N from 2 to 65')
    if table.dtype.kind not in 'iuf' or not np.isfinite(table).all() or table.min() < 0 or table.max() > 1:
        raise ValueError('Expected finite normalized RGB values in the range 0–1')
    table = np.ascontiguousarray(table, dtype=np.float32)
    with TemporaryDirectory(dir=dst.parent) as tmp:
        pending = Path(tmp) / 'table.cube'
        with pending.open('x', encoding='ascii', newline='\n') as out:
            out.write(f'# Lumen Desk sRGB\nLUT_3D_SIZE {len(table)}\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n')
            np.savetxt(out, table.reshape(-1,3), fmt='%.9g')
        publish(pending, dst)
