"""A slow decoder must not block UI updates or deliver obsolete video frames."""
import os
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Event, get_ident
import subprocess
import time
from PIL import Image
from PyQt5.QtWidgets import QApplication
from PyQt5.QtCore import QTimer
from main import Desk

app=QApplication([])
desk=Desk()
desk.show()
app.processEvents()
main_thread=get_ident()
entered, release=Event(), Event()
calls, closed, errors=[], [], []
desk.warn=errors.append

def wait_for(check):
    until=time.monotonic()+6
    while not check():
        app.processEvents()
        time.sleep(.001)
        assert time.monotonic()<until, (calls,closed,errors)

def slow(start,end,width,rate=None):
    assert get_ident()!=main_thread
    calls.append(start)
    try:
        entered.set()
        assert release.wait(4)
        if start==.25:
            raise RuntimeError('Obsolete decoding error')
        yield Image.new('RGB',(120,80),(round(100*start),0,0))
    finally:
        closed.append(start)

def seek(ms):
    desk.pos.setValue(ms)
    desk.seek()

with TemporaryDirectory() as tmp:
    clip=Path(tmp)/'clip.mp4'
    subprocess.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=size=160x96:rate=24',
                    '-t','1','-c:v','libx264',str(clip)],check=True)
    desk.load(str(clip))
    # Verify real FFmpeg output and source frame identity.
    seek(500)
    wait_for(lambda: not desk.seeking)
    assert desk.frame==12 and desk.raw.tobytes()==next(desk.src.frames(.5,1,1100)).tobytes()
    desk.src.frames=slow
    seek(250)
    assert entered.wait(2)
    heartbeat=[]
    QTimer.singleShot(0,lambda: heartbeat.append(True))
    wait_for(lambda: heartbeat)
    seek(375)
    seek(750)
    assert desk.seeking and desk.clock.text().startswith('0.75')
    release.set()
    wait_for(lambda: not desk.seeking)
    assert calls==closed==[.25,.75] and not errors
    assert desk.frame==18 and desk.raw.getpixel((0,0))==(75,0,0)
    entered.clear()
    release.clear()
    seek(125)
    assert entered.wait(2)
    desk.stop()
    assert desk.pos.value()==750 and not desk.seeking
    photo=Path(tmp)/'still.png'
    Image.new('RGB',(64,40),(128,45,50)).save(photo)
    desk.load(str(photo))
    release.set()
    wait_for(lambda: not desk.decoder.busy)
    assert desk.frame==0 and desk.raw.getpixel((0,0))==(128,45,50)
    desk.load(str(clip))
    seek(625)
    desk.close()
    app.processEvents()
    assert not desk.decoder.isRunning() and not desk.seeking and not errors
print('PASS real video seek, frame identity, responsive UI, coalescing, stale errors, cancellation, load and close')
