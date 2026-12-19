"""Library index: folder import, search, thumbnails off the UI thread, missing/relink, DB rebuild."""
import os,json,tempfile,time,subprocess as sp
from pathlib import Path
os.environ['QT_QPA_PLATFORM']='offscreen'
tmp=tempfile.TemporaryDirectory();d=Path(tmp.name)
os.environ['LUMEN_LIBRARY_DIR']=str(d/'data')
from PIL import Image
from PyQt5.QtWidgets import QApplication,QFileDialog
import library
app=QApplication([])
shots=d/'shots';(shots/'sub').mkdir(parents=True)
Image.new('RGB',(64,48),'red').save(shots/'beach.png')
Image.new('RGB',(30,20),'blue').save(shots/'sub'/'city_night.jpg')
(shots/'notes.txt').write_text('skip me')
sp.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=size=160x90:rate=24','-t','1','-c:v','libx264',str(shots/'clip.mp4')],check=True)
moved=d/'elsewhere';moved.mkdir()
Image.new('RGB',(10,10),'green').save(moved/'portrait.png')
(shots/'portrait.lumen').write_text(json.dumps(dict(version=4,media=str(d/'gone'/'portrait.png'),settings={})))
library.add(shots)
assert library.scan()==[]
rows={r['name']:r for r in library.search()}
assert set(rows)=={'beach.png','city_night.jpg','clip.mp4','portrait.lumen','portrait.png'},rows
assert rows['beach.png']['width']==64 and rows['beach.png']['kind']=='photo' and Path(rows['beach.png']['thumb']).exists()
assert rows['clip.mp4']['kind']=='video' and abs(rows['clip.mp4']['duration']-1)<.1 and Path(rows['clip.mp4']['thumb']).exists()
assert rows['portrait.lumen']['missing'] and rows['portrait.png']['missing'] and not rows['beach.png']['missing']
assert [r['name'] for r in library.search('city')]==['city_night.jpg'] and library.search('%')==[]

def snapshot():
    keep='path name kind width height duration thumb media missing'.split()
    return sorted(tuple(r[k] for k in keep) for r in library.search())
before=snapshot()
(d/'data'/'library.sqlite').unlink()
assert library.scan()==[] and snapshot()==before,'rebuild after deleting the DB'

assert library.relink(str(d/'gone'/'portrait.png'),moved/'portrait.png')==1
assert json.loads((shots/'portrait.lumen').read_text())['media']['absolute']==str((moved/'portrait.png').resolve())
library.scan()
rows={r['name']:r for r in library.search()}
assert not rows['portrait.lumen']['missing'] and rows['portrait.lumen']['thumb'] and rows['portrait.png']['width']==10
(d/'data'/'library.sqlite').unlink();library.scan()
assert not {r['name']:r for r in library.search()}['portrait.lumen']['missing'],'relink survives rebuild'

(shots/'beach.png').unlink();library.scan()
assert 'beach.png' not in [r['name'] for r in library.search()]

# Dock: scan runs on the pool, UI stays responsive, double-click opens in the desk.
class Desk:
    loaded=[]
    def load(self,p):self.loaded.append(p)
    def warn(self,e):raise AssertionError(e)
w=library.Library(Desk())
QFileDialog.getExistingDirectory=lambda *a:str(moved)
w.show();w.import_folder()
deadline=time.time()+30
while (w.busy or w.again) and time.time()<deadline:app.processEvents();time.sleep(.01)
assert not w.busy and w.list.count()==4
w.query.setText('clip');assert w.list.count()==1
w.open(w.list.item(0));assert Desk.loaded==[str(shots/'clip.mp4')]
w.stop.set()
# Allowlisted photo types only; a project with no media path or a corrupt cache never breaks a scan.
assert library.kind('a.eps') is None and library.kind('a.ps') is None and library.kind('a.dng')=='photo'
(shots/'null.lumen').write_text(json.dumps(dict(version=5,settings={},media=dict(relative='gone.mp4',absolute=None))))
assert library.scan()==[]
(d/'data'/'library.sqlite').write_bytes(b'not a database'*100)
assert library.scan()==[] and library.search()
print('PASS library index, search, thumbnails, missing + relink, rebuild from folders, dock')
