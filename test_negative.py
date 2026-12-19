"""Model invariants, UI switching, and CPU rendering. No private photos required."""
import os
os.environ['QT_QPA_PLATFORM']='offscreen'
import numpy as np
from PIL import Image
import gold_physics as g
import engine,stocks,batch
from main import QApplication,Desk
rng=np.random.default_rng(5)
x=rng.random((32,64,3),dtype=np.float32)
for k in [3200,6500,8400]:
    a=g.expose_spectrum((x@g.BASIS.T)*g.illuminant(k))
    b=(x@g.projection(k))*(10**g.REFERENCE/.18)
    np.testing.assert_allclose(a,b,rtol=1e-6)
np.testing.assert_allclose(g.projection().sum(0),1,atol=1e-6)
assert g.development(100,38)==1 and g.development(120,40)>1
assert np.sqrt(np.mean((g.P@g.MASS+g.BASE-g.STATUS)**2))<.006
m=g.colour(np.geomspace(.0001,1,256)[:,None]*np.ones(3))
assert np.isfinite(m).all() and np.diff(m,axis=0).min()>-1e-5
assert np.allclose(g.render(x,mix=0),x)
assert np.allclose(g.render(x),g.colour(g.decode(x)),atol=1e-5)
for discrete in [False,True]:
    def sample(seed):
        return g.render(x,seed=seed,halo=.75,grain=.5,discrete=discrete)
    assert np.array_equal(sample(12),sample(12))
    assert not np.array_equal(sample(12),sample(13))
    assert sample(12).min()>=0 and sample(12).max()<=1
flat=np.full((96,96,3),.07,dtype='f')
mean,sample=g.latent(flat,rng,60)
assert abs(sample.mean())<.002 and sample.std()>.001
app=QApplication([])
d=Desk();d.choice('Renderer',1)
assert d.p['Renderer']==1 and stocks.ids[d.p['Stock']]=='GOLD_200'
d.choice('Discrete sites',1)
im=Image.fromarray((x*255).astype('uint8'))
assert engine.render(im,d.p).tobytes()!=im.tobytes()
d.preset('Amber 200');assert d.p['Renderer']==0
d.undo(False);assert d.p['Renderer']==1
d.close()
print('PASS spectral projection, density fit, development, grain statistics, mode switch and undo')
