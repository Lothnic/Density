"""Project and keyframe references for tests/test_project.cpp, written by the 1.0 code paths
(main.Desk.save, projects.Autosave, Desk.load, keyframes). Run from the repository root:
.venv/bin/python tools/ref_project.py

Each case folder holds the media and the .lumen exactly as 1.0 wrote it, with the absolute folder
replaced by @DIR@ (the test substitutes its own). expect.json holds what 1.0 loaded."""
import json, os, shutil, subprocess as sp, tempfile
from pathlib import Path
import refcommon  # noqa: F401  (1.0 modules on the path)

tmp = Path(tempfile.mkdtemp())
os.environ.update(QT_QPA_PLATFORM='offscreen', LUMEN_RECOVERY_DIR=str(tmp / 'recovery'), LUMEN_AUTOSAVE='0',
                  LUMEN_PROFILE_DIR=str(tmp / 'films'))
from PyQt5.QtWidgets import QApplication, QFileDialog  # noqa: E402
from PIL import Image  # noqa: E402
import keyframes as K  # noqa: E402
import projects  # noqa: E402
from main import Desk  # noqa: E402

OUT = refcommon.ROOT / 'tests/ref/project'
shutil.rmtree(OUT, ignore_errors=True)
OUT.mkdir(parents=True)
app = QApplication([])
expect = {}


def keep(case, work, names):
    """Copy media and .lumen files of a case, replacing the absolute folder by @DIR@."""
    (OUT / case).mkdir()
    for n in names:
        src = work / n
        if n.endswith('.lumen'):
            text = src.read_text(encoding='utf-8').replace(json.dumps(str(work))[1:-1], '@DIR@')
            (OUT / case / n).write_text(text, encoding='utf-8')
        else:
            shutil.copy(src, OUT / case / n)


def desk():
    d = Desk()
    d.warn = lambda e: (_ for _ in ()).throw(AssertionError(e))
    return d


def save(d, path):
    QFileDialog.getSaveFileName = lambda *a: (str(path), '')
    d.save()


def loaded(d):
    return dict(settings=d.p, keyframes=d.kf, range=[s.value() for s in d.bounds])


# 1. Photo, Gold preset (test_projects), plus a non-ASCII media name with a hand grade.
work = tmp / 'photo'
work.mkdir()
Image.linear_gradient('L').convert('RGB').resize((32, 32)).save(work / 'in.png')
shutil.copy(work / 'in.png', work / 'café ✓.png')
d = desk()
d.load(str(work / 'in.png'))
d.preset('Kodak Gold 200')
save(d, work / 'edit.lumen')
d.load(str(work / 'edit.lumen'))
expect['photo/edit.lumen'] = loaded(d)
d.load(str(work / 'café ✓.png'))
d.adjust('Exposure', -7)
d.adjust('Grain', 40)
d.adjust('Vignette', 25)
save(d, work / 'unicode.lumen')
d.load(str(work / 'unicode.lumen'))
expect['photo/unicode.lumen'] = loaded(d)
# Older versions: a bare media path, migrated to {relative: null, absolute}.
v5 = json.loads((work / 'edit.lumen').read_text())
old = dict(version=4, stock_id=v5['stock_id'], media=str(work / 'in.png'), settings=v5['settings'], range=v5['range'])
for v, drop in ((1, ('stock_id', 'range')), (2, ('stock_id',)), (3, ()), (4, ())):
    rec = {k: x for k, x in old.items() if k not in drop} | dict(version=v)
    if v == 1:
        rec['settings'] = dict(Exposure=12, Stock=3, Grain=20)  # sparse, as an early grade
    (work / f'v{v}.lumen').write_text(json.dumps(rec, indent=2))
    d.load(str(work / f'v{v}.lumen'))
    expect[f'photo/v{v}.lumen'] = loaded(d)
# Autosave snapshot of an unsaved edit (project null) and of a saved one.
d.load(str(work / 'in.png'))
d.adjust('Saturation', 30)
d.autosave.tick()
s1 = projects.snapshots()[-1]
shutil.copy(s1, work / 'snapshot-unsaved.lumen')
d.project = str(work / 'edit.lumen')
d.adjust('Saturation', 31)
d.autosave.tick()
shutil.copy(projects.snapshots()[-1], work / 'snapshot-saved.lumen')
# Snapshot media is relative to the recovery folder beside the case folder (../photo/in.png).
d.close()
keep('photo', work, ['in.png', 'café ✓.png', 'edit.lumen', 'unicode.lumen', 'v1.lumen', 'v2.lumen', 'v3.lumen',
                     'v4.lumen', 'snapshot-unsaved.lumen', 'snapshot-saved.lumen'])

# 2. Video with keyframes (test_keyframes): toggle, auto-key, easing, two tracks.
work = tmp / 'video'
work.mkdir()
sp.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'color=gray:size=32x24:rate=10', '-t', '1', '-c:v', 'libx264',
        '-pix_fmt', 'yuv420p', str(work / 'in.mp4')], check=True)
d = desk()
d.load(str(work / 'in.mp4'))
d.key_toggle('Exposure')
d.raw_time = .9
d.adjust('Exposure', 30)
d.raw_time = .45
d.key_ease('Exposure')
d.key_toggle('Grain')
d.raw_time = .7
d.adjust('Grain', 55)
d.key_ease('Grain')
d.key_ease('Grain')
d.bounds[0].setValue(.1)
d.bounds[1].setValue(.8)
save(d, work / 'keys.lumen')
d.load(str(work / 'keys.lumen'))
expect['video/keys.lumen'] = loaded(d)
# A first save keeps the int time 0 of a fresh clip; once loaded (keyframes.clean) times are floats.
save(d, work / 'resaved.lumen')
d.load(str(work / 'resaved.lumen'))
expect['video/resaved.lumen'] = loaded(d)
d.close()
keep('video', work, ['in.mp4', 'keys.lumen', 'resaved.lumen'])

# 3. Errors 1.0 shows on load, by project text (media: the photo case's in.png beside it).
errors = []
work = tmp / 'errors'
work.mkdir()
shutil.copy(tmp / 'photo/in.png', work / 'in.png')
base = json.loads((tmp / 'photo/edit.lumen').read_text())
base['media'] = dict(relative='in.png', absolute=None)
cases = [dict(version=6), dict(version=True), dict(version=0), [], dict(version=5, media='x.png'),
         dict(version=5, media=dict(relative=3, absolute=None)), base | dict(stock_id='USER_gone'),
         base | dict(settings=base['settings'] | dict(Grain=101)), base | dict(settings=base['settings'] | dict(Grain=True)),
         base | dict(settings=base['settings'] | dict(Grain=2.0)), base | dict(settings=base['settings'] | dict(Nope=1)),
         base | dict(stock_id='', settings=base['settings'] | dict(Renderer=1, Stock=2)),
         base | dict(stock_id='', settings=base['settings'] | dict(Stock=99)),
         base | dict(keyframes=[]), base | dict(keyframes=dict(Stock=[[0, 1, 'linear']])),
         base | dict(keyframes=dict(Grain=[[0, 500, 'linear']])), base | dict(keyframes=dict(Grain=[[0, 1, 'bounce']])),
         base | dict(keyframes=dict(Grain=[[-1, 1, 'linear']])), base | dict(keyframes=dict(Grain=[[0, 1.5, 'linear']])),
         base | dict(keyframes=dict(Grain=[[0, 1]])), base | dict(keyframes=dict(Grain={})),
         base | dict(keyframes=dict(Grain=[[True, 1, 'linear']]))]
for c in cases:
    (work / 'bad.lumen').write_text(json.dumps(c))
    got = []
    d = Desk()
    d.warn = lambda e: got.append(str(e))
    d.load(str(work / 'bad.lumen'))
    d.close()
    assert len(got) == 1, (c, got)
    errors.append(dict(project=c, error=got[0]))

# 4. Keyframe values (keyframes.value) on a dense grid, and keyframes.clean rounding and order.
kf = [[0.0, 0, 'linear'], [2.0, 20, 'ease-in-out'], [4.0, 0, 'hold'], [5.0, 30, 'linear'], [5.5, -7, 'ease-in-out'],
      [6.25, 13, 'linear']]
grid = [round(-0.5 + i * 0.01, 2) for i in range(760)]
clean_in = {'Grain': [[3, 5, 'hold'], [1, 9, 'linear'], [1.0005, 2, 'linear'], [2.675, 4, 'hold'], [0.0015, 1, 'hold'],
                      [1, 3, 'hold']], 'Vignette': [], 'Exposure': [[999999.9999, -20, 'ease-in-out']]}
values = dict(track=kf, times=grid, values=[K.value(kf, t) for t in grid], clean_in=clean_in, clean_out=K.clean(clean_in),
              numeric=sorted(K.numeric()))
(OUT / 'loads.json').write_text(json.dumps(dict(expect=expect, errors=errors, keyframes=values), indent=1) + '\n')
shutil.rmtree(tmp)
print('wrote', OUT)
