"""Original built-in catalogue: baked cubes match the model, registry, legacy Gold 200 name."""
from pathlib import Path
import numpy as np
from PIL import Image
import catalogue,stocks,lutio,engine
from engine import looks,defaults,render
root=Path(catalogue.__file__).parent
assert list(stocks.BUILTIN)[:8]==['GOLD_200','PORTRAIT_160','NIGHT_500T','SLIDE_100','MONO_FINE_100','MONO_CINE_250','EXPIRED_400','REEL_8']  # append only
marks=('kodak','fuji','ilford','agfa','polaroid','cinestill')
grey=np.linspace(0,1,17,dtype='f')[:,None].repeat(3,1)
for key in catalogue.CATALOGUE:
    r=stocks.profiles[key]
    assert key in stocks.builtin_keys and r['status']=='Experimental' and r['origin']
    assert not any(m in r['display_name'].lower() for m in marks),r['display_name']
    assert r['cube'].endswith('.cube') and '/' not in r['cube']  # package.sh ships top-level *.cube
    t=lutio.load(root/r['cube'])
    assert t.shape==(33,33,33,3) and np.abs(t-catalogue.bake(key)).max()<1e-6,key
    ramp=stocks.sample(t,grey)
    assert (np.diff(ramp@[.2126,.7152,.0722])>=0).all(),key
    if r['is_bw']:assert np.ptp(t,axis=-1).max()<1e-6,key
    p=defaults|looks[stocks.label(r)]
    assert stocks.ids[p['Stock']]==key and p['Halation']==round(min(100,r['halation_strength']*60))
    im=Image.fromarray(np.random.default_rng(3).integers(0,256,(24,32,3),dtype='uint8'))
    assert render(im,p).size==im.size
# Tungsten night stock: cool in daylight. Only the stock without an anti-halation backing glows more.
night=stocks.profiles['NIGHT_500T']
mid=stocks.sample(stocks.table('NIGHT_500T'),np.array([.46,.46,.46],dtype='f'))
assert mid[2]>mid[0]
assert sorted(catalogue.CATALOGUE,key=lambda k:stocks.profiles[k]['halation_strength'])[-2:]==['NIGHT_500T','NIGHT_800T']
# Every film is its own look.
tables=[stocks.table(k) for k in stocks.BUILTIN]
assert min(np.abs(a-b).mean() for i,a in enumerate(tables) for b in tables[:i])>2/255
# The original built-in keeps its key; the old trademark name is only an alias.
gold=stocks.profiles['GOLD_200']
assert stocks.label(gold)=='Harvest 200' and 'kodak' not in stocks.label(gold).lower()
assert looks['Kodak Gold 200']==looks['Harvest 200'] and stocks.ids[looks['Harvest 200']['Stock']]=='GOLD_200'
old=stocks.resolve(dict(version=4,stock_id='GOLD_200',settings=dict(Stock=1)))
assert stocks.ids[old['Stock']]=='GOLD_200'
assert stocks.resolve(dict(version=1,settings=dict(Stock=1)))['Stock']==stocks.ids.index('GOLD_200')
print(f'PASS {len(catalogue.CATALOGUE)} original catalogue stocks, baked cubes, registry, legacy Gold 200 alias')
