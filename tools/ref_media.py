"""Reference outputs for media import (1.0 media.Media, rawdev, transport, PIL thumbnail). From the
repo root:
  .venv/bin/python tools/ref_media.py
Writes tests/ref/media/: the input files (stills, synthetic DNGs, short clips made with ffmpeg), the
1.0 decodes as <name>.raw/.json, and media.json (probe fields, timestamps, audio peaks). Read by
tests/test_media.cpp."""
import json
import os
import struct
import subprocess as sp
from fractions import Fraction
import numpy as np
from PIL import Image
import refcommon
import media
import rawdev
import transport

OUT = refcommon.ROOT / 'tests/ref/media'


def ffmpeg(*args):
    sp.run(['ffmpeg', '-v', 'error', '-nostdin', '-y', *args], check=True)


def dng(path, w=64, h=48, orientation=1):
    """test_raw.dng: minimal uncompressed RGGB DNG, camera RGB = linear sRGB, as-shot neutral .5,1,.8."""
    neutral = np.array([.5, 1, .8])
    scene = np.full((h, w, 3), .18); scene[:, :w // 2] = [.6, .1, .1]
    scene[h // 2:, w // 4:w // 2] = [.1, .3, .7]  # ponytail: one more patch than test_raw, for the matrix
    cam = scene * neutral * 4000
    cfa = np.empty((h, w)); cfa[0::2, 0::2] = cam[0::2, 0::2, 0]; cfa[0::2, 1::2] = cam[0::2, 1::2, 1]
    cfa[1::2, 0::2] = cam[1::2, 0::2, 1]; cfa[1::2, 1::2] = cam[1::2, 1::2, 2]
    data = cfa.astype('<u2').tobytes()
    xyz2srgb = [[3.2406, -1.5372, -.4986], [-.9689, 1.8758, .0415], [.0557, -.204, 1.057]]
    srat = lambda vals: [(round(v * 10000), 10000) for v in vals]
    tags = {254: (4, [0]), 256: (4, [w]), 257: (4, [h]), 258: (3, [16]), 259: (3, [1]), 262: (3, [32803]),
            274: (3, [orientation]), 277: (3, [1]), 278: (4, [h]), 279: (4, [len(data)]), 284: (3, [1]),
            33421: (3, [2, 2]), 33422: (1, [0, 1, 1, 2]), 50706: (1, [1, 4, 0, 0]), 50708: (2, b'Lumen Test\0'),
            50717: (4, [4000]), 50721: (10, srat(sum(xyz2srgb, []))), 50728: (5, srat(neutral)), 50778: (3, [21])}
    fmt = {1: 'B', 3: 'H', 4: 'I', 5: 'I', 10: 'i'}
    pack = lambda typ, vals: vals if typ == 2 else struct.pack(f'<{len(vals)}{fmt[typ]}', *vals)
    tags[273] = (4, [0])
    base = 8 + 2 + 12 * len(tags) + 4; blobs = b''; ifd = b''
    for tag, (typ, vals) in sorted(tags.items()):
        if typ in (5, 10): vals = [n for pair in vals for n in pair]
        raw = pack(typ, vals); count = len(vals) // (2 if typ in (5, 10) else 1)
        if len(raw) <= 4: ifd += struct.pack('<HHI', tag, typ, count) + raw.ljust(4, b'\0')
        else: ifd += struct.pack('<HHII', tag, typ, count, base + len(blobs)); blobs += raw + b'\0' * (len(raw) % 2)
    i = ifd.index(struct.pack('<HHI', 273, 4, 1)) + 8
    ifd = ifd[:i] + struct.pack('<I', base + len(blobs)) + ifd[i + 4:]
    path.write_bytes(b'II*\0' + struct.pack('<IH', 8, len(tags)) + ifd + b'\0' * 4 + blobs + data)


def f(im):
    return np.asarray(im.convert('RGB'), dtype=np.float32) / 255


def inputs():
    OUT.mkdir(parents=True, exist_ok=True)
    Image.fromarray(np.linspace(0, 65535, 256).astype('uint16')[None].repeat(4, 0)).save(OUT / 'grey16.png')
    Image.fromarray(np.linspace(-.1, 1.1, 256, dtype='f')[None].repeat(4, 0)).save(OUT / 'grey.tif')
    chart = (refcommon.chart(1000, 400, 120, 72) * 255).astype('uint8')
    rgba = np.dstack([chart, np.linspace(0, 255, 120).astype('uint8')[None].repeat(72, 0)])
    Image.fromarray(rgba, 'RGBA').save(OUT / 'rgba.png')
    exif = Image.Exif(); exif[0x0112] = 6
    Image.fromarray(chart).save(OUT / 'orient6.jpg', quality=90, exif=exif)
    dng(OUT / 'a.dng'); dng(OUT / 'r.dng', orientation=6)
    sine = "sine=frequency=440:sample_rate=44100:d=1"
    ffmpeg('-f', 'lavfi', '-i', 'testsrc2=size=160x96:rate=24', '-f', 'lavfi', '-i', sine, '-t', '1',
           '-c:v', 'libx264', '-g', '12', '-c:a', 'aac', '-shortest', str(OUT / 'clip.mp4'))
    video = ("testsrc2=s=160x96:r=30:d=2,drawbox=w=iw:h=ih:color=white:t=fill:"
             "enable='between(t,0.3,0.4)+between(t,1.6,1.7)'")
    audio = "aevalsrc='(between(t,0.3,0.4)+between(t,1.6,1.7))*sin(2*PI*1000*t)':s=48000:d=2"
    ffmpeg('-f', 'lavfi', '-i', video, '-f', 'lavfi', '-i', audio, '-vf', "select='lt(t,1)+not(mod(n,3))'",
           '-fps_mode', 'vfr', '-c:v', 'libx264', '-c:a', 'aac', str(OUT / 'vfr.mp4'))
    ffmpeg('-display_rotation', '90', '-i', str(OUT / 'clip.mp4'), '-c', 'copy', str(OUT / 'rotated.mp4'))
    ffmpeg('-f', 'lavfi', '-i', 'testsrc2=size=64x48:rate=25', '-t', '0.4', '-c:v', 'libx264', '-an',
           str(OUT / 'mute.mp4'))


def stack(frames):
    return np.concatenate([f(im) for im in frames], axis=0)


def main():
    inputs()
    w = lambda name, im, settings={}, frame=0: refcommon.write(OUT / name, im, 'media', settings, frame=frame)
    info = {}
    for name in ['grey16.png', 'grey.tif', 'rgba.png', 'orient6.jpg', 'a.dng', 'r.dng']:
        m = media.Media(OUT / name)
        w('still_' + name.replace('.', '_'), f(m.photo))
        info[name] = dict(still=True, width=m.size[0], height=m.size[1])
    # rawdev.apply at the proof size and at a thumbnail size, with each key.
    path = os.path.realpath(OUT / 'a.dng'); mtime = os.stat(path).st_mtime_ns
    for name, size, p in [('raw_exposure', (64, 48), {'RAW exposure': 10}),
                          ('raw_temp', (64, 48), {'RAW temp': 60}),
                          ('raw_mixed_thumb', (32, 24), {'RAW exposure': -7, 'RAW temp': -35, 'RAW tint': 60})]:
        w(name, f(rawdev.encode(path, mtime, size, p)), p)
    for name in ['clip.mp4', 'vfr.mp4', 'rotated.mp4', 'mute.mp4']:
        m = media.Media(OUT / name)
        rot = json.loads(sp.check_output(['ffprobe', '-v', 'error', '-of', 'json', '-show_streams', str(m.path)]))
        rot = next((int(d.get('rotation', 0)) for s in rot['streams'] if s['codec_type'] == 'video'
                    for d in s.get('side_data_list', []) if 'rotation' in d), 0)
        info[name] = dict(still=False, width=m.size[0], height=m.size[1], duration=m.duration,
                          fps=[m.fps.numerator, m.fps.denominator], audio=m.audio, rotation=rot,
                          timestamps=list(transport.timestamps(m.path)),
                          peaks=transport.peaks(m.path).tolist())
        # preview.Seek at a few times, scaled to 48 wide; then playback-style frames at 12 fps, 40 wide.
        times = [t for t in (0, .25, .31, .5, .9583, 1.79) if t < m.duration - .05]
        w(name.replace('.', '_') + '_seek', stack(next(m.frames(max(0, t - .0005), m.duration, 48)) for t in times),
          {'times': ','.join(map(repr, times))})
        w(name.replace('.', '_') + '_play', stack(m.frames(.2, .75, 40, Fraction(12))))
        info[name]['play_frames'] = len(list(m.frames(.2, .75, 40, Fraction(12))))
        info[name]['all_frames'] = len(list(m.frames(0, m.duration, 80)))
    w('rotated_full', f(next(media.Media(OUT / 'rotated.mp4').frames(.5, 1))))
    # PIL thumbnail (main.Desk.load proxies) on a chart crop: reduce + bicubic. A box larger than the
    # image leaves it unchanged (checked in the test without a file).
    src = Image.fromarray((refcommon.chart(600, 300, 211, 153) * 255).astype('uint8'))
    w('proxy_input', f(src))
    for name, box in [('proxy_small', (50, 40)), ('proxy_wide', (100, 20)), ('proxy_odd', (67, 67))]:
        t = src.copy(); t.thumbnail(box)
        w(name, f(t), {'box': f'{box[0]}x{box[1]}'})
    (OUT / 'media.json').write_text(json.dumps(info, indent=1, sort_keys=True) + '\n')


if __name__ == '__main__':
    main()
