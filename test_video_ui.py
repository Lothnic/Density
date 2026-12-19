"""Source frame timestamps, frame-accurate decode at 29.97 fps, stepping maths, readout and waveform peaks."""
import os
os.environ['QT_QPA_PLATFORM']='offscreen'
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory
import numpy as np
from PyQt5.QtWidgets import QApplication
from media import Media
from preview import Seek
import transport

app=QApplication([])
with TemporaryDirectory() as tmp:
    clip=str(Path(tmp)/'ntsc.mp4')
    subprocess.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=size=96x64:rate=30000/1001',
                    '-f','lavfi','-i','sine=frequency=440:sample_rate=48000','-filter_complex',
                    '[1]volume=enable=gte(t\\,.5):volume=0[a]','-map','0:v','-map','[a]','-t','1',
                    '-c:v','libx264','-c:a','aac',clip],check=True)
    src=Media(clip);fps=float(src.fps)
    pts=transport.timestamps(src.path)
    assert len(pts)==30 and pts[0]==0 and all(b>a for a,b in zip(pts,pts[1:])),pts
    every=[im.tobytes() for im in src.frames(0,src.duration,1100)]
    seek=Seek(None)
    for i,p in enumerate(pts):
        # The scrubber stores whole milliseconds. Rounding must not skip or repeat a frame.
        t=round(p*1000)/1000
        assert transport.index(pts,fps,t)==i and transport.time_of(pts,fps,i)==p
        image,frame,seconds=seek.process(src,p)
        assert image.tobytes()==every[i] and frame==i and seconds==p,(i,p,frame)
    assert transport.index(pts,fps,(pts[5]+pts[6])/2)==5 and transport.time_of(pts,fps,99)==pts[-1]
    assert transport.time_of(pts,fps,-3)==0
    # Grid fallback while timestamps are still loading.
    assert transport.index((),24,.5)==12 and transport.index((),24,.541)==12 and transport.time_of((),24,13)==13/24
    assert transport.readout(.5,12)=='0.500 s   ·   frame 12' and '…' in transport.readout(.5,12,True)
    wave=transport.peaks(src.path)
    assert transport.peaks(src.path) is wave
    assert 95<=wave.size<=110 and wave.dtype==np.float32,wave.size
    # FFmpeg's sine source has 1/8 amplitude. The second half is muted.
    assert .09<wave[10:40].min()<=wave[10:40].max()<.16 and wave[60:].max()<.01,wave
    silent=str(Path(tmp)/'silent.mp4')
    subprocess.run(['ffmpeg','-v','error','-i',clip,'-an','-c','copy',silent],check=True)
    assert transport.peaks(silent).size==0
    w=transport.Wave();w.resize(300,26)
    w._done('other',pts,wave);assert w.peaks.size==0
    w.load(src.path,src.duration)
    QApplication.instance().processEvents()
    from PyQt5.QtCore import QThreadPool
    QThreadPool.globalInstance().waitForDone();app.processEvents()
    assert w.pts==pts and w.peaks is wave
    w.grab()
print('PASS frame timestamps, 29.97 fps frame-accurate decode, stepping maths, readout, cached waveform peaks')
