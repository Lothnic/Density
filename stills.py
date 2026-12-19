"""Still and image-sequence writers. 16-bit TIFF and half-float EXR take the float render."""
import os,struct,tempfile
from contextlib import closing
from pathlib import Path
import numpy as np
from PIL import Image,features
import lab,colour,temporal
from engine import render
from keyframes import evaluate

try:
    import OpenEXR
except ImportError:
    OpenEXR=None

# Extension -> dialog label. Only formats whose writer is available are offered.
PHOTO={'.png':'PNG','.jpg':'JPEG','.webp':'WebP','.tif':'TIFF 16-bit','.exr':'OpenEXR half linear'}
if not features.check('webp'):del PHOTO['.webp']
if OpenEXR is None:del PHOTO['.exr']
SEQUENCE={k:v+' sequence' for k,v in PHOTO.items() if k in ('.png','.tif','.exr')}
DEEP=('.tif','.exr')


def ext(path):
    e=Path(path).suffix.lower()
    return {'.jpeg':'.jpg','.tiff':'.tif'}.get(e,e)


def as_float(out):
    """render() output as float32 RGB in 0..1."""
    if isinstance(out,Image.Image):return np.asarray(out.convert('RGB'),dtype=np.float32)/255
    return np.nan_to_num(np.clip(np.asarray(out,dtype=np.float32),0,1))


def tiff16(path,x,icc=b''):
    """Uncompressed baseline RGB TIFF, 16 bits per sample, optional ICC profile. ponytail: one strip, under 4 GB."""
    h,w=x.shape[:2]
    data=(as_float(x)*65535+.5).astype('<u2').tobytes()
    bps=8+2+(10+bool(icc))*12+4
    tags=[(256,4,1,w),(257,4,1,h),(258,3,3,bps),(259,3,1,1),(262,3,1,2),
          (273,4,1,bps+6),(277,3,1,3),(278,4,1,h),(279,4,1,len(data)),(284,3,1,1)]
    if icc:tags.append((34675,7,len(icc),bps+6+len(data)))
    ifd=struct.pack('<H',len(tags))+b''.join(struct.pack('<HHII',*t) if t[1]==4 or t[2]>1 else struct.pack('<HHIHH',*t,0) for t in tags)
    with open(path,'xb') as f:
        f.write(b'II*\0'+struct.pack('<I',8)+ifd+struct.pack('<I',0)+struct.pack('<3H',16,16,16)+data+icc)


def write(path,out,p):
    """Write one render() result in p's output space. The suffix chooses the format."""
    e=ext(path)
    space=colour.OUTPUTS[p.get('Output space',0)]
    if e=='.tif':return tiff16(path,colour.convert(as_float(out),'sRGB',space),colour.icc(space))
    # ponytail: EXR stays scene-linear Rec.709 (the OCIO reference) whatever the output space.
    if e=='.exr':
        rgb=lab.linear(as_float(out)).astype(np.float16)
        return OpenEXR.File({'compression':OpenEXR.ZIP_COMPRESSION,'type':OpenEXR.scanlineimage},{'RGB':rgb}).write(str(path))
    if e not in PHOTO:raise ValueError('Unsupported still format '+e)
    if not isinstance(out,Image.Image):out=Image.fromarray((as_float(out)*255+.5).astype('uint8'))
    colour.save(out,path,p,quality=96)


def save(path,im,p,frame=0):
    """Render a still at float precision when the format can keep it."""
    write(path,render(im,p,frame,precise=ext(path) in DEEP),p)


def sequence(media,target,p,start,end,progress,cancel,keys=None):
    """Numbered frames in a new folder. Returns False when cancelled. The folder appears complete or not at all."""
    e=ext(target)
    if e not in SEQUENCE:raise ValueError('Unsupported sequence format '+e)
    folder=Path(target).with_suffix('')
    if folder.exists() or folder.is_symlink():raise ValueError('Choose a new output name')
    from tube import Target
    tube=Target() if p.get('Renderer')==2 else None
    fps=float(media.fps);first=round(start*fps);n=0
    with tempfile.TemporaryDirectory(dir=folder.parent) as tmp:
        work=Path(tmp)/'frames';work.mkdir()
        with closing(media.frames(start,end)) as frames:
            for n,im in enumerate(frames,1):
                if cancel():return False
                q=evaluate(p,keys or {},start+(n-1)/fps)
                out=tube.read(im,q,1/fps) if tube else render(im,q,temporal.exposure(first+n-1,media.fps,q),precise=e in DEEP)
                write(work/f'{folder.name}_{first+n-1:06d}{e}',out,q)
                progress(min(99,int(100*n/fps/(end-start))))
        if not n:raise ValueError('The selected range contains no frames')
        if cancel():return False
        # ponytail: rename refuses a non-empty folder but may replace an empty one created in the race window.
        os.rename(work,folder)
    progress(100)
    return folder
