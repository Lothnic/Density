"""Standalone coverage of procedural frame geometry, controls and video stability."""
from PIL import Image
import numpy as np
import frames
rng=np.random.default_rng(71)
src=Image.fromarray(rng.integers(0,256,(270,480,3),dtype='uint8'))
original=src.tobytes()
assert frames.apply(src,{}) is src
params={key:0 for key,lo,hi in frames.controls}
signatures=set()
for style in range(1,5):
    p=params|{'Frame style':style}
    base=frames.apply(src,p)
    assert base.size==src.size and base.mode=='RGB'
    assert frames.apply(src,p,42).tobytes()==base.tobytes()
    signatures.add(base.tobytes())
    for key,(title,lo,hi,modes) in frames._specs.items():
        out=frames.apply(src,p|{key:hi})
        assert (out.tobytes()!=base.tobytes())==(str(style) in modes),(style,key)
    full={key:hi for key,lo,hi in frames.controls}|{'Frame style':style,'Seed':94}
    a=frames.apply(src,full,5)
    b=frames.apply(src,full,6)
    assert frames.apply(src,full,5).tobytes()==a.tobytes()
    assert (a.tobytes()!=b.tobytes())==(style==3)
    for size in [(1,1),(8,8),(75,271),(253,79)]:
        assert frames.apply(src.resize(size),full).size==size
assert len(signatures)==4 and src.tobytes()==original
print('PASS gate, 35 mm, Super 8, instant paper, all frame sliders, deterministic motion and output dimensions')
