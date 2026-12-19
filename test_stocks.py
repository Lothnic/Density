"""Built-in stocks: original data only, direct sampling, bypass, seeded physical and fast grain."""
import os,hashlib
from pathlib import Path
import numpy as np
from PIL import Image
import stocks
from engine import render,defaults,looks
root=Path(stocks.__file__).parent
if not os.environ.get('LUMEN_PRIVATE_ASSETS'):
    # Silver Halide derived material must stay out of the package.
    assert stocks.private is None and stocks.builtin_keys[0]=='GOLD_200'
    for name in ['atlas','profiles.json','classic.py','physical.py','Control_inventory.csv','Film_matching.md','LumenDesk_Preview.png']:
        assert not (root/name).exists(),name
rng=np.random.default_rng(18)
rgb=rng.integers(0,256,(64,96,3),dtype='uint8')
im=Image.fromarray(rgb)
results=set()
for key in stocks.builtin_keys:
    name=stocks.label(stocks.profiles[key])
    p=defaults|looks[name]
    raw=render(im,defaults|dict(Camera=0,Stock=p['Stock']))
    assert render(im,defaults|dict(Stock=p['Stock'],Mix=0)).tobytes()==im.tobytes()
    x=np.array(raw)
    ref=stocks.sample(stocks.table(key),rgb/255)*255
    delta=np.abs(x-ref).max()
    assert delta<1.1,delta
    y=render(im,p|dict(Physical=1))
    assert y.tobytes()==render(im,p|dict(Physical=1)).tobytes()
    assert render(im,p).tobytes()!=y.tobytes()
    assert render(im,p,1).tobytes()!=render(im,p).tobytes()
    # Python-path partial intensity blends through PIL (regression: missing Image import).
    assert stocks.apply(im,key,0,50).size==im.size
    results.add(hashlib.sha256(raw.tobytes()).hexdigest())
    print(key,round(delta,3),np.asarray(y).mean().round(1))
assert len(results)==len(stocks.builtin_keys)
print(f'PASS {len(results)} built-in transforms, original data only, direct sampling, bypass, seeded physical and fast modes')
