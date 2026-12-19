"""Exercise real FFmpeg exports and the optional NVENC selection policy."""
import json
import os
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory
from unittest.mock import patch

import media
from engine import defaults


def verify(path):
    streams = json.loads(sp.check_output([
        'ffprobe', '-v', 'error', '-of', 'json', '-show_streams', str(path)
    ]))['streams']
    assert [s['codec_name'] for s in streams] == ['h264', 'aac']
    assert int(streams[0]['nb_frames']) == 12
    assert streams[0]['pix_fmt'] == 'yuv420p'
    assert all(abs(float(s['duration']) - .5) < .05 for s in streams)


def main(folder):
    source = folder / 'source.mp4'
    sp.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=320x180:rate=24',
            '-f', 'lavfi', '-i', 'sine=frequency=440', '-t', '1',
            '-c:v', 'libx264', '-c:a', 'aac', str(source)], check=True)
    clip = media.Media(source)
    available = media.nvenc_available(clip.size, clip.fps)
    print('NVENC encode probe:', 'passed' if available else 'unavailable')
    for mode, expected in [(None, 'x264'), ('x264', 'x264'),
                           ('auto', 'nvenc' if available else 'x264'),
                           ('nvenc', 'nvenc' if available else None)]:
        target = folder / f'{mode}.mp4'
        if mode is None:
            os.environ.pop('LUMEN_ENCODER', None)
        else:
            os.environ['LUMEN_ENCODER'] = mode
        if expected is None:
            try:
                clip.export(target, defaults, .25, .75)
            except ValueError as exc:
                assert 'NVENC' in str(exc)
            else:
                raise AssertionError('Strict NVENC should have failed')
            assert not target.exists()
        else:
            clip.export(target, defaults, .25, .75)
            assert clip.last_encoder == expected
            verify(target)

    os.environ['LUMEN_ENCODER'] = 'nvenc'
    with patch.object(media, 'nvenc_available', side_effect=AssertionError('Unexpected probe')):
        clip.export(folder / 'override.mp4', defaults, .25, .75, encoder='x264')
        assert clip.last_encoder == 'x264'
        verify(folder / 'override.mp4')
    os.environ['LUMEN_ENCODER'] = 'auto'
    with patch.object(media, 'nvenc_available', return_value=True):
        # Force a real FFmpeg failure after probing and ensure no partial file is reused.
        invalid = ['-c:v', 'invalid_encoder_for_test']
        popen = sp.Popen
        def failing_encode(cmd, **kwargs):
            if invalid[1] in cmd:
                kwargs['stderr'] = sp.DEVNULL
            return popen(cmd, **kwargs)
        with patch.dict(media._VIDEO, nvenc=invalid), patch.object(sp, 'Popen', failing_encode):
            events = []
            target = folder / 'retry.mp4'
            clip.export(target, defaults, .25, .75, events.append)
            assert clip.last_encoder == 'x264'
            assert events == sorted(set(events)) and events[-1] == 100
            verify(target)
        with patch.object(media, 'render', side_effect=ValueError('grade failed')) as render:
            try:
                clip.export(folder / 'failed.mp4', defaults, .25, .75)
            except ValueError as exc:
                assert str(exc) == 'grade failed'
            else:
                raise AssertionError('Render error must propagate')
            assert render.call_count == 1 and not (folder / 'failed.mp4').exists()

    with patch.object(media, 'nvenc_available', return_value=False):
        events = []
        path = folder / 'cancel.mp4'
        clip.export(path, defaults, .25, .75, events.append, cancel=lambda: len(events) >= 3)
        assert len(events) == 3 and not path.exists() and clip.last_encoder is None
    original = source.read_bytes()
    try:
        clip.export(source, defaults)
    except ValueError:
        pass
    else:
        raise AssertionError('No source overwrite')
    assert source.read_bytes() == original
    assert not any(path.is_dir() for path in folder.iterdir())
    print('PASS default x264, auto, strict NVENC, encode retry, trim, AAC, cancellation and overwrite guard')


if __name__ == '__main__':
    with TemporaryDirectory() as tmp, patch.dict(os.environ):
        main(Path(tmp))
