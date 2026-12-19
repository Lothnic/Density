"""Real FFmpeg exports for each working codec, the pre-export dialog, batch --codec and cancel safety."""
import json
import os
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory
from unittest.mock import patch

import batch
import media
import vcodec
from engine import defaults

EXPECT = {  # encoder key -> (codec_name, pix_fmt, audio codec)
    'x264': ('h264', 'yuv420p', 'aac'), 'nvenc': ('h264', 'yuv420p', 'aac'),
    'x265': ('hevc', 'yuv420p10le', 'aac'), 'hevc_nvenc': ('hevc', 'yuv420p10le', 'aac'),
    'prores_hq': ('prores', 'yuv422p10le', 'pcm_s16le'), 'prores_4444': ('prores', 'yuv444p12le', 'pcm_s16le'),  # decoder reports 12-bit
    'dnxhr_hq': ('dnxhd', 'yuv422p', 'pcm_s16le'), 'dnxhr_hqx': ('dnxhd', 'yuv422p10le', 'pcm_s16le'),
    'svtav1': ('av1', 'yuv420p10le', 'aac'), 'av1_nvenc': ('av1', 'yuv420p10le', 'aac'),
}


def streams(path):
    return json.loads(sp.check_output(['ffprobe', '-v', 'error', '-of', 'json', '-show_streams', str(path)]))['streams']


def main(folder):
    source = folder / 'source.mp4'
    sp.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=320x180:rate=24',
            '-f', 'lavfi', '-i', 'sine=frequency=440', '-t', '1',
            '-c:v', 'libx264', '-c:a', 'aac', str(source)], check=True)
    original = source.read_bytes()
    clip = media.Media(source)
    assert clip.audio
    assert set(vcodec.VIDEO) == set(vcodec.PIX) == {e for c in vcodec.CODECS.values() for e in c[2]}

    keys = vcodec.available(clip.size, clip.fps)
    print('Working codecs:', ', '.join(keys))
    assert 'x264' in keys
    for key in keys:
        if key in ('auto', 'nvenc'):
            continue
        target = folder / f'{key}.{vcodec.CODECS[key][1]}'
        clip.export(target, defaults, .25, .75, encoder=key)
        v, a = streams(target)
        assert (v['codec_name'], v['pix_fmt'], a['codec_name']) == EXPECT[clip.last_encoder], (key, v['pix_fmt'])
        assert abs(float(v.get('duration') or a['duration']) - .5) < .06
        text = vcodec.describe(key, clip.size, clip.fps, clip.audio)
        assert 'Pixel format' in text and 'Bit depth' in text and 'Range  Limited' in text and '24.000 fps' in text
    works = vcodec.works
    with patch.object(vcodec, 'works', lambda enc, *a: 'nvenc' not in enc and works(enc, *a)):
        for key, enc in [('h265', 'x265'), ('av1', 'svtav1')]:
            if enc in vcodec.candidates(key, clip.size, clip.fps):
                clip.export(folder / f'cpu_{key}.mp4', defaults, .25, .75, encoder=key)
                assert clip.last_encoder == enc
                assert streams(folder / f'cpu_{key}.mp4')[0]['pix_fmt'] == EXPECT[enc][1]
    quiet = folder / 'quiet.mp4'
    clip.export(quiet, defaults, .25, .75, encoder='x264', audio=False)
    assert [s['codec_type'] for s in streams(quiet)] == ['video']
    assert 'Audio  Off' in vcodec.describe('x264', clip.size, clip.fps, True, False)
    assert 'source has no audio' in vcodec.describe('x264', clip.size, clip.fps, False)

    # An encoder missing from `ffmpeg -encoders` is never offered, and asking for it fails before writing.
    with patch.object(vcodec, 'works', return_value=False):
        assert vcodec.available(clip.size, clip.fps) == []
        try:
            clip.export(folder / 'none.mov', defaults, .25, .75, encoder='prores_hq')
        except ValueError as exc:
            assert 'ProRes 422 HQ' in str(exc)
        else:
            raise AssertionError('Unavailable codec must fail')
        assert not (folder / 'none.mov').exists()

    # Cancel mid-encode: no output, no temp folder, source untouched, existing output untouched.
    pro = 'prores_hq' if 'prores_hq' in keys else 'x264'
    events = []
    cancelled = folder / 'cancel.mov'
    clip.export(cancelled, defaults, .25, .75, events.append, cancel=lambda: len(events) >= 2, encoder=pro)
    assert not cancelled.exists() and clip.last_encoder is None
    existing = folder / f'{pro}.{vcodec.CODECS[pro][1]}'
    kept = existing.read_bytes()
    try:
        clip.export(existing, defaults, .25, .75, encoder=pro)
    except ValueError:
        pass
    else:
        raise AssertionError('Existing output must not be replaced')
    assert existing.read_bytes() == kept and source.read_bytes() == original
    assert not any(p.is_dir() for p in folder.iterdir())

    # batch --codec picks the container and the encoder.
    out = folder / 'batch'
    with patch.dict(os.environ, {'LUMEN_ENCODER': 'x264'}):
        assert batch.main(['-o', str(out), '--codec', pro, str(source)]) == 0
    made = out / f'source_lumen.{vcodec.CODECS[pro][1]}'
    assert streams(made)[0]['codec_name'] == EXPECT[pro][0]
    try:
        batch.arguments().parse_args(['--codec', 'bogus'])
    except SystemExit:
        pass
    else:
        raise AssertionError('Unknown codec must be rejected')

    # Pre-export dialog lists only working codecs and reports the choice.
    from PyQt5.QtWidgets import QApplication
    app = QApplication.instance() or QApplication([])
    box = vcodec.dialog(None, clip, 'x264')
    assert [box.pick.itemData(i) for i in range(box.pick.count())] == keys
    assert box.choice() == ('x264', True) and 'yuv420p' in box.info.text()
    box.sound.setChecked(False)
    assert box.choice() == ('x264', False) and 'Audio  Off' in box.info.text()
    print('PASS codec probe, H.265/ProRes/DNxHR/AV1 exports, audio choice, dialog, batch --codec and cancel safety')


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        main(Path(tmp))
