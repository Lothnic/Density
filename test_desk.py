import os
os.environ['QT_QPA_PLATFORM']='offscreen'
from main import *
from PIL import Image
import tempfile,subprocess as sp,time
import numpy as np
app=QApplication([])
with tempfile.TemporaryDirectory() as folder:
    d=Path(folder)
    w=Desk();w.show();app.processEvents()
    def fail(err):raise AssertionError(err)
    w.warn=fail
    src=d/'input.png';Image.linear_gradient('L').convert('RGB').save(src)
    w.load(str(src))
    for look in looks:
        w.preset(look);w.paint()
        x=render(w.raw,w.p)
        assert x.size==(256,256)
        assert (x.tobytes()==w.raw.tobytes())==(look=='Clean')
    orig=w.p.copy();w.sl['Exposure'][0].setValue(10);w.undo(False);assert w.p==orig
    w.undo(True);assert w.p['Exposure']==10
    def export(name):
        QFileDialog.getSaveFileName=lambda *a:(str(d/name),'')
        w.export()
        deadline=time.time()+30
        while w.worker and time.time()<deadline:app.processEvents();time.sleep(.005)
        assert not w.worker and (d/name).exists()
    export('test.png');export('test.jpg')
    assert Image.open(d/'test.jpg').size==(256,256)
    try:w.src.export(str(src),w.p)
    except ValueError:pass
    else:raise AssertionError('overwrite')
    clip=str(d/'in.mp4')
    sp.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=size=320x180:rate=24','-f','lavfi','-i','sine=frequency=440','-t','2','-c:v','libx264','-c:a','aac',clip],check=True)
    w.preset('Kodak Gold 200');w.isolate();assert w.p['Camera']==0 and not w.p['Grain'];w.choice('Physical',1);w.paint();export('isolated.png')
    w.load(clip);w.preset('Kodak Gold 200');w.pos.setValue(500);w.seek();w.toggle();w.tick();w.stop()
    w.bounds[0].setValue(.5);w.bounds[1].setValue(1.5)
    path=str(d/'edit.lumen');QFileDialog.getSaveFileName=lambda *a:(path,'')
    w.save();w.load(str(src));w.load(path)
    assert w.p==defaults|looks['Kodak Gold 200'] and [s.value() for s in w.bounds]==[.5,1.5]
    w.src.export(d/'cancel.mp4',w.p,cancel=lambda:True)
    assert not (d/'cancel.mp4').exists()
    QDialog.exec_=lambda self:QDialog.Accepted  # accept the video export dialog as shown
    export('trim.mp4')
    streams=json.loads(sp.check_output(['ffprobe','-v','error','-of','json','-show_streams',str(d/'trim.mp4')]))['streams']
    assert [s['codec_name'] for s in streams]==['h264','aac']
    assert int(streams[0]['nb_frames'])==24 and all(abs(float(s['duration'])-1)<.05 for s in streams)
    w.close()
    print('PASS: looks, undo/redo, JPEG/PNG, overwrite guard, seek/play, project round trip, cancellation, trimmed MP4 with audio')
