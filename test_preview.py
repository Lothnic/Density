"""Offscreen regression for coalescing, frame identity, compare and safe shutdown."""
import os
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event, get_ident
import time
from PIL import Image
from PyQt5.QtWidgets import QApplication
from PyQt5.QtCore import QTimer
import filmcore,stocks
from main import Desk
from engine import render

app=QApplication([])
desk=Desk()
desk.show()
app.processEvents()
assert desk.backend.text()==filmcore.device()
main_thread=get_ident()
entered=Event()
resume=Event()
calls=[]
results=[]
errors=[]
desk.warn=errors.append
desk.preview.ready.connect(lambda im: results.append(im.pixelColor(0,0).red()))

def controlled(image,p,frame):
    assert get_ident()!=main_thread
    entered.set()
    assert resume.wait(3)
    calls.append((p['Exposure'],frame))
    if p['Exposure']==1:
        raise RuntimeError('Obsolete preview')
    return Image.new('RGB',image.size,(p['Exposure'],0,0))

def wait_for(condition):
    until=time.monotonic()+5
    while not condition():
        app.processEvents()
        time.sleep(.001)
        assert time.monotonic()<until, (calls,results,errors)

def request(value,frame):
    desk.frame=frame
    desk.adjust('Exposure',value)
    desk.paint()

with TemporaryDirectory() as tmp:
    photo=Path(tmp)/'source.png'
    Image.new('RGB',(97,54),(128,45,50)).save(photo)
    desk.load(str(photo))
    desk.preview.renderer=controlled
    request(1,6)
    assert entered.wait(2)
    heartbeat=[]
    QTimer.singleShot(0,lambda: heartbeat.append(True))
    wait_for(lambda: heartbeat)
    request(2,7)
    request(3,8)
    desk.p['Exposure']=4
    resume.set()
    wait_for(lambda: not desk.preview.busy)
    assert calls==[(1,6),(3,8)] and results==[3] and not errors
    # Original must be immediate and must survive late completion of a graded frame.
    entered.clear()
    resume.clear()
    request(5,9)
    assert entered.wait(2)
    desk.compare.click()
    assert desk.pixmap.toImage().pixelColor(0,0).red()==128
    resume.set()
    wait_for(lambda: not desk.preview.busy)
    assert results==[3] and desk.pixmap.toImage().pixelColor(0,0).red()==128
    # A real grade must equal the export renderer for identical dimensions and frame.
    desk.preview.renderer=render
    desk.p.update(Physical=1,Seed=37,Grain=34,Size=4,Stock=stocks.ids.index('GOLD_200'))
    desk.compare.click()
    wait_for(lambda: not desk.preview.busy)
    expected=render(desk.raw,desk.p,9)
    actual=desk.pixmap.toImage()
    assert all(actual.pixelColor(i,j).getRgb()[:3]==expected.getpixel((i,j))
               for i in range(expected.width) for j in range(expected.height))
    # A frame may be in flight when the user shuts down.
    request(8,10)
    desk.close()
    app.processEvents()
    assert not desk.preview.isRunning() and not errors
print('PASS preview responsiveness, coalescing, stale error suppression, settings snapshots, Original, exact frame parity and shutdown')
