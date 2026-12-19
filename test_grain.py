"""Grain response, crispness, dye diffusion, gauges and proxy/export grain scale."""
import os
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
from tempfile import TemporaryDirectory
import numpy as np
from PIL import Image
import engine,filmcore,grainctl
from engine import render,defaults

assert grainctl.native(defaults)==(1,1,1,0,0)==grainctl.native({})
assert grainctl.tone(np.float32(.37),defaults)==1 and grainctl.step(defaults)==1
assert filmcore.GATES[0]==36 and len(filmcore.GATES)==9 and engine.limits['Gauge']==(0,8)
print('PASS defaults and gauges')

def ramp(w,h):
    x=np.tile(np.linspace(20,235,w),(h,1))
    return Image.fromarray(np.repeat(x[...,None],3,2).astype('uint8'))
def residual(w,h,span=0,**k):
    p=defaults|dict(Grain=70,Physical=1)|k
    a=np.asarray(render(ramp(w,h),p,span=span),'f')[...,1]
    return a-np.asarray(render(ramp(w,h),p|dict(Grain=0),span=span),'f')[...,1]
def lag(r):
    r=r-r.mean();return (r[:,1:]*r[:,:-1]).mean()/r.var()
def down(r,f):
    h,w=r.shape;return r[:h//f*f,:w//f*f].reshape(h//f,f,w//f,f).mean((1,3))

native=filmcore.enabled
for mode in ('native','python'):
    if mode=='native' and not native():continue
    filmcore.enabled=native if mode=='native' else (lambda:False)
    for phys in (1,0):
        if mode=='native' and not phys:continue  # classic grain is the Python path everywhere
        base=residual(300,200,Physical=phys)
        tone=residual(300,200,Physical=phys,**{'Grain shadows':200,'Grain highlights':0})
        assert tone[:,:80].std()>1.25*base[:,:80].std() and tone[:,-80:].std()<.7*base[:,-80:].std(),mode
        g=3 if mode=="native" else 0  # resolved but not oversized grain at 300 px
        big=residual(300,200,Physical=phys,Size=10,Gauge=g)
        crisp=residual(300,200,Physical=phys,Size=10,Gauge=g,Crispness=100)
        soft=residual(300,200,Physical=phys,Size=10,Gauge=g,**{"Dye diffusion":100})
        assert lag(crisp)<lag(big)-.1 and .6<crisp.std()/big.std()<1.6,(mode,lag(crisp),lag(big))
        assert lag(soft)>lag(big)+.02 and soft.std()<.85*big.std(),(mode,lag(soft),lag(big))
        lags=[lag(residual(300,200,Physical=phys,Size=10,Gauge=g)) for g in range(len(filmcore.GATES))]
        assert lags[3]>lags[0]>lags[8],lags  # Super 8 coarser than 35 mm, large format finer
        # A proxy rendered with the full-frame span matches the full-size render after downscaling.
        for size in (4,10):
            for f in (2,4):
                proxy=residual(2400//f,1600//f,span=2400,Physical=phys,Size=size)
                full=down(residual(2400,1600,Physical=phys,Size=size),f)
                assert abs(proxy.std()/full.std()-1)<.2,(mode,phys,size,f,proxy.std(),full.std())
    print(f'PASS {mode} tone, crispness, diffusion, gauges and proxy scale')
filmcore.enabled=native

# Preview and export of the same output size are identical.
from PyQt5.QtWidgets import QApplication
from main import Desk
app=QApplication([])
with TemporaryDirectory() as folder:
    src=Path(folder)/'in.png';ramp(320,200).save(src)
    desk=Desk();desk.warn=lambda e:(_ for _ in ()).throw(AssertionError(e))
    desk.load(str(src))
    desk.p=defaults|dict(Grain=60,Physical=1,Size=7,Crispness=40,**{'Dye diffusion':30,'Grain shadows':150})
    shown=desk.preview.process(desk.raw,desk.p,0,0,desk.src)
    desk.src.export(str(Path(folder)/'out.png'),desk.p)
    out=Image.open(Path(folder)/'out.png').convert('RGB')
    assert (shown.width(),shown.height())==out.size and shown.bits().asstring(out.width*out.height*3)==out.tobytes()
    desk.preview.shutdown()
print('PASS preview matches export at the same output size')
