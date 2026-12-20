"""Recipes: a saved full look or a subset of modules, stored as .lrecipe JSON.

{"format_version": 1, "name": "...", "modules": {"Light": {"Exposure": 4}, "Stock": {"Stock": "GOLD_200"}}}
A module listed in a recipe owns its keys: keys it omits return to their defaults.
Stock is stored by profile id, never by list index.
"""
import json,os
from pathlib import Path
import stocks,curves,hsl,frames,straylight,portable,filmlab
from engine import controls,defaults,limits

FORMAT_VERSION=1
BUILTIN=Path(__file__).resolve().parent/'recipes'
PRESERVE=('Exposure','Warmth','Tint')
def _keys(*groups):return [k for g in groups for k,*_ in controls.get(g,[])]
MODULES={
    'Stock':['Stock','Mix','Camera','Renderer','Illuminant','Dev time','Dev temp','Discrete sites']+_keys('Develop'),
    'Light':_keys('Light')+[k for k,*_ in curves.controls],
    'Colour':_keys('Colour')+[k for k,*_ in hsl.controls],
    'Texture':_keys('Emulsion','Motion')+['Physical','Gauge'],
    'Optics':_keys('Optics','Halo')+[k for k,*_ in straylight.controls],
    'Frames':[k for k,*_ in frames.controls],
    'Expired':['Years','Storage','Character','Texture','Mottle','Edge Fog','Lab correction','Roll'],
    'Diffuse':['Filter','Strength','Filter warmth'],
    'Prints':['Output','Paper','Print exposure','Print contrast','Grade','Paper warmth','Shadow toner',
              'Highlight toner','Shadows tone','Highlights tone','White point','Black point','Sharpen'],
    'Tube':['Tube EV','Traps','Beam','Fatigue']}

def user_dir():
    return Path(os.environ.get('LUMEN_RECIPE_DIR') or portable.data_dir()/'LumenDesk'/'recipes')

def read(path):
    path=Path(path)
    if path.stat().st_size>1<<20:raise ValueError('Recipe file is too large')
    d=json.loads(path.read_text(encoding='utf-8'))
    if not isinstance(d,dict) or not isinstance(d.get('modules'),dict) or \
       not all(isinstance(m,dict) for m in d['modules'].values()):
        raise ValueError(f'{path.name} is not a recipe')
    if type(d.get('format_version',1))!=int or d.get('format_version',1)>FORMAT_VERSION:
        raise ValueError(f'{path.name} needs a newer Lumen Desk')
    # ponytail: tolerant reader, extra top-level fields (author, notes, ...) are ignored.
    return dict(name=str(d.get('name') or path.stem),modules=d['modules'],path=str(path))

def available():
    found={}
    for folder in (BUILTIN,user_dir()):
        for path in sorted(folder.glob('*.lrecipe')):
            try:r=read(path)
            except Exception:continue
            found.setdefault(r['name'],r)
    return list(found.values())

def find(arg):
    if Path(arg).is_file():return read(arg)
    for r in available():
        if r['name'].casefold()==str(arg).casefold():return r
    raise ValueError(f'Unknown recipe {arg!r}')

def missing(recipe):
    """Human-readable dependency problems. A missing stock blocks applying; unknown keys are skipped."""
    out=[]
    for module in recipe['modules'].values():
        for k,v in module.items():
            if k=='Stock':
                if v not in stocks.ids:out.append(f'Missing film stock {v}')
            elif k not in defaults:out.append(f'Unsupported setting {k}')
            elif type(v)!=int or not limits[k][0]<=v<=limits[k][1]:out.append(f'Invalid value for {k}')
    return out

def apply(p,recipe,preserve=False):
    """Return a new settings dict: p with the recipe's modules applied."""
    problems=[m for m in missing(recipe) if not m.startswith('Unsupported')]
    if problems:raise ValueError('; '.join(problems))
    out=dict(p)
    for name,module in recipe['modules'].items():
        out.update({k:defaults[k] for k in MODULES.get(name,())})
        for k,v in module.items():
            if k=='Stock':out[k]=stocks.ids.index(v)
            elif k in defaults:out[k]=v
    if preserve:out.update({k:p[k] for k in PRESERVE})
    if out['Renderer']==1 and stocks.ids[out['Stock']]!='GOLD_200':out['Renderer']=0
    return out

def capture(p,name,modules=MODULES):
    """Recipe dict for the chosen modules of p as rendered (bypassed modules at defaults). Values equal to the default are omitted."""
    p=filmlab.effective(p);m={}
    for mod in modules:
        m[mod]={k:p[k] for k in MODULES[mod] if p[k]!=defaults[k]}
        if 'Stock' in m[mod] or mod=='Stock':m[mod]['Stock']=stocks.ids[p['Stock']]
    return dict(format_version=FORMAT_VERSION,name=name,modules=m)

def save(recipe,replace=False):
    folder=user_dir();folder.mkdir(parents=True,exist_ok=True)
    stem=''.join(c if c.isalnum() or c in ' -_' else '_' for c in recipe['name']).strip() or 'Recipe'
    path=folder/(stem+'.lrecipe')
    with path.open('w' if replace else 'x',encoding='utf-8') as f:json.dump(recipe,f,indent=2)
    return path
