"""Media library. library.json (imported folders and files) plus the files on disk are the
source of truth; library.sqlite and thumbs/ are a cache that scan() rebuilds from them."""
import os,json,hashlib,sqlite3
from pathlib import Path
from threading import Event
from PIL import Image
from PyQt5.QtCore import QObject,QRunnable,QThreadPool,Qt,QSize,pyqtSignal
from PyQt5.QtGui import QIcon,QPixmap
from PyQt5.QtWidgets import QWidget,QVBoxLayout,QHBoxLayout,QLineEdit,QPushButton,QListWidget,QListWidgetItem,QLabel,QFileDialog
from media import Media
import projects
from portable import data_dir

import rawdev
# Allowlist: the background scan must never feed untrusted files to Ghostscript (.eps/.ps) or other exotic decoders.
PHOTO={'.jpg','.jpeg','.png','.tif','.tiff','.webp','.bmp',*rawdev.EXTS}
VIDEO={'.mp4','.mov','.m4v','.mkv','.avi','.webm','.mts','.m2ts','.mxf','.mpg','.mpeg'}
SCHEMA='''create table if not exists items(path text primary key,name text,kind text,fingerprint text,
size integer,width integer,height integer,duration real,mtime real,thumb text,media text)'''

def home():
    return Path(os.environ.get('LUMEN_LIBRARY_DIR') or data_dir()/'LumenDesk'/'library')

def connect():
    home().mkdir(parents=True,exist_ok=True);f=home()/'library.sqlite'
    for retry in (True,False):
        db=sqlite3.connect(f,timeout=30)
        try:db.execute(SCHEMA);return db
        except sqlite3.DatabaseError as e:
            db.close()
            # A corrupt cache is rebuilt by scan(). Locked or busy is an OperationalError: never delete then.
            if not retry or isinstance(e,sqlite3.OperationalError):raise
            f.unlink()

def sources():
    f=home()/'library.json'
    return json.loads(f.read_text()) if f.exists() else dict(folders=[],files=[])

def _save_sources(s):
    home().mkdir(parents=True,exist_ok=True)
    tmp=home()/'library.json.tmp';tmp.write_text(json.dumps(s,indent=2));os.replace(tmp,home()/'library.json')

def add(path):
    """Register a folder or a single file. Call scan() afterwards."""
    p=str(Path(path).resolve());s=sources();key='folders' if Path(p).is_dir() else 'files'
    if p not in s[key]:s[key].append(p);_save_sources(s)

def kind(path):
    e=Path(path).suffix.lower()
    return 'project' if e=='.lumen' else 'photo' if e in PHOTO else 'video' if e in VIDEO else None

def fingerprint(path):
    # ponytail: size + head + tail, not a full hash; full sha256 if collisions ever matter.
    h=hashlib.sha256();n=os.path.getsize(path);h.update(str(n).encode())
    with open(path,'rb') as f:
        h.update(f.read(1<<16))
        if n>1<<17:f.seek(-(1<<16),2);h.update(f.read())
    return h.hexdigest()[:32]

def _thumb(src,fp):
    out=home()/'thumbs'/(fp+'.jpg')
    if not out.exists():
        out.parent.mkdir(parents=True,exist_ok=True)
        im=src.photo.copy() if src.photo else next(src.frames(0,src.duration,256))
        im.thumbnail((256,256));tmp=out.with_suffix('.tmp.jpg');im.save(tmp,quality=85);os.replace(tmp,out)
    return str(out)

def _index(db,path,old):
    st=os.stat(path);k=kind(path)
    if old and old[0]==st.st_mtime and old[1]==st.st_size:return
    row=dict(path=path,name=Path(path).name,kind=k,size=st.st_size,mtime=st.st_mtime,fingerprint=None,
             width=None,height=None,duration=None,thumb=None,media=None)
    if k=='project':d=projects.read(path);row['media']=projects.locate(d,path) or d['media']['absolute']
    else:
        src=Media(path);row.update(fingerprint=fingerprint(path),width=src.size[0],height=src.size[1],duration=src.duration)
        row['thumb']=_thumb(src,row['fingerprint'])
    db.execute(f'insert or replace into items({",".join(row)}) values({",".join("?"*len(row))})',list(row.values()))

def scan(cancel=lambda:False):
    """Bring the index in line with library.json and the disk. Returns paths that failed to index."""
    s=sources();found={p for p in s['files'] if os.path.isfile(p)}
    for root in s['folders']:
        for d,dirs,files in os.walk(root):
            dirs[:]=[x for x in dirs if not x.startswith('.')]
            found|={os.path.join(d,f) for f in files if kind(f) and not f.startswith('.')}
    db=connect();errors=[]
    try:
        known={p:(m,n) for p,m,n in db.execute('select path,mtime,size from items')}
        for p in sorted(found):
            if cancel():return errors
            try:_index(db,p,known.get(p))
            except Exception:errors.append(p);found.discard(p)
            db.commit()
        # Media used by an indexed project stays listed, flagged missing, until relinked.
        for (m,) in db.execute("select distinct media from items where kind='project' and media is not null").fetchall():
            if m in found:continue
            if os.path.isfile(m) and kind(m):
                try:_index(db,m,known.get(m));found.add(m);continue
                except Exception:pass
            db.execute('insert or ignore into items(path,name,kind) values(?,?,?)',(m,Path(m).name,kind(m) or 'video'))
            found.add(m)
        db.executemany('delete from items where path=?',[(p,) for p in set(known)-found])
        db.commit()
    finally:db.close()
    return errors

def search(text=''):
    db=connect()
    try:
        rows=db.execute('''select i.path,i.name,i.kind,i.width,i.height,i.duration,coalesce(i.thumb,m.thumb),i.media
            from items i left join items m on m.path=i.media where i.name like ? escape '\\' order by i.kind='project' desc,i.name''',
            ('%'+text.replace('\\','\\\\').replace('%','\\%').replace('_','\\_')+'%',)).fetchall()
    finally:db.close()
    keys='path name kind width height duration thumb media'.split()
    out=[dict(zip(keys,r)) for r in rows]
    for r in out:r['missing']=not os.path.isfile(r['path']) or bool(r['media'] and not os.path.isfile(r['media']))
    return out

def relink(old,new):
    """Point every indexed project that uses `old` at `new`. Rewrites the .lumen files so the fix
    survives a rebuild. Returns the number of projects updated."""
    new=str(Path(new).resolve());db=connect()
    try:edits=[p for (p,) in db.execute("select path from items where kind='project' and media=?",(old,))]
    finally:db.close()
    for p in edits:
        d=projects.read(p);d['media']=projects.record(new,None,None,None,p)['media']
        projects.write_atomic(p,json.dumps(d,indent=2))
    s=sources()
    if old in s['files']:s['files'].remove(old)
    if new not in s['files'] and not any(new.startswith(f.rstrip(os.sep)+os.sep) for f in s['folders']):
        s['files'].append(new)
    _save_sources(s)
    return len(edits)


class _Signals(QObject):done=pyqtSignal(list)

class Scan(QRunnable):
    """Probing, hashing and thumbnails all run here, off the UI thread, on their own connection."""
    def __init__(self,stop):
        super().__init__();self.stop=stop;self.signals=_Signals()
    def run(self):
        try:errors=scan(self.stop.is_set)
        except Exception as e:errors=[str(e)]
        if not self.stop.is_set():self.signals.done.emit(errors)

class Library(QWidget):
    def __init__(self,desk):
        super().__init__();self.desk=desk;self.busy=self.again=False;self.stop=Event()
        self.setFixedWidth(260);self.hide()
        v=QVBoxLayout(self);v.setContentsMargins(0,0,0,0)
        h=QHBoxLayout();v.addLayout(h)
        for text,fn in [('Import folder',self.import_folder),('Rescan',self.rescan),('Relink',self.relink)]:
            b=QPushButton(text);b.clicked.connect(lambda _,f=fn:f());h.addWidget(b)
        self.query=QLineEdit();self.query.setPlaceholderText('Search by name');v.addWidget(self.query)
        self.query.textChanged.connect(self.refresh)
        self.list=QListWidget();self.list.setIconSize(QSize(72,72));v.addWidget(self.list)
        self.list.itemDoubleClicked.connect(self.open)
        self.note=QLabel('');self.note.setObjectName('info');self.note.setWordWrap(True);v.addWidget(self.note)
    def showEvent(self,e):
        self.refresh();self.rescan()
    def refresh(self):
        self.list.clear()
        for r in search(self.query.text()):
            info='MISSING' if r['missing'] else 'Project' if r['kind']=='project' else f"{r['width']} × {r['height']}"+(f"  {r['duration']:.1f} s" if r['duration'] else '')
            it=QListWidgetItem(f"{r['name']}\n{info}");it.setData(Qt.UserRole,r);it.setToolTip(r['path'])
            if r['thumb'] and os.path.isfile(r['thumb']):it.setIcon(QIcon(QPixmap(r['thumb'])))
            self.list.addItem(it)
    def rescan(self):
        if self.busy:self.again=True;return
        self.busy=True;self.note.setText('Scanning…')
        job=Scan(self.stop);job.signals.done.connect(self.scanned);QThreadPool.globalInstance().start(job)
    def scanned(self,errors):
        self.busy=False;self.refresh()
        self.note.setText(f'{len(errors)} files could not be read' if errors else f'{self.list.count()} items')
        if self.again:self.again=False;self.rescan()
    def import_folder(self):
        path=QFileDialog.getExistingDirectory(self,'Import a folder')
        if path:add(path);self.rescan()
    def open(self,item):
        r=item.data(Qt.UserRole)
        if r['missing']:return self.relink()
        self.desk.load(r['path'])
    def relink(self):
        item=self.list.currentItem()
        if item is None or not item.data(Qt.UserRole)['missing']:return self.note.setText('Select a missing item to relink')
        r=item.data(Qt.UserRole);old=r['media'] if r['kind']=='project' else r['path']
        new=QFileDialog.getOpenFileName(self,'Locate '+Path(old).name)[0]
        if not new:return
        try:n=relink(old,new)
        except Exception as e:return self.desk.warn(e)
        self.note.setText(f'Relinked {n} project(s)');self.rescan()
