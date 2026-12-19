"""Exercise the film controls and read saved output back without a display."""
import os
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
from tempfile import TemporaryDirectory
from PyQt5.QtTest import QTest
from PyQt5.QtCore import Qt,QPoint
from PyQt5.QtWidgets import QApplication,QFileDialog
import numpy as np
from PIL import Image
import json,subprocess
from main import Desk
from engine import render,defaults,looks
import lab,stocks

app=QApplication([])
w=Desk();w.show();app.processEvents()
def fail(e):raise AssertionError(str(e))
w.warn=fail
def signature(p):
    return render(w.raw,p).tobytes()
def distinct(items):
    images=[signature(p) for p in items]
    assert len(set(images))==len(images)
with TemporaryDirectory() as tmp:
    d=Path(tmp)
    x=np.random.default_rng(18).integers(0,256,(96,144,3),dtype='uint8')
    x[:35]=48;x[10:22,20:32]=255
    src=d/'test.png';Image.fromarray(x).save(src)
    w.load(str(src));w.preset('Kodak Gold 200')
    assert [w.pages.tabText(i) for i in range(5)]==['Film','Light','Color','Texture','Optics']
    assert [w.film.tabText(i) for i in range(4)]==['Stock','Expired','Diffuse','Prints']
    w.film.setCurrentIndex(1);app.processEvents()
    QTest.mouseClick(w.pad,Qt.LeftButton,pos=w.pad.area().center().toPoint())
    assert w.p['Years']==25 and [w.p[k] for k in ('Texture','Mottle','Edge Fog')]==[10]*3
    w.undo(False);assert not w.p['Years']
    w.undo(True);w.correction.click();assert w.p['Lab correction']
    p=w.p.copy()
    for key,n in [('Storage',3),('Character',4),('Filter',6),('Roll',3),('Lab correction',2),('Years',4)]:
        distinct([p|{key:i} for i in range(n)])
    for k in ('Texture','Edge Fog','Mottle'):distinct([p|{k:0},p|{k:10},p|{k:20}])
    assert signature(p|dict(Years=0))==signature(defaults|looks['Kodak Gold 200'])
    for i in range(1,6):
        distinct([p|{'Filter':i,'Filter warmth':v,'Strength':60} for v in [-20,0,20]])
        distinct([p|dict(Filter=i,Strength=v) for v in [5,20,80]])
    distinct([p|dict(Output=i,Grade=6) for i in range(7)])
    distinct([p|dict(Output=1,Paper=i) for i in range(3)])
    for i in range(3,7):
        for k in ['White point','Black point','Sharpen']:
            lo,hi,_,_=lab.ticks[k]
            distinct([p|{'Output':i,k:v} for v in [lo,hi]])
    for k in ['Shadow toner','Highlight toner']:
        distinct([p|{'Output':2,'Shadows tone':35,'Highlights tone':35,k:i} for i in range(5)])
    for i in range(7):
        w.choice('Output',i);w.film.setCurrentIndex(3);app.processEvents()
        assert [k for k in ['cinema','darkroom','scan'] if w.groups[k].isVisible()]==([[],['cinema'],['darkroom']]+[['scan']]*4)[i]
    w.choice('Filter',2);w.choice('Roll',29);w.choice('Output',1);w.choice('Paper',2)
    w.preset('Kodak Gold 200')
    assert w.p['Roll']==29 and w.p['Filter']==2 and w.p['Years']==25
    state=w.p.copy();before=signature(state)
    edit=d/'film.lumen';QFileDialog.getSaveFileName=lambda *a:(str(edit),'')
    w.save();w.load(str(src));w.load(str(edit))
    assert w.p==state and signature(w.p)==before
    w.src.export(d/'out.png',w.p)
    assert Image.open(d/'out.png').tobytes()==before
    record=json.loads(edit.read_text());record.update(version=2,settings={'Stock':3,'Camera':2,'Mix':75})
    edit.write_text(json.dumps(record));w.load(str(edit));assert w.p['Mix']==75 and w.p['Filter']==0
    clip=d/'in.mp4'
    subprocess.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=size=320x180:rate=24','-f','lavfi','-i','sine=frequency=440','-t','1','-c:v','libx264','-c:a','aac',str(clip)],check=True)
    w.load(str(clip));w.src.export(d/'output.mp4',state)
    streams=json.loads(subprocess.check_output(['ffprobe','-v','error','-of','json','-show_streams',str(d/'output.mp4')]))['streams']
    assert [s['codec_name'] for s in streams]==['h264','aac'] and int(streams[0]['nb_frames'])==24
    assert all(abs(float(s['duration'])-1)<.05 for s in streams)
    w.close()
    print('PASS: pad, undo, all filters, storage and character settings, print and scan controls, roll repeatability, older project, PNG and MP4/AAC export')
