import os
os.environ['QT_QPA_PLATFORM']='offscreen'
from main import *
from PIL import Image
import tempfile,filmlab,stocks
app=QApplication([])

# Every module key is a real setting, and modules do not overlap.
mods=filmlab.modules();keys=[k for v in mods.values() for k in v]
assert len(keys)==len(set(keys)) and set(keys)<=set(defaults)
missing=set(defaults)-set(keys)-set(filmlab.initial)
if missing:print('note: keys outside any module:',sorted(missing))
assert all(defaults[k]==0 for k in filmlab.initial)

# Bypassing a module renders exactly like that module at defaults.
im=Image.linear_gradient('L').convert('RGB').resize((96,64))
p=defaults|looks['Home movie']|dict(Stock=stocks.ids.index('GOLD_200'),Mix=70,Years=12,Filter=2,Output=2,Grade=6,
    Exposure=5,Leak=40,Physical=1,Gauge=2,**{'Red Hue':20})
for n,ks in mods.items():
    a=render(im,p|{'Bypass '+n:1}).tobytes()
    b=render(im,p|{k:defaults[k] for k in ks}).tobytes()
    assert a==b,n
assert render(im,p).tobytes()!=render(im,p|{'Bypass Light':1}).tobytes()
all_off=p|{k:1 for k in filmlab.initial}
assert render(im,all_off).tobytes()==im.tobytes()
tube=defaults|dict(Renderer=2,**{'Bypass Stock':1})
assert render(im,tube).tobytes()==im.tobytes()

# Numeric entry parsing.
assert filmlab.parse('Exposure','+1.5')==15 and filmlab.parse('Mix','80%')==80
assert filmlab.parse('Grain ISO','Auto')==0 and filmlab.parse('Grain ISO','400')==8
assert filmlab.parse('Strength','0.500')==20 and filmlab.parse('Years','999')==50
assert filmlab.parse('Frame border','1.50×')==50

with tempfile.TemporaryDirectory() as folder:
    d=Path(folder)
    w=Desk();w.show();app.processEvents()
    def fail(err):raise AssertionError(err)
    w.warn=fail
    src=d/'in.png';im.save(src);w.load(str(src))
    # Old project without bypass keys still loads.
    old=d/'old.lumen';old.write_text(json.dumps(dict(version=4,media=str(src),settings=dict(Exposure=5))))
    w.load(str(old));assert w.p==defaults|dict(Exposure=5)
    # Bypass toggle and reset go through undo.
    w.bypass['Light'].click();assert w.p['Bypass Light']==1 and w.p['Exposure']==5
    w.undo(False);assert w.p['Bypass Light']==0;w.undo(True);assert w.p['Bypass Light']==1
    w.p['Contrast']=20;start=w.p.copy()
    filmlab.reset(w,'Light');assert w.p['Exposure']==0 and w.p['Contrast']==0 and not w.p['Bypass Light']
    assert not w.bypass['Light'].isChecked()
    w.undo(False);assert w.p==start and w.bypass['Light'].isChecked()
    # Typed values update the slider, and undo restores.
    s,num=w.sl['Exposure'];num.setText('+1.2');num.editingFinished.emit()
    assert w.p['Exposure']==12 and s.value()==12 and num.text()=='+1.2'
    num.setText('junk');num.editingFinished.emit();assert w.p['Exposure']==12 and num.text()=='+1.2'
    w.undo(False);assert w.p['Exposure']==5
    s.setValue(9);assert num.text()=='+0.9'
    # Bypass survives save and reopen.
    path=str(d/'edit.lumen');QFileDialog.getSaveFileName=lambda *a:(path,'')
    w.save();saved=w.p.copy();w.load(str(src));w.load(path);assert w.p==saved and w.p['Bypass Light']==1
    w.close()
import filmlab as _fl
assert _fl.parse('RAW exposure','+1.0')==10,'RAW exposure is typed in EV'
print('PASS: module bypass renders as defaults, reset and bypass undo, numeric entry, project round trip')
