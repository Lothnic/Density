"""Film cadence and roll-coherent motion: exposures, dust, scratches, weave and flicker.

Film fps 0 keeps the legacy behaviour: every output frame is its own exposure and the
motion effects use per-frame randomness. Above 0, the clip clock is quantised to film
exposures and every effect is a pure function of (Seed, exposure index), so seeking and
out-of-order rendering reproduce the same frame.
"""
import math
from fractions import Fraction
import numpy as np
from PIL import Image,ImageDraw

controls=[('Film fps',0,48),('Dust life',1,48),('Scratches',0,100),('Scratch drift',0,100)]
_FLICKER,_WEAVE_X,_WEAVE_Y,_DUST,_SCRATCH=7101,7102,7103,7104,7105


def exposure(frame,fps,p):
    """Film exposure index for output frame `frame` at `fps`. Without a film rate or clock it is `frame`."""
    film=p.get('Film fps',0)
    if not film or not fps:return frame
    # Fractions keep 23.976 and 29.97 sources exact over long clips.
    return math.floor(Fraction(frame)*film/Fraction(fps))


def _smooth(seed,tag,e,period):
    """Unit-variance value noise along the exposure axis, smoothstep between seeded lattice points."""
    t=e/period;i=math.floor(t);f=t-i;f=f*f*(3-2*f)
    a,b=(np.random.default_rng([seed,tag,k]).standard_normal() for k in (i,i+1))
    return a+(b-a)*f


def flicker(p,e):
    return _smooth(p.get('Seed',0),_FLICKER,e,3)


def weave(p,e,m):
    """Gate offsets in [0, 2m], mostly lateral, drifting coherently across exposures."""
    s=p.get('Seed',0)
    a=m*(1+np.clip(_smooth(s,_WEAVE_X,e,7),-1,1))
    b=m*(1+.4*np.clip(_smooth(s,_WEAVE_Y,e,11),-1,1))
    return a,b


def dust(im,p,e):
    """Each speck lives for Dust life exposures. Births are staggered so specks change one at a time."""
    w,h=im.size;s=p.get('Seed',0);life=max(1,p.get('Dust life',1))
    n=int(p['Dust']*.7)
    pen=ImageDraw.Draw(im)
    for i in range(n):
        r=np.random.default_rng([s,_DUST,i,(e+i*life//n)//life])
        a,b=r.integers(w),r.integers(h)
        rad=max(1,int(r.uniform(.0003,.0017)*max(w,h)))
        col=int(r.choice([33,223]))
        pen.ellipse((a,b,a+rad,b+rad),fill=(col,)*3)
    return im


def scratches(im,p,e):
    """Vertical scratches along the film path. They last the whole roll and wander with Scratch drift."""
    k=p.get('Scratches',0)/100
    if not k:return im
    w,h=im.size;s=p.get('Seed',0);drift=p.get('Scratch drift',0)/100
    x=np.array(im,dtype='f')
    width=max(1,round(w/1500))
    for i in range(1+round(4*k)):
        r=np.random.default_rng([s,_SCRATCH,i])
        u,bright=r.uniform(.05,.95),r.random()<.75
        frame=np.random.default_rng([s,_SCRATCH,i,e])
        # A scratch breaks up on some exposures and varies in depth.
        if frame.random()<.15:continue
        u+=drift*.12*_smooth(s,_SCRATCH+1+i,e,24)
        c=min(w-width,max(0,round(u*w)))
        alpha=k*(.35+.3*frame.random())
        x[:,c:c+width]+=((235 if bright else 25)-x[:,c:c+width])*alpha
    return Image.fromarray(np.clip(x+.5,0,255).astype('uint8'))
