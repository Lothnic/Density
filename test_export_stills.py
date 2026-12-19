"""Still formats, float precision to deep writers, and clip image sequences."""
import struct,tempfile,subprocess as sp
from pathlib import Path
import numpy as np
from PIL import Image
import OpenEXR
import stills,lab,batch
from engine import defaults,render
from media import Media

def tiff16(path):
    b=Path(path).read_bytes()
    assert b[:4]==b'II*\0'
    tags={struct.unpack_from('<H',b,10+12*i)[0]:struct.unpack_from('<I',b,18+12*i)[0] for i in range(struct.unpack_from('<H',b,8)[0])}
    w,h=tags[256],tags[257]
    return np.frombuffer(b,'<u2',w*h*3,tags[273]).reshape(h,w,3)

assert {'.png','.jpg','.tif','.exr','.webp'}<=set(stills.PHOTO) and set(stills.SEQUENCE)=={'.png','.tif','.exr'}
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    Image.fromarray(np.linspace(0,255,64*48*3).astype('uint8').reshape(48,64,3)).save(d/'src.png')
    photo=Media(d/'src.png')
    p=defaults|dict(Exposure=3,Contrast=20,Grain=10)
    eight=np.asarray(render(photo.photo,p),dtype='f')/255
    deep=render(photo.photo,p,precise=True)
    assert deep.dtype==np.float32 and deep.shape==(48,64,3) and np.abs(deep-eight).max()<=.5/255+1e-6
    assert len(np.unique((deep*65535).round()))>len(np.unique(eight*255)),'float render must keep more levels'
    # Every still format through the atomic publish path. PNG/JPEG stay byte-compatible with 0.4.0.
    for e in stills.PHOTO:
        photo.export(d/('out'+e),p)
        assert photo.last_output==(d/('out'+e)).resolve()
        try:photo.export(d/('out'+e),p)
        except ValueError:pass
        else:raise AssertionError('overwrote '+e)
    render(photo.photo,p).save(d/'ref.png')
    assert np.array_equal(np.asarray(Image.open(d/'out.png')),np.asarray(Image.open(d/'ref.png')))
    assert Image.open(d/'out.webp').size==(64,48)
    t=tiff16(d/'out.tif')
    assert np.abs(t/65535-deep).max()<=.5/65535+1e-6
    x=OpenEXR.File(str(d/'out.exr')).channels()['RGB'].pixels
    assert x.dtype==np.float16 and x.shape==(48,64,3) and np.abs(x-lab.linear(deep)).max()<2e-3
    assert not list(d.glob('tmp*')),'temporary folders left behind'
    # Numbered frames for a trimmed clip, published as one folder.
    clip=d/'clip.mp4'
    sp.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=size=64x36:rate=10','-t','1','-c:v','libx264',str(clip)],check=True)
    m=Media(clip)
    for e in stills.SEQUENCE:
        m.export(d/('seq'+e),p,.2,.6)
        folder=m.last_output
        assert folder==(d/'seq').resolve()
        names=sorted(f.name for f in folder.iterdir())
        assert names==[f'seq_{i:06d}{e}' for i in range(2,6)],names
        try:m.export(d/('seq'+e),p,.2,.6)
        except ValueError:pass
        else:raise AssertionError('sequence overwrote existing folder')
        folder.rename(d/('done'+e[1:]))
    events=[]
    m.export(d/'stop.tif',p,0,1,events.append,cancel=lambda:len(events)>=2)
    assert m.last_output is None and not (d/'stop').exists() and not list(d.glob('tmp*'))
    assert batch.main(['-o',str(d/'b'),'--sequence','exr',str(clip),'--end','.3'])==0
    assert len(list((d/'b'/'clip_lumen').glob('*.exr')))==3
print('PASS PNG/JPEG/WebP/16-bit TIFF/EXR stills, float precision, overwrite guard, PNG/TIFF/EXR sequences, cancel, batch')
