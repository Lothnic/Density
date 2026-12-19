"""Film cadence, persistent dust, scratches, coherent weave and smooth flicker."""
import os
from fractions import Fraction
from pathlib import Path
import subprocess as sp
from tempfile import TemporaryDirectory
import numpy as np
from PIL import Image
import temporal,media
from engine import render,defaults,limits

assert all(k in defaults and k in limits for k,_,_ in temporal.controls)
assert defaults['Film fps']==0 and defaults['Dust life']==1 and defaults['Scratches']==0
src=Image.fromarray(np.random.default_rng(5).integers(40,216,(90,160,3),dtype='uint8'))
grey=Image.new('RGB',(160,90),(128,128,128))
def px(im,p,e=0):return np.asarray(render(im,defaults|p,e),dtype='f')

# Off: the new keys do not change the legacy render.
legacy=dict(Flicker=60,Dust=50,Weave=60,Grain=40,Seed=3)
assert np.array_equal(px(src,legacy,4),px(src,legacy|{'Dust life':9,'Scratch drift':80},4))
# Cadence: 18 fps film on 24 fps and 29.97 fps output clocks.
p={'Film fps':18}
assert [temporal.exposure(n,24,p) for n in range(8)]==[0,0,1,2,3,3,4,5]
assert temporal.exposure(30000,Fraction(30000,1001),p)==18018
assert temporal.exposure(7,24,{})==7 and temporal.exposure(7,None,p)==7
# Every effect is a function of seed and exposure, so order does not matter.
full=legacy|{'Film fps':18,'Jitter':40,'Breathing':30,'Scratches':60,'Scratch drift':50,'Dust life':4}
late=px(src,full,7)
frames=[px(src,full,e) for e in range(8)]
assert np.array_equal(late,frames[7]) and not np.array_equal(frames[6],frames[7])
assert not np.array_equal(px(src,full|{'Seed':4},7),late)
# Dust persists for Dust life exposures.
def changed(life):
    a,b=(px(grey,{'Film fps':24,'Dust':100,'Dust life':life},e) for e in (10,11))
    return (a!=b).any(2).sum()
assert changed(1)>4*changed(12),(changed(1),changed(12))
# Scratches stay put when fixed and wander when drifting.
def columns(drift):
    return {c for e in range(0,200,9) for c in np.flatnonzero(np.abs(px(grey,{'Film fps':24,'Scratches':100,'Scratch drift':drift,'Seed':1},e)[0].mean(1)-128)>5)}
assert 1<=len(columns(0))<=5 and len(columns(100))>10
# Flicker and weave are smooth across exposures; white noise would have ratio ~1.13.
for series in ([temporal.flicker({'Seed':2},e) for e in range(600)],
               [temporal.weave({'Seed':2},e,1)[0] for e in range(600)]):
    s=np.array(series)
    assert np.abs(np.diff(s)).mean()<.6*s.std()
assert all(0<=v<=2 for e in range(200) for v in temporal.weave({'Seed':9},e,1))
# Export renders each exposure once and holds it: 12 fps film over a moving 24 fps source.
with TemporaryDirectory() as tmp:
    clip=Path(tmp)/'clip.mp4'
    sp.run(['ffmpeg','-v','error','-f','lavfi','-i','testsrc2=size=160x96:rate=24','-t','0.5',
            '-c:v','libx264','-crf','12',str(clip)],check=True)
    out=Path(tmp)/'out.mp4'
    os.environ['LUMEN_ENCODER']='x264'
    media.Media(clip).export(out,defaults|{'Film fps':12,'Grain':30,'Dust':30})
    v=[np.asarray(f,dtype='f') for f in media.Media(out).frames(0,.5)]
    held=[np.abs(v[i]-v[i+1]).mean() for i in range(0,len(v)-1,2)]
    moved=[np.abs(v[i]-v[i+1]).mean() for i in range(1,len(v)-1,2)]
    assert len(v)==12 and max(held)<.25*min(moved),(held,moved)
from engine import render as _r,defaults as _d
_im=Image.new('RGB',(200,150),(120,120,120));_p=_d|dict(Scratches=100,Seed=3)
assert np.abs(np.asarray(_r(_im,_p),dtype='f')/255-np.asarray(_r(_im,_p,precise=True),dtype='f')/255).max()<.01,'precise renders keep scratches'
print('PASS film cadence, order-independent exposures, dust life, fixed and drifting scratches, smooth weave and flicker, held export frames')
