import os
os.environ['QT_QPA_PLATFORM']='offscreen'
import json,random,tempfile,subprocess as sp
from pathlib import Path
import numpy as np
from PIL import Image
from main import *
import keyframes as K

# Interpolation and easing.
kf={'Exposure':[[0.0,0,'linear'],[2.0,20,'ease-in-out'],[4.0,0,'hold'],[5.0,30,'linear']]}
v=lambda t:K.value(kf['Exposure'],t)
assert [v(-1),v(0),v(1),v(2),v(3),v(3.5),v(4.5),v(5),v(9)]==[0,0,10,20,10,round(20*(1-.84375)),0,30,30]
assert v(2.5)>15 and v(2.5)==round(20-20*(.25*.25*(3-.5)))  # ease-in-out starts slowly
base=defaults.copy();snap=K.evaluate(base,kf,1)
assert snap['Exposure']==10 and base==defaults and snap is not base
assert K.evaluate(base,{},3)==base

# Edits, validation and v1-v4 defaults.
k={};K.toggle(k,'Grain',1.5,10);K.put(k,'Grain',.5,40);K.put(k,'Grain',1.5004,20)
assert k=={'Grain':[[.5,40,'linear'],[1.5,20,'linear']]}
K.cycle(k,'Grain',.5);K.cycle(k,'Grain',.5);assert k['Grain'][0][2]=='hold'
K.toggle(k,'Grain',.5,0);K.toggle(k,'Grain',1.5,0);assert k=={}
assert K.clean({})=={} and K.clean({'Grain':[[3,5,'hold'],[1,9,'linear']]})=={'Grain':[[1.0,9,'linear'],[3.0,5,'hold']]}
for bad in [{'Stock':[[0,1,'linear']]},{'Grain':[[0,500,'linear']]},{'Grain':[[0,1,'bounce']]},{'Grain':[[-1,1,'linear']]},{'Grain':[[0,1.5,'linear']]},[]]:
    try:K.clean(bad)
    except ValueError:pass
    else:raise AssertionError(bad)

# Out-of-order rendering reproduces in-order frames.
im=Image.linear_gradient('L').convert('RGB').resize((96,64))
p=defaults|dict(Grain=30,Seed=7)
kf={'Exposure':[[0,-10,'linear'],[1,15,'ease-in-out']],'Vignette':[[0,0,'hold'],[.5,60,'linear']]}
times=[i/8 for i in range(10)]
ordered=[render(im,K.evaluate(p,kf,t),i).tobytes() for i,t in enumerate(times)]
order=list(range(10));random.Random(3).shuffle(order)
shuffled={i:render(im,K.evaluate(p,kf,times[i]),i).tobytes() for i in order}
assert all(shuffled[i]==ordered[i] for i in range(10)) and len(set(ordered))>3

# Desk: toggle, auto-key, project round trip, export follows keyframes.
app=QApplication([])
with tempfile.TemporaryDirectory() as folder:
    d=Path(folder)
    clip=str(d/'in.mp4')
    sp.run(['ffmpeg','-v','error','-f','lavfi','-i','color=gray:size=64x48:rate=10','-t','1','-c:v','libx264','-pix_fmt','yuv420p',clip],check=True)
    w=Desk();w.show();app.processEvents()
    def fail(err):raise AssertionError(err)
    w.warn=fail
    w.load(clip);w.paint()
    assert w.keybuttons['Exposure'].isEnabled()
    w.key_toggle('Exposure');assert w.kf=={'Exposure':[[0.0,0,'linear']]}
    w.raw_time=.9;w.adjust('Exposure',30)
    assert w.kf['Exposure']==[[0.0,0,'linear'],[.9,30,'linear']]
    w.raw_time=.45;w.paint();assert w.p['Exposure']==15 and w.sl['Exposure'][0].value()==15
    assert w.keybuttons['Exposure'].text()=='◈' and not w.keybuttons['Exposure'].isChecked()
    path=str(d/'edit.lumen');QFileDialog.getSaveFileName=lambda *a:(path,'')
    w.save();saved=w.kf;w.kf={};w.load(path);assert w.kf==saved
    old=json.loads(Path(path).read_text());del old['keyframes'];Path(path).write_text(json.dumps(old))
    w.load(path);assert w.kf=={}
    out=d/'out.mp4';w.src.export(out,defaults.copy(),0,1,keys=saved)
    frames=list(Media(str(out)).frames(0,1))
    lum=[np.asarray(f,dtype='f').mean() for f in frames]
    assert len(frames)==10 and lum[0]<lum[5]<lum[9]
    # Bypass beats keyframes in export, as in the preview.
    out=d/'bypass.mp4';w.src.export(out,defaults|{'Bypass Light':1},0,1,keys=saved)
    lum=[np.asarray(f,dtype='f').mean() for f in Media(str(out)).frames(0,1)]
    assert abs(lum[0]-lum[9])<1
    # batch --project follows the project's keyframes.
    import batch
    proj=d/'keys.lumen';Path(proj).write_text(json.dumps(old|dict(keyframes=saved)))
    assert batch.main(['-o',str(d/'b'),'--project',str(proj),clip])==0
    lum=[np.asarray(f,dtype='f').mean() for f in Media(str(d/'b'/'in_lumen.mp4')).frames(0,1)]
    assert lum[0]<lum[5]<lum[9]
    # Every edit path keys a keyframed setting; undo restores values and keyframes.
    w.kf=copy.deepcopy(saved);w.raw_time=.45;w.paint();assert w.p['Exposure']==15
    w.autosave.mark();w.raw_time=.2;w.paint();assert not w.autosave.dirty(),'scrubbing is not an edit'
    w.raw_time=.45;w.paint()
    w.remember();w.p['Exposure']=-10;w.sync();w.paint()
    assert w.p['Exposure']==-10 and K.value(w.kf['Exposure'],.45)==-10
    w.undo(False);w.paint();assert w.p['Exposure']==15 and w.kf==saved
    w.key_toggle('Grain');assert 'Grain' in w.kf
    w.undo(False);assert 'Grain' not in w.kf
    w.close()
print('PASS: keyframe easing, snapshots, validation, out-of-order reproducibility, toggle/auto-key, project round trip, keyframed export')
