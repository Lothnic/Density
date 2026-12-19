"""Content-addressed local film profiles. No executable files or embedded paths."""
from pathlib import Path
import hashlib,json,os,warnings
import numpy as np

def location():
    data=Path(os.environ.get('XDG_DATA_HOME') or Path.home()/'.local/share')
    return Path(os.environ.get('LUMEN_PROFILE_DIR') or data/'LumenDesk'/'films')

def meta(name,iso,kind,grain,source,edge):
    n=edge
    if kind not in ('negative','positive','mono','creative'):raise ValueError('Invalid profile kind')
    if type(iso)!=int or not 6<=iso<=6400 or not 0<=grain<=2 or type(n)!=int or not 2<=n<=65:
        raise ValueError('Invalid profile data')
    if not name.strip() or len(name)>64 or not name.isprintable() or len(source)>120 or not source.isprintable():
        raise ValueError('Invalid name or source')
    return dict(name=name.strip(),iso=iso,kind=kind,grain=float(grain),source=source,edge=n)

def unpack(m,raw):
    n=m['edge']
    if len(raw)!=n**3*12:raise ValueError('Incorrect table size')
    a=np.frombuffer(raw,dtype='<f4').reshape(n,n,n,3)
    if not np.isfinite(a).all() or a.min()<0 or a.max()>1:raise ValueError('Expected normalized RGB')
    return a

def digest(m,raw):
    h=hashlib.sha256(json.dumps(m,sort_keys=True).encode())
    h.update(raw)
    return 'USER_'+h.hexdigest()

def describe(m):
    mono=m['kind']=='mono'
    category={'negative':'Negative','positive':'Positive','mono':'Monochrome','creative':'Creative'}[m['kind']]
    return dict(display_name='Custom · '+m['name'],iso=m['iso'],category=category+' · sRGB',
                is_bw=mono,grid=m['edge'],grain_coeff=m['grain'],bloom=0,halation_strength=0,
                halation_rgb=[.5]*3 if mono else [1,.35,.12],halation_radius=80,
                custom=True,source=m['source'],kind=m['kind'])

def read(key):
    root=location()
    if len(key)!=69 or not key.startswith('USER_') or any(c not in '0123456789abcdef' for c in key[5:]):
        raise ValueError('Invalid film ID')
    path=root/(key+'.json')
    if path.stat().st_size>4096:raise ValueError('Invalid film metadata')
    m=meta(**json.loads(path.read_text(encoding='utf-8')))
    with (root/(key+'.rgb')).open('rb') as f:raw=f.read(m['edge']**3*12+1)
    if digest(m,raw)!=key:raise ValueError('Film profile failed integrity check')
    return describe(m),unpack(m,raw)

def scan():
    for path in sorted(location().glob('USER_*.json')):
        try:yield path.stem,read(path.stem)[0]
        except Exception as ex:warnings.warn(f'Ignoring damaged local profile {path.name} ({ex})')

def install(path,name,iso,kind,grain,source,current):
    import lutio
    t=lutio.load(path)
    m=meta(name,iso,kind,grain,source,len(t))
    raw=t.astype('<f4',copy=False).tobytes()
    unpack(m,raw)
    key=digest(m,raw)
    if key in current:return key,current[key]
    info=describe(m)
    if any(v['display_name'].casefold()==info['display_name'].casefold() for v in current.values()):
        raise ValueError('That name is in use. Give the new profile a version or scan name.')
    root=location()
    root.mkdir(parents=True,exist_ok=True)
    blob=root/(key+'.rgb')
    metadata=root/(key+'.json')
    with blob.open('xb') as f:f.write(raw)
    try:
        with metadata.open('x',encoding='utf-8') as f:json.dump(m,f)
    except Exception:
        blob.unlink(missing_ok=True)
        raise
    return key,info
