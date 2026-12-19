"""Composite a complete v4 edit across desktop, save file and final PNG."""
import os
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
import json, tempfile,time
from PyQt5.QtWidgets import QApplication,QFileDialog
from PyQt5.QtTest import QTest
from PIL import Image
from main import Desk
from engine import render

app=QApplication([])
desk=Desk();desk.show()
errors=[];desk.warn=errors.append
desk.demo()
def idle():
    limit=time.monotonic()+30
    while desk.preview.busy or desk.delay.isActive():
        QTest.qWait(5)
        assert time.monotonic()<limit
    assert not errors,errors
idle()
assert desk.p['Physical']==1 and desk.src.size==(1600,1100)
if os.environ.get('LUMEN_CAPTURE'):
    desk.grab().save(os.environ['LUMEN_CAPTURE'])
with tempfile.TemporaryDirectory() as tmp:
    tmp=Path(tmp)
    desk.raw=desk.src.photo.resize((349,231))
    desk.raw.save(tmp/'input.png')
    desk.load(str(tmp/'input.png'))
    desk.preset('Kodak Gold 200')
    for k,v in {'Seed':324,'Physical':1,'Grain ISO':13,'Chroma':39,'Frame style':2,'Hole glow':46,
                'Curve Master 128':11,'Red Hue':24,'Burn':18,'Leak':12,'Years':13,
                'Filter':2,'Output':1,'Exposure':-4}.items():
        desk.choice(k,v)
    idle()
    old=desk.p.copy()
    image=render(desk.raw,old)
    assert render(desk.raw,old|{'Grain ISO':0}).tobytes()!=image.tobytes()
    project=tmp/'sample.lumen'
    QFileDialog.getSaveFileName=lambda *a:(str(project),'')
    desk.save()
    assert json.loads(project.read_text())['version']==4
    desk.preset('Clean');desk.load(str(project))
    idle()
    assert desk.p==old
    desk.src.export(tmp/'result.png',old)
    with Image.open(tmp/'result.png') as out:assert out.tobytes()==image.tobytes()
    visible=desk.pixmap.toImage()
    assert all(visible.pixelColor(i,j).getRgb()[:3]==image.getpixel((i,j))
               for i in range(0,image.width,7) for j in range(0,image.height,7))
desk.close()
print('PASS Gold 200 demo, v4 grade, grain ISO, curves, HSL, burn, aging, diffuse, print, framing, preview and export')
