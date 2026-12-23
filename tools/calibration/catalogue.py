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
    contrast is one value or one per layer (red, green, blue), fog is added base density (expiry), sat scales dye colour about the neutral axis."""
    h=(np.maximum(linear,0)@g.projection(kelvin))*np.float32(10**g.REFERENCE/.18*2**ev)
    if balance!=6500:h=h/(g.illuminant(balance)@g.WEIGHT).astype('f')
    if bw:h=np.repeat((h@PAN)[...,None],3,-1)
    d=GREY+np.asarray(contrast,dtype='f')*(g.latent(h)[0]-GREY)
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
 'REEL_8':('Homereel 50',50,'Color Reversal · Super 8',dict(contrast=1.25,sat=.95,tint=(1.06,1,.9)),2.2,110,.35,[1,.35,.12],.2),
 # Appended after the first eight: projects without a stock_id refer to those by number.
 # Slide grain follows the published RMS granularity (7-10), scaled from Clearwater 100 = RMS 8:
 # grain_coeff = .053*RMS/sqrt(ISO/200). Every other value is a design choice, not a measurement.
 'PORTRAIT_400':('Sitter 400',400,'Color Negative · portrait',dict(ev=.3,contrast=.94,sat=.9,tint=(1.03,1,.96)),.85,70,.25,[1,.4,.18],.12),
 'PORTRAIT_800':('Sitter 800',800,'Color Negative · low-light portrait',dict(ev=.2,contrast=[1.04,1,.96],sat=.98,tint=(1.04,1,.94)),1,80,.35,[1,.38,.15],.15),
 'STUDIO_160':('Atelier 160',160,'Color Negative · soft studio portrait',dict(ev=.25,contrast=.84,sat=.72,tint=(1.01,1,1)),.85,70,.2,[1,.4,.2],.12),
 'CONSUMER_400':('Cornershop 400',400,'Color Negative · consumer daylight',dict(contrast=[1.02,1.08,1.1],sat=1.1,tint=(.98,1.02,.97)),1.2,85,.35,[1,.38,.14],.12),
 'DAY_250D':('Skylight 250D',250,'Color Negative · daylight cine',dict(ev=.35,contrast=.86,sat=.92,tint=(1,1,.99)),.8,60,.1,[1,.3,.1],.08),
 'NIGHT_800T':('Neon 800T',800,'Color Negative · tungsten, no halation backing',dict(ev=.35,kelvin=4000,balance=3200,contrast=1.1,sat=1.12),1.3,140,1.2,[1,.14,.05],.28),
 'CROSS_250':('Crossbath 250',250,'Color Negative · cross-processed cine',dict(contrast=[1.38,1.2,1.02],sat=1.15,tint=(1,1.03,.92)),1.4,90,.4,[1,.3,.1],.14),
 'SLIDE_SOFT_100':('Softwater 100',100,'Color Reversal · soft portrait slide',dict(ev=-.1,contrast=1.14,sat=.96,tint=(1.02,1,1)),.525,60,.1,[1,.4,.2],.05),
 'SLIDE_DAILY_100':('Daytrip 100',100,'Color Reversal · consumer slide',dict(ev=-.1,contrast=1.24,sat=1.02,tint=(1.03,1,.97)),.75,65,.14,[1,.4,.2],.06),
 'SLIDE_VIVID_100':('Rainforest 100',100,'Color Reversal · vivid landscape slide',dict(ev=-.25,contrast=[1.42,1.42,1.5],sat=1.42,tint=(1.01,1,1.02)),.6,60,.12,[1,.4,.2],.05),
 'SLIDE_COOL_100':('Glacier 100',100,'Color Reversal · cool neutral slide',dict(ev=-.1,contrast=[1.26,1.24,1.18],sat=1.06,tint=(.96,1,1.06)),.6,60,.12,[1,.4,.2],.05),
 'SLIDE_HERITAGE_64':('Postcard 64',64,'Color Reversal · mid-century slide',dict(ev=-.25,contrast=[1.5,1.36,1.28],sat=1.12,tint=(1.05,1,.93)),.94,60,.15,[1,.35,.15],.06),
 'INSTANT_640':('Parlour 640',640,'Instant · integral colour print',dict(ev=.1,contrast=[.95,1.02,.8],sat=.8,fog=(.03,.05,.12),tint=(.99,1,.9)),.7,120,.25,[1,.5,.25],.25),
 'MONO_125':('Pewter 125',125,'B&W Negative · classic medium speed',dict(contrast=.95,bw=True),.85,65,.12,[1,1,1],.07),
 'MONO_400':('Graphite 400',400,'B&W Negative · flexible high speed',dict(ev=.15,contrast=.88,bw=True),1.05,75,.18,[1,1,1],.09),
 'MONO_PRESS_400':('Newsprint 400',400,'B&W Negative · gritty press',dict(contrast=1.28,bw=True),1.2,80,.2,[1,1,1],.1)}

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
    root=Path(__file__).resolve().parents[2]
    for k in CATALOGUE:
        if not (root/cube(k)).exists():lutio.save_cube(root/cube(k),bake(k));print('baked',cube(k))
