"""Batch runner regression tests using generated media in a temporary directory."""
import contextlib
import io
import json
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

import numpy as np
from PIL import Image

import batch
from engine import defaults, looks, render


def invoke(*args, status=0):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        try:
            code = batch.main([str(item) for item in args])
        except SystemExit as exc:
            code = exc.code
    assert code == status, (code, err.getvalue())
    return out.getvalue().splitlines(), err.getvalue()


def test_batch():
    name = 'Kodak Gold 200'
    assert name in invoke('--list-presets')[0]
    with TemporaryDirectory() as folder:
        root = Path(folder)
        photo = root / 'test image.png'
        im = Image.fromarray(np.random.default_rng(3).integers(0, 256, (56, 96, 3), dtype='uint8'))
        im.save(photo)
        clip = root / 'test clip.mp4'
        subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=160x96:rate=12',
                        '-f', 'lavfi', '-i', 'sine=frequency=330', '-t', '1', '-c:v', 'libx264',
                        '-c:a', 'aac', str(clip)], check=True)
        out = root / 'rendered'
        png, mp4 = out / 'test image_lumen.png', out / 'test clip_lumen.mp4'
        paths, log = invoke('-o', out, '--preset', name, '--physical', '--seed', 59, '--grain', 37,
                            '--start', .25, '--end', .75, photo, clip)
        assert paths == [str(png), str(mp4)] and log.count('100%') == 2
        grade = defaults | looks[name] | dict(Physical=1, Seed=59, Grain=37)
        with Image.open(png) as result:
            assert result.tobytes() == render(im, grade).tobytes()
        streams = json.loads(subprocess.check_output(['ffprobe', '-v', 'error', '-of', 'json',
                                                      '-show_streams', str(mp4)]))['streams']
        assert [s['codec_name'] for s in streams] == ['h264', 'aac']
        assert int(streams[0]['nb_frames']) == 6

        saved = png.read_bytes()
        invoke('-o', out, photo, status=1)
        assert saved == png.read_bytes()
        other = root / 'other.png'
        im.save(other)
        paths, log = invoke('-o', out, '--format', 'jpg', root / 'missing.jpg', other, status=1)
        assert paths == [str(out / 'other_lumen.jpg')] and '1 rendered, 1 failed' in log
        with Image.open(paths[0]) as result:
            assert result.format == 'JPEG'

        project = root / 'grade.lumen'
        project.write_text(json.dumps(dict(version=4, settings=grade, media='missing', range=[99, 100])))
        paths, _ = invoke('-o', root / 'project', '--project', project, '--classic', '--seed', 0,
                          '--grain', 0, photo)
        with Image.open(paths[0]) as result:
            assert result.tobytes() == render(im, grade | dict(Physical=0, Grain=0, Seed=0)).tobytes()

        for bad in [dict(Grain=101), dict(Physical=True), dict(Seed=-1), dict(Unknown=1), []]:
            project.write_text(json.dumps(dict(version=4, settings=bad)))
            invoke('-o', root / 'invalid', '--project', project, photo, status=2)
        for flag, value in [('--seed', 10000), ('--grain', -1), ('--preset', 'Missing'), ('--start', 'nan')]:
            invoke('-o', root / 'invalid', flag, value, photo, status=2)
        assert not (root / 'invalid').exists()

        _, reason = invoke('-o', root / 'badtrim', '--end', 2, clip, status=1)
        assert 'Trim exceeds' in reason
        dangling = out / 'other_lumen.png'
        try:
            dangling.symlink_to(root / 'outside.png')
        except OSError:
            pass
        else:
            invoke('-o', out, other, status=1)
            assert not (root / 'outside.png').exists()


if __name__ == '__main__':
    test_batch()
    print('PASS batch photos, trimmed clip with audio, grade validation, overrides, progress and output protection')
