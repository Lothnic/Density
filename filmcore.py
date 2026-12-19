"""Typed bridge to the CPU / Vulkan film kernel. RGB input and output are display float32."""
import atexit
import ctypes as ct
from functools import lru_cache
from pathlib import Path
import os
import warnings
import numpy as np
import stocks
import halation
import grainctl

# Active image width in mm. Append new gauges so saved Gauge indices keep their meaning.
GATES=(36.,24.,12.5,5.8,56.,10.26,52.48,48.59,121.)

class Options(ct.Structure):
    _fields_ = ([(s,ct.c_uint32) for s in ('seed','frame')] +
                [(s,ct.c_int) for s in ('tile','backend','layers','reversal')] +
                [(s,ct.c_float) for s in 'intensity amount chroma iso size coefficient radius halo red green blue gate threshold clip keep broad shadows midtones highlights crisp diffusion span'.split()])

root=Path(__file__).resolve().parent
requested=os.environ.get('LUMEN_BACKEND','auto').lower()
_modes={'auto':0,'cpu':1,'vulkan':2,'python':3}
if requested not in _modes:
    raise ValueError('LUMEN_BACKEND must be auto, cpu, vulkan or python')
_failed=False

@lru_cache(maxsize=1)
def library():
    paths=[root/d/name for d in ('build','build/Release','bin') for name in
           ('liblumencore.so','liblumencore.dylib','lumencore.dll')]
    lib=None
    for path in (p for p in paths if p.is_file()):
        try:
            lib=ct.CDLL(str(path));break
        except OSError as ex:  # wrong OS/arch build next to the right one: try the next candidate
            warnings.warn(str(ex))
    if not lib:return None
    lib.lumen_device.argtypes=[ct.c_int]
    lib.lumen_device.restype=ct.c_char_p
    lib.lumen_render.argtypes=[ct.c_void_p,ct.c_void_p,ct.c_int,ct.c_int,ct.c_void_p,
                               ct.c_int,ct.POINTER(Options)]
    lib.lumen_render.restype=ct.c_char_p
    if hasattr(lib,'lumen_shutdown'):
        lib.lumen_shutdown.argtypes=[]
        lib.lumen_shutdown.restype=None
        atexit.register(lib.lumen_shutdown)
    return lib

def device(backend=None):
    name=backend or requested
    if name=='python':return 'Python / reference'
    lib=library()
    if not lib:
        if name=='auto':return 'Python / reference'
        raise RuntimeError('Native renderer unavailable. Run ./build.sh first.')
    if name=='auto' and _failed:name='cpu'
    return _device(name)

@lru_cache(maxsize=3)
def _device(name):
    s=library().lumen_device(_modes[name])
    if not s:raise RuntimeError('Vulkan compute unavailable. Check the driver and the build.')
    return s.decode()

def enabled():
    return requested!='python' and (library() is not None or requested!='auto')

@lru_cache(maxsize=10)
def cube(key,mode):
    t=stocks.camera(key,mode) if mode else stocks.table(key)
    t=np.ascontiguousarray(t,dtype=np.float32)
    if t.shape!=(len(t),len(t),len(t),3) or not 2<=len(t)<=65:
        raise ValueError('Invalid film cube')
    return t

def process(x,p,frame=0,backend=None,tile=512,span=0):
    global _failed
    backend=backend or requested
    dev=device(backend)
    if dev.startswith('Python'):
        raise RuntimeError('Native renderer is disabled')
    x=np.ascontiguousarray(x,dtype=np.float32)
    if x.ndim!=3 or x.shape[2]!=3 or not np.isfinite(x).all():
        raise ValueError('Expected finite RGB image')
    h,w,_=x.shape
    key=stocks.ids[p['Stock']]
    r=stocks.profiles.get(key,{})
    table=cube(key,p['Camera']) if key and p['Mix'] else None
    reverse=any(s in r.get('category','').lower() for s in ('positive','reversal'))
    cfg=Options(3481+p.get('Seed',0),frame,tile,2 if dev.startswith('Vulkan') else 1,
                1 if r.get('is_bw',False) else 3,int(reverse),
                p['Mix']/100 if table is not None else 0,
                p['Grain']/32 if p['Physical'] else 0,p['Chroma']/100,
                50*p.get('Grain ISO',0) or r.get('iso',200),p['Size'],r.get('grain_coeff',1),
                r.get('halation_radius',80),p['Halation']/100,
                *r.get('halation_rgb',[1,.35,.12]),GATES[p.get('Gauge',0)],*halation.options(p),*grainctl.native(p),span)
    y=np.empty_like(x)
    def run():
        return library().lumen_render(x.ctypes.data,y.ctypes.data,w,h,
            table.ctypes.data if table is not None else None,
            len(table) if table is not None else 0,ct.byref(cfg))
    err=run()
    if err and backend=='auto' and cfg.backend==2:
        warnings.warn('Vulkan failed, switching to native CPU. '+err.decode())
        _failed=True
        cfg.backend=1
        err=run()
    if err:raise RuntimeError(err.decode())
    return y
