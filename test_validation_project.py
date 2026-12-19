"""Project save → reopen → save is an identity: settings, trim, preview frame, file bytes and pixels."""
import os
os.environ['QT_QPA_PLATFORM'] = 'offscreen'
import json, subprocess
from pathlib import Path
from tempfile import TemporaryDirectory
from PIL import Image
from PyQt5.QtWidgets import QApplication, QFileDialog
from engine import defaults, render
from main import Desk

app = QApplication([])
desk = Desk()
errors = []
desk.warn = errors.append


def save(path):
    QFileDialog.getSaveFileName = lambda *a: (str(path), '')
    desk.save()
    return path.read_bytes()


with TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    Image.open(Path(__file__).with_name('Test_chart.png')).convert('RGB').resize((320, 220)).save(tmp/'in.png')
    subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=160x96:rate=24', '-f', 'lavfi',
                    '-i', 'sine', '-t', '2', '-c:v', 'libx264', '-c:a', 'aac', str(tmp/'in.mp4')], check=True)
    for media in ('in.png', 'in.mp4'):
        desk.load(str(tmp/media))
        desk.preset('Kodak Gold 200')
        for k, v in {'Physical': 1, 'Seed': 77, 'Chroma': 25, 'Filter': 3, 'Output': 2, 'Years': 9,
                     'Curve Red 64': -7, 'Blue Hue': 12, 'Exposure': 3}.items():
            desk.choice(k, v)
        if desk.src.duration:
            for spin, v in zip(desk.bounds, (.5, 1.25)):
                spin.setValue(v)
        state, raw, frame = desk.p.copy(), desk.raw, desk.frame
        first = save(tmp/'a.lumen')
        desk.preset('Clean')
        desk.load(str(tmp/'a.lumen'))
        assert desk.p == state and save(tmp/'b.lumen') == first, media
        assert [s.value() for s in desk.bounds] == json.loads(first)['range']
        if desk.src.duration:
            assert json.loads(first)['range'] == [.5, 1.25] and desk.frame == 12
            raw = next(desk.src.frames(.5, desk.src.duration, 1100))
        else:
            assert desk.frame == frame == 0
        assert desk.raw.tobytes() == raw.tobytes()
        assert render(desk.raw, desk.p, desk.frame).tobytes() == render(raw, state, desk.frame).tobytes()
    # An older project with only a few keys reopens with defaults for every newer control.
    (tmp/'old.lumen').write_text(json.dumps(dict(version=1, media=str(tmp/'in.png'), settings={'Exposure': 5})))
    desk.load(str(tmp/'old.lumen'))
    assert desk.p == defaults | {'Exposure': 5}
    desk.src.export(tmp/'old.png', desk.p)
    with Image.open(tmp/'old.png') as out:
        assert out.tobytes() == render(desk.src.photo, defaults | {'Exposure': 5}).tobytes()
assert not errors, errors
desk.close()
print('PASS project save/reopen identity for photo and trimmed clip: settings, range, frame, bytes, pixels; v1 defaults')
