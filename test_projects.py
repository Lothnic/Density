"""v5 projects: migration, relative/absolute media, relink fingerprint, autosave recovery."""
import os,tempfile,json,shutil
from pathlib import Path
tmp=Path(tempfile.mkdtemp())
os.environ.update(QT_QPA_PLATFORM='offscreen',LUMEN_RECOVERY_DIR=str(tmp/'recovery'),LUMEN_AUTOSAVE='0')
from PyQt5.QtWidgets import QApplication,QFileDialog,QMessageBox
from PIL import Image
import projects
from main import Desk

big=tmp/'big.bin';big.write_bytes(os.urandom(3*projects.MiB))
f=projects.fingerprint(big)
with open(big,'r+b') as h:h.seek(projects.MiB+5);h.write(b'x')   # middle bytes are not hashed
assert projects.fingerprint(big)==f and f['size']==3*projects.MiB
with open(big,'r+b') as h:h.seek(-1,2);h.write(b'y' if h.read(1)!=b'y' else b'z')
assert projects.fingerprint(big)!=f

app=QApplication([])
desk=Desk();errors=[];desk.warn=errors.append
work=tmp/'work';work.mkdir()
Image.linear_gradient('L').convert('RGB').save(work/'in.png')
desk.load(str(work/'in.png'));desk.preset('Kodak Gold 200');state=desk.p.copy()
assert desk.autosave.dirty()
QFileDialog.getSaveFileName=lambda *a:(str(work/'edit.lumen'),'')
desk.save();assert not desk.autosave.dirty() and desk.project==str(work/'edit.lumen')
d=json.loads((work/'edit.lumen').read_text())
assert d['version']==5 and d['media']['relative']=='in.png' and d['media']['absolute']==str(work/'in.png')
assert d['media']['size']==(work/'in.png').stat().st_size and len(d['media']['sha256'])==64
assert not [p for p in work.iterdir() if p.name.startswith('.')]

def reopen(path):
    desk.preset('Clean');desk.load(str(path));return desk.p==state
# Moved together: relative path wins.
shutil.copytree(work,tmp/'moved');assert reopen(tmp/'moved/edit.lumen') and desk.src.path==str(tmp/'moved/in.png')
# Project alone moved: absolute fallback.
shutil.copy(work/'edit.lumen',tmp/'alone.lumen')
assert reopen(tmp/'alone.lumen') and desk.src.path==str(work/'in.png')
# v4 migrates to an absolute reference.
v4=dict(version=4,stock_id=d['stock_id'],media=str(work/'in.png'),settings=d['settings'],range=d['range'])
(tmp/'old.lumen').write_text(json.dumps(v4));assert reopen(tmp/'old.lumen') and not errors
assert projects.read(tmp/'old.lumen')['media']==dict(relative=None,absolute=str(work/'in.png'))
for bad in (dict(version=6),dict(version=True),dict(version=5,media='x.png')):
    (tmp/'bad.lumen').write_text(json.dumps(bad));desk.load(str(tmp/'bad.lumen'))
assert len(errors)==3;errors.clear()

# Missing media: relink checks the fingerprint.
os.rename(work/'in.png',work/'renamed.png');asked=[]
def question(parent,title,text,*a):asked.append(text);return answers.pop(0)
QMessageBox.question=question
QFileDialog.getOpenFileName=lambda *a:(str(pick),'')
answers=[QMessageBox.No];desk.src=None;desk.load(str(work/'edit.lumen'))
assert desk.src is None and 'missing' in asked[-1] and not errors
answers=[QMessageBox.Yes,QMessageBox.No];pick=tmp/'other.png';Image.new('RGB',(4,4)).save(pick)
desk.load(str(work/'edit.lumen'));assert desk.src is None and 'differs' in asked[-1]
answers=[QMessageBox.Yes];pick=work/'renamed.png';desk.preset('Clean')
desk.load(str(work/'edit.lumen'));assert desk.p==state and desk.src.path==str(pick) and desk.autosave.dirty()
assert not answers and not errors

# Autosave: only dirty, distinct states; keeps five; offers the newest unsaved one.
desk.autosave.mark();desk.autosave.tick();assert not projects.snapshots()
for i in range(7):desk.adjust('Exposure',i+1);desk.autosave.tick();desk.autosave.tick()
snaps=projects.snapshots();assert len(snaps)==5 and projects.pending()==snaps[-1]
rec=json.loads(snaps[-1].read_text());assert rec['project']==str(work/'edit.lumen') and rec['settings']['Exposure']==7
want=desk.p.copy();desk2=Desk();desk2.warn=errors.append
answers=[QMessageBox.Yes];projects.offer_recovery(desk2)
assert desk2.p==want and desk2.project==str(work/'edit.lumen') and desk2.autosave.dirty() and not errors
assert projects.pending() is None
answers=[];projects.offer_recovery(desk2)   # nothing left to offer
desk2.adjust('Exposure',-3);desk2.autosave.tick();assert projects.pending()
desk2.save();assert projects.pending() is None   # saving clears the offer
desk.close();desk2.close();shutil.rmtree(tmp)
# Restore that fails keeps the snapshot aside instead of losing it.
desk2.adjust('Exposure',5);desk2.autosave.tick();snap=projects.pending()
rec=json.loads(snap.read_text());rec['media']=dict(relative=None,absolute='/nonexistent/x.png');snap.write_text(json.dumps(rec))
answers=[QMessageBox.Yes,QMessageBox.No]
desk3=Desk();desk3.warn=errors.append;projects.offer_recovery(desk3)
assert projects.pending() is None and snap.with_name('kept-'+snap.name).exists() and 'kept' in str(errors[-1])
desk3.close()
# Saving keeps permissions and survives unreachable media.
t=tmp/'perm.lumen';t.write_text('{}');os.chmod(t,0o664);projects.write_atomic(t,'{}');assert t.stat().st_mode&0o777==0o664
assert 'sha256' not in projects.record(tmp/'gone.png',None,{},[0,0],t)['media']
print('PASS v5 save, fingerprint, relative/absolute resolve, v4 migration, relink check, autosave keep-5, recovery offer')
