"""Project files (.lumen v5), media relinking and autosave recovery snapshots."""
import copy,hashlib,json,os,stat,tempfile,time
from pathlib import Path
from PyQt5.QtCore import QTimer
from PyQt5.QtWidgets import QFileDialog,QMessageBox
import stocks
from portable import data_dir

VERSION=5
MiB=1<<20
KEEP=5

def fingerprint(path):
    """Size plus SHA-256 of the first and last MiB (they overlap below 2 MiB)."""
    size=os.path.getsize(path);h=hashlib.sha256()
    with open(path,'rb') as f:
        h.update(f.read(MiB))
        if size>MiB:f.seek(max(MiB,size-MiB));h.update(f.read())
    return dict(size=size,sha256=h.hexdigest())

def record(media,stock_id,settings,span,at):
    """A v5 project for media, to be written at path `at`."""
    media=str(Path(media).resolve())
    try:rel=os.path.relpath(media,Path(at).resolve().parent)
    except ValueError:rel=None   # another drive on Windows
    # Unreachable media (unplugged drive) must not block saving the edit; relink then skips the check.
    try:fp=fingerprint(media)
    except OSError:fp={}
    return dict(version=VERSION,stock_id=stock_id,settings=settings,range=span,
                media=dict(relative=rel,absolute=media,**fp))

def read(path):
    """Load and migrate a v1-v5 project to v5."""
    d=json.loads(Path(path).read_text(encoding='utf-8'))
    if not isinstance(d,dict) or type(d.get('version'))!=int or d['version'] not in range(1,VERSION+1):
        raise ValueError('Unsupported project version')
    if d['version']<5 and not isinstance(d.get('media'),dict):d=d|dict(version=5,media=dict(relative=None,absolute=d.get('media')))
    m=d.get('media')
    if not isinstance(m,dict) or not all(isinstance(m.get(k),(str,type(None))) for k in ('relative','absolute')):
        raise ValueError('Invalid project media')
    return d

def locate(d,project):
    """Media path: relative to the project first, then absolute. None when missing."""
    m=d['media']
    for p in (m['relative'] and Path(project).resolve().parent/m['relative'],m['absolute']):
        if p and Path(p).is_file():return str(Path(p).resolve())

def matches(m,path):
    return 'sha256' not in m or fingerprint(path)==dict(size=m.get('size'),sha256=m['sha256'])

def relink(parent,m):
    """Report missing media and let the user pick a replacement. Returns a path or None."""
    if QMessageBox.question(parent,'Lumen Desk',f"Media is missing:\n{m['absolute'] or m['relative']}\n\nLocate it?")!=QMessageBox.Yes:return
    path=QFileDialog.getOpenFileName(parent,'Locate '+Path(m['absolute'] or m['relative'] or '').name)[0]
    if path and not matches(m,path) and QMessageBox.question(parent,'Lumen Desk','This file differs from the original media. Use it anyway?')!=QMessageBox.Yes:return
    return path or None

def write_atomic(path,text):
    # Replace a symlink's target, not the link, and keep an existing file's permissions.
    path=Path(os.path.realpath(path))
    with tempfile.NamedTemporaryFile('w',encoding='utf-8',dir=path.parent,prefix='.'+path.name,delete=False) as f:
        try:
            if path.exists():os.chmod(f.name,stat.S_IMODE(path.stat().st_mode))
            f.write(text);f.flush();os.fsync(f.fileno())
        except BaseException:f.close();os.unlink(f.name);raise
    try:os.replace(f.name,path)
    except BaseException:os.unlink(f.name);raise

def recovery_dir():
    return Path(os.environ.get('LUMEN_RECOVERY_DIR') or data_dir()/'LumenDesk'/'recovery')

def snapshots():
    return sorted(recovery_dir().glob('[0-9]'*20+'.lumen'))

# ponytail: one marker for all instances; per-session markers if several desks run at once.
def handled():
    try:return int((recovery_dir()/'handled').read_text())
    except (OSError,ValueError):return 0

def mark_handled(stamp=None):
    """Snapshots up to stamp (default now) no longer count as unsaved work."""
    if snapshots():write_atomic(recovery_dir()/'handled',str(stamp or time.time_ns()))

def pending():
    """Newest snapshot written after the last save or restore prompt, or None."""
    s=snapshots()
    return s[-1] if s and int(s[-1].stem)>handled() else None

def snapshot(make):
    """Write make(path) atomically as a new recovery snapshot and keep the last KEEP."""
    root=recovery_dir();root.mkdir(parents=True,exist_ok=True)
    path=root/f'{time.time_ns():020d}.lumen'
    write_atomic(path,json.dumps(make(path),indent=2))
    for old in snapshots()[:-KEEP]:old.unlink(missing_ok=True)
    return path

class Autosave:
    """Snapshot a dirty desk every LUMEN_AUTOSAVE seconds (default 60, 0 disables)."""
    def __init__(self,desk):
        self.desk=desk;self.clean=self.last=None
        self.timer=QTimer(desk);self.timer.timeout.connect(self.tick)
        seconds=float(os.environ.get('LUMEN_AUTOSAVE') or 60)
        if seconds>0:self.timer.start(int(seconds*1000))
    def state(self):
        d=self.desk
        # Keyframed values in d.p follow the playhead; the keyframes themselves are the state.
        return d.src and (d.src.path,{k:v for k,v in d.p.items() if k not in d.kf},[s.value() for s in d.bounds],json.dumps(d.kf,sort_keys=True))
    def mark(self,dirty=False):self.clean=self.last=None if dirty else self.state()
    def dirty(self):
        s=self.state();return bool(s) and s!=self.clean
    def record(self,at):
        d=self.desk
        return record(d.src.path,stocks.ids[d.p['Stock']],d.p.copy(),[s.value() for s in d.bounds],at)|dict(keyframes=copy.deepcopy(d.kf))
    def tick(self):
        s=self.state()
        if not s or s==self.clean or s==self.last:return
        try:snapshot(lambda at:self.record(at)|dict(project=self.desk.project));self.last=s
        except OSError as e:self.desk.status.setText(f'Autosave failed  /  {e.strerror}')

def offer_recovery(desk):
    """On launch: offer to restore the newest unsaved snapshot into desk."""
    path=pending()
    if not path:return
    if QMessageBox.question(desk,'Lumen Desk','Restore the unsaved edit from your last session?')==QMessageBox.Yes:
        desk.load(str(path))
        if desk.src:
            desk.project=json.loads(path.read_text(encoding='utf-8')).get('project')
            desk.autosave.mark(dirty=True)
        else:
            # Restore failed (missing media...): set the snapshot aside, out of pruning, and say where.
            kept=path.with_name('kept-'+path.name);os.replace(path,kept)
            desk.warn(f'The unsaved edit was kept at\n{kept}\nOpen it with Open edit once its media is available.')
    mark_handled(int(path.stem))
