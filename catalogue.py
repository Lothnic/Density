"""Original built-in stocks. Each is a parameter set for the gold_physics negative and
scanner model, baked to a 33³ sRGB cube. Run `python catalogue.py` to bake missing cubes.
These are virtual looks, not measurements of any commercial film."""
from pathlib import Path
import numpy as np
import gold_physics as g
import lutio

# Density of the reference grey exposure. Contrast pivots here, so middle grey stays put.
GREY=g.latent(np.full(3,10**g.REFERENCE,dtype='f'))[0]
PAN=np.array([.3,.45,.25],dtype='f')  # panchromatic layer weights for monochrome stocks
Y=np.array([.2126,.7152,.0722],dtype='f')

def develop(linear,ev=0.,kelvin=6500,balance=6500,contrast=1.,sat=1.,fog=(0,0,0),tint=(1,1,1),bw=False):
    """sRGB output for linear input. balance is the illuminant the film is balanced for,
    fog is added base density (expiry), sat scales dye colour about the neutral axis."""
    h=(np.maximum(linear,0)@g.projection(kelvin))*np.float32(10**g.REFERENCE/.18*2**ev)
    if balance!=6500:h=h/(g.illuminant(balance)@g.WEIGHT).astype('f')
    if bw:h=np.repeat((h@PAN)[...,None],3,-1)
    d=GREY+contrast*(g.latent(h)[0]-GREY)
    v=g.positive(np.maximum(0,d+np.array(fog,dtype='f')))*np.array(tint,dtype='f')
    y=(v@Y)[...,None]
    return g.encode(y+(0 if bw else sat)*(v-y))

# name, ISO, category, bake parameters, grain_coeff, halation radius µm, strength, rgb, bloom
CATALOGUE={
 'PORTRAIT_160':('Sitter 160',160,'Color Negative · portrait',dict(ev=.3,contrast=.9,sat=.82,tint=(1.03,1,.97)),.8,70,.22,[1,.4,.18],.12),
 'NIGHT_500T':('Lamplight 500T',500,'Color Negative · tungsten night',dict(ev=.4,kelvin=3800,balance=3200,contrast=1.05,sat=1.05),1.5,120,.75,[1,.18,.06],.22),
 'SLIDE_100':('Clearwater 100',100,'Color Reversal · daylight slide',dict(ev=-.2,contrast=1.3,sat=1.1,tint=(.98,1,1.03)),.6,60,.12,[1,.4,.2],.05),
 'MONO_FINE_100':('Silverpoint 100',100,'B&W Negative · fine grain',dict(contrast=1.05,bw=True),.55,60,.1,[1,1,1],.06),
 'MONO_CINE_250':('Monolith 250',250,'B&W Negative · high-contrast cine',dict(contrast=1.55,bw=True),1.2,90,.25,[1,1,1],.1),
 'EXPIRED_400':('Attic 400',400,'Color Negative · expired consumer',dict(ev=-.3,contrast=.8,sat=.78,fog=(.12,.08,.04),tint=(1.07,1,.86)),1.8,90,.4,[1,.45,.15],.18),
 'REEL_8':('Homereel 50',50,'Color Reversal · Super 8',dict(contrast=1.25,sat=.95,tint=(1.06,1,.9)),2.2,110,.35,[1,.35,.12],.2)}

def bake(key,n=33):
    rgb=np.indices((n,n,n),dtype='f')[::-1].transpose(1,2,3,0)/(n-1)
    return develop(g.decode(rgb),**CATALOGUE[key][3]).astype('f')

def cube(key):return f'{key.title().replace("_","")}.cube'

def profiles():
    return {k:dict(display_name=name,iso=iso,category=cat,is_bw=bool(params.get('bw')),grid=33,
                   grain_coeff=gc,halation_radius=rad,halation_strength=hs,halation_rgb=rgbw,bloom=bloom,
                   cube=cube(k),status='Experimental',
                   origin='Original Lumen parameter set for the gold_physics model, baked by catalogue.py.')
            for k,(name,iso,cat,params,gc,rad,hs,rgbw,bloom) in CATALOGUE.items()}

if __name__=='__main__':
    root=Path(__file__).resolve().parent
    for k in CATALOGUE:
        if not (root/cube(k)).exists():lutio.save_cube(root/cube(k),bake(k));print('baked',cube(k))
