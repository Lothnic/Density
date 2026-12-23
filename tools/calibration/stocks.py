"""Film stock registry: the built-in physical Gold 200 table plus user-imported profiles."""
from pathlib import Path
from functools import lru_cache
import os,sys,userstocks,lutio,catalogue
import numpy as np
from PIL import Image,ImageFilter
root=Path(__file__).resolve().parents[2]  # the .cube tables
# Built-in stocks use only original data. Gold 200's table is baked from gold_physics (bake_mobile.py).
# halation_radius is in micrometres on film.
BUILTIN={'GOLD_200':dict(display_name='Harvest 200',iso=200,category='Color Negative · physical model',
    is_bw=False,grid=33,grain_coeff=1,halation_radius=80,halation_strength=.3,halation_rgb=[1,.35,.12],
    bloom=.1,cube='Gold200_Physical_Preview.cube')}
BUILTIN.update(catalogue.profiles())
# Old display names that projects, scripts and batch presets may still use.
aliases={'Kodak Gold 200':'Harvest 200'}
profiles={k:v.copy() for k,v in BUILTIN.items()}
# Optional local research assets. Never shipped; see README.
private=None
if os.environ.get('LUMEN_PRIVATE_ASSETS'):
    sys.path.insert(0,os.environ['LUMEN_PRIVATE_ASSETS'])
    import private_stocks as private
    profiles.update(private.profiles)
builtin_keys=list(profiles)
profiles.update(userstocks.scan())
ids=['']+list(profiles)
def resolve(record):
    p=record.get('settings',{}).copy()
    key=record.get('stock_id')
    if key:
        if key not in ids:raise ValueError('This film profile is missing. Import the same LUT with the original profile details.')
        p['Stock']=ids.index(key)
    elif isinstance(p.get('Stock'),int) and p['Stock']>len(builtin_keys):
        raise ValueError('Missing custom film identity')
    return p

def register(*args):
    key,r=userstocks.install(*args,current=profiles)
    if key not in profiles:
        profiles[key]=r
        ids.append(key)
        names.append(label(r))
    return key

def label(r):
    name=r['display_name']
    for a,b in [('KD ','Kodak '),('FJ ','Fujifilm '),('CN ','CineStill '),('IL ','Ilford '),('PLRD ','Polaroid '),('XPS ','Agfa XPS '),('Vision3 ','Kodak Vision3 ')]:
        if name.startswith(a):return b+name[len(a):]
    return name
names=[label(r) for r in profiles.values()]

@lru_cache(maxsize=32)
def table(key):
    if key.startswith('USER_'):return userstocks.read(key)[1]
    if private and key in private.profiles:return private.table(key)
    return lutio.load(root/profiles[key]['cube'])

def sample(t,x):
    z=np.clip(x,0,1)*(len(t)-1)
    lo=np.minimum(z.astype('i'),len(t)-2);f=z-lo
    out=np.zeros_like(z,dtype='f')
    for i in range(8):
        corner=np.array([i&1,(i>>1)&1,i>>2])
        r,g,b=np.moveaxis(lo+corner,-1,0)
        out+=t[b,g,r]*np.prod(np.where(corner,f,1-f),axis=-1,keepdims=True)
    return out

def camera(key,mode):
    """Camera input modes only change the private research tables. Other tables already take sRGB."""
    if private and key in private.profiles:return private.camera(key,mode,table(key),sample)
    return table(key)

@lru_cache(maxsize=66)
def filt(key,camera_mode):
    t=camera(key,camera_mode) if camera_mode else table(key)
    return ImageFilter.Color3DLUT(len(t),t.ravel(),channels=3)

def apply(im,key,camera_mode,mix):
    y=im.filter(filt(key,camera_mode))
    return y if mix==100 else Image.blend(im,y,mix/100)
