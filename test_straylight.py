from engine import render,defaults
from PIL import Image
import numpy as np

src=Image.new('RGB',(641,321),(20,20,20))
def run(**params):
    return np.asarray(render(src,defaults|params),dtype='f')
for key,extent in [('Leak','Leak spread'),('Burn','Burn reach')]:
    p={key:65}
    a=run(**p)
    assert a.std()>1 and a.min()>=20
    assert np.array_equal(run(**p),a)
    assert run(**p,Roll=6).tobytes()!=a.tobytes()
    assert run(**p,**{extent:4}).mean()<run(**p,**{extent:40}).mean()
    assert run(**p,**{key+' warmth':20})[...,2].mean()<run(**p,**{key+' warmth':-20})[...,2].mean()
print('PASS seeded light leaks and corner burns, size and temperature')
