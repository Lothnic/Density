import io,json,os,shutil,subprocess as sp,tempfile
from pathlib import Path
import numpy as np
from PIL import Image,ImageCms
import colour
from engine import defaults,limits,render
from media import Media

# Defaults exist, are valid and old projects (no colour keys) resolve to them.
assert defaults['Input space']==0 and defaults['Output space']==0
assert limits['Input space']==(0,5) and limits['Output space']==(0,3)
rng=np.random.default_rng(7)
a=rng.integers(0,256,(24,32,3),dtype='uint8');im=Image.fromarray(a)
assert colour.to_working(im,defaults) is im and colour.to_output(im,defaults) is im

# ACEScg to linear Rec.709 matches the published matrix.
m=np.linalg.inv(colour.to_xyz('Linear'))@colour.to_xyz('ACEScg',colour._xyz(colour.SPACES['Linear'][1]))
assert np.allclose(m,[[1.7051,-.6218,-.0833],[-.1303,1.1408,-.0105],[-.0240,-.1290,1.1530]],atol=2e-4),m
# Linear input decodes sRGB code 0.5 linear as 0.5 linear -> sRGB 0.7354.
x=colour.convert(np.full((1,1,3),.5),'Linear','sRGB')
assert abs(x[0,0,0]-.7354)<1e-3,x
# Round trips through every space.
for n in colour.INPUTS:
    y=colour.convert(colour.convert(np.full((1,1,3),.4),'sRGB',n),n,'sRGB')
    assert abs(y-.4).max()<1e-4,(n,y)
print('PASS colour transforms')

# Generated ICC profiles agree with OCIO when LittleCMS applies them.
srgb=ImageCms.ImageCmsProfile(io.BytesIO(colour.icc('sRGB')))
for i,n in enumerate(colour.OUTPUTS):
    out=colour.to_output(im,{'Output space':i})
    prof=ImageCms.ImageCmsProfile(io.BytesIO(colour.icc(n)))
    assert ImageCms.getProfileDescription(prof).strip()==('sRGB built-in' if n=='sRGB' else n)
    back=np.asarray(ImageCms.profileToProfile(out,prof,srgb,renderingIntent=1)).astype(int)
    ref=(colour.convert(np.asarray(out)/255,n,'sRGB')*255+.5).astype(int)
    assert abs(back-ref).max()<=1,(n,abs(back-ref).max())
print('PASS ICC profiles')

# Input space changes the render. Defaults are untouched.
assert np.array_equal(np.asarray(render(im,defaults|dict(Exposure=1))),np.asarray(render(im,defaults|dict(Exposure=1))))
assert not np.array_equal(np.asarray(render(im,defaults|{'Input space':5})),a)
print('PASS render input space')

with tempfile.TemporaryDirectory() as t:
    t=Path(t);src=t/'in.png';im.save(src);media=Media(src)
    media.export(t/'plain.png',defaults|dict(Warmth=20))
    base=np.asarray(render(im,defaults|dict(Warmth=20)))
    with Image.open(t/'plain.png') as o:
        assert np.array_equal(np.asarray(o),base)
        assert o.info['icc_profile']==colour.icc('sRGB')
    for ext in ('jpg','tif'):
        p=defaults|{'Output space':2}
        media.export(t/f'p3.{ext}',p)
        with Image.open(t/f'p3.{ext}') as o:assert o.info['icc_profile']==colour.icc('Display P3')
    with Image.open(t/'p3.tif') as o:
        # TIFF is 16-bit and converted in float; Pillow reads it back as 8-bit.
        assert np.abs(np.asarray(o,'i')-np.asarray(colour.to_output(Image.fromarray(a),p),'i')).max()<=1
    print('PASS still export ICC')
    if shutil.which('ffmpeg'):
        sp.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=s=64x48:r=12','-t','0.5','-pix_fmt','yuv420p',str(t/'c.mp4')],check=True)
        clip=Media(t/'c.mp4')
        for i,(prim,trc) in enumerate([('bt709','iec61966-2-1'),('bt709','bt709'),('smpte432','iec61966-2-1')]):
            clip.export(t/f'v{i}.mp4',defaults|{'Output space':i},encoder='x264')
            s=json.loads(sp.check_output(['ffprobe','-v','error','-of','json','-show_streams','-select_streams','v',str(t/f'v{i}.mp4')]))['streams'][0]
            assert (s['color_primaries'],s['color_transfer'],s['color_space'],s['color_range'])==(prim,trc,'smpte170m','tv'),s
        print('PASS video colour tags')

if os.environ.get('QT_QPA_PLATFORM'):
    from PyQt5.QtWidgets import QApplication
    app=QApplication.instance() or QApplication([])
    from main import Desk
    d=Desk()
    assert d.space.text()=='sRGB  →  sRGB'
    d.choice('Input space',5);d.choice('Output space',2)
    assert d.space.text()=='ACEScg  →  Display P3' and d.boxes['Output space'].currentIndex()==2
    d.undo(False);assert d.space.text()=='ACEScg  →  sRGB'
    d.shutdown()
    print('PASS status bar')
