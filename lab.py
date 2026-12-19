"""Lumen Desk Film stages. Controls use integer ticks in project files."""
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter, convolve1d
from scipy.special import expit,logit
import stocks
# Print looks: name, contrast factor, paper white balance. Original design values.
PRINTS=[('Neutral print',1.,[1,1,1]),('Warm print',.9,[1.04,1,.93]),('Contrast print',1.35,[.99,1,1.02])]
STORAGE=['Fridge','Drawer','Hot car']
# Storage temperatures in °C. Ageing rate doubles every 10 °C (Arrhenius rule of thumb).
STORAGE_C=(5,20,35)
CHARACTERS=['Warm','Teal','Magenta','Neutral']
FILTERS=['Off','Pro-Mist','Black Pro-Mist','Glimmer','Cinebloom','Lens (clean glass)']
OUTPUTS=['Direct','Cinema','Darkroom','Scanner','Optical','LED Table','Projector']
TONERS=['Selenium','Sepia','Gold','Cyanotype','Platinum']
# One toning colour per toner, as a multiplicative target. Original design values.
TONES=[[.9,.82,.95],[1,.84,.62],[.86,.92,1],[.55,.74,1],[.97,.93,.86]]
# Ageing per character: fog colour, per-channel speed loss, per-channel contrast loss.
CASTS=[[[1,.6,.3],[.6,.8,1],[.8,.9,1]],[[.35,.7,1],[1,.7,.5],[1,.85,.7]],
       [[1,.4,.9],[.6,1,.65],[.85,1,.85]],[[1,1,1]]*3]
# Diffusion filters: strength, luminance-weighted source, [(radius / long side, share, tinted)].
MIST=[(.15,0,[(.005,.6,1),(.025,.4,0)]),(.12,1,[(.005,.6,1),(.025,.4,0)]),
      (.12,1,[(.0015,.4,0),(.005,.5,1),(.025,.1,0)]),(.2,0,[(.006,.2,1),(.04,.8,0)]),
      (.1,1,[(.006,.5,0),(.02,.3,0),(.05,.2,0)])]
choices={'Storage':STORAGE,'Character':CHARACTERS,'Filter':FILTERS,'Output':OUTPUTS,
         'Paper':[name for name,_,_ in PRINTS],
         'Shadow toner':TONERS,'Highlight toner':TONERS}
# key: min tick, max tick, default tick, display units per tick
ticks={'Traps':(0,100,65,1),'Tube EV':(-20,20,0,.1),'Beam':(0,100,40,1),'Fatigue':(0,100,40,1),'Illuminant':(28,90,65,100),'Dev time':(60,150,100,1),'Dev temp':(32,44,38,1),'Years':(0,50,0,1),'Texture':(0,20,14,.05),'Mottle':(0,20,14,.05),'Edge Fog':(0,20,10,.05),
       'Strength':(5,80,20,.025),'Filter warmth':(-20,20,0,.05),'Print exposure':(-40,40,0,.05),
       'Print contrast':(40,120,70,.01),'Grade':(0,10,4,.5),'Paper warmth':(-20,20,0,.05),
       'Shadows tone':(0,50,0,.02),'Highlights tone':(0,50,0,.02),'White point':(80,100,100,.01),
       'Black point':(0,20,0,.01),'Sharpen':(0,40,0,.05)}
other={'Discrete sites':1,'Renderer':2,'Gauge':4,'Roll':999999,'Lab correction':1,'Stock':len(stocks.profiles),'Camera':2,'Physical':1}|{k:len(v)-1 for k,v in choices.items()}
initial={k:0 for k in other}|{k:v[2] for k,v in ticks.items()}|{'Storage':1,'Highlight toner':1,'Camera':2}
def rgb(v):return np.asarray(v,dtype=np.float32)
def y(x):return (x@rgb([.2126,.7152,.0722]))[...,None]
def linear(x):
    x=x.clip(0,1)
    return np.where(x<=.04045,x/12.92,((x+.055)/1.055)**2.4)
def display(x):
    x=x.clip(0,1)
    return np.where(x<=.0031308,x*12.92,1.055*x**(1/2.4)-.055)
def resize(x,w,h):
    return np.stack([np.asarray(Image.fromarray(rgb(ch)).resize((w,h),Image.Resampling.BILINEAR)) for ch in np.moveaxis(x,2,0)],axis=2)
def blur(x,sigma):
    h,w=x.shape[:2];s=max(1,sigma/3)
    small=resize(x,max(1,round(w/s)),max(1,round(h/s))) if s>1 else x
    result=gaussian_filter(small,(sigma/s,sigma/s,0),mode='nearest')
    return resize(result,w,h) if s>1 else result

def diffuse(x,p):
    if not p['Filter']:return x
    power,mask,parts=MIST[p['Filter']-1]
    l=linear(x)
    # Scattered light: linear light, optionally weighted by luminance, boosted near clipping.
    src=l*(np.sqrt(y(l)) if mask else 1)*(1+2*l**6)
    warm=p['Filter warmth']/20;tint=rgb([1+.12*warm,1,1-.18*warm]);tint/=float(y(tint)[0])
    glow=sum(blur(src,max(.4,max(x.shape[:2])*radius))*amount*(tint if coloured else 1)
             for radius,amount,coloured in parts)
    # Very wide neutral scattering also carries a small share of the glass colour.
    if not any(row[2] for row in parts):glow*=tint
    return display(l+power*p['Strength']*.025*(glow-src))

def age_params(p,r):
    age=p['Years']*2**((STORAGE_C[p['Storage']]-20)/10)
    a=1-np.exp(-age/40*(max(50,r.get('iso',200))/200)**.4)
    hue=3 if r.get('is_bw') else p['Character']
    fog,loss,flat=rgb(CASTS[hue])
    return a, .1*a*fog, 2**(-1.5*a*loss), 1-.3*a*flat

def age(x,p,r):
    if not p['Years']:return x
    a,fog,gain,gamma=age_params(p,r)
    def develop(z):return .18*np.maximum(z*gain/.18,0)**gamma+fog
    v=develop(linear(x))
    if p['Lab correction']:v*=np.clip(.18/develop(.18),1/16,16)
    return display(v)

def damage(x,p,r):
    if not p['Years']:return x
    a,fog,_,_=age_params(p,r)
    h,w=x.shape[:2]; rng=np.random.default_rng(305+p['Roll'])
    if p['Texture']:
        amt=p['Texture']/20*a
        x=x+(blur(x,max(.55,max(w,h)*.0012))-x)*amt*.6
    fw=fog/np.maximum(fog.max(),1e-6)
    if p['Mottle']:
        grid=rgb(rng.normal(0,1,(13,17,3)))
        grid=.65*grid.mean(2,keepdims=True)+.35*grid
        noise=resize(grid,w,h)
        x=x+noise*fw*(np.maximum(1-y(x)/.7,0)**1.2)*p['Mottle']/20*a*.145
    if p['Edge Fog']:
        edge=rng.uniform(.45,1.45,4)
        u=np.linspace(0,1,w,dtype='f')[None,:];v=np.linspace(0,1,h,dtype='f')[:,None]
        f=sum(k*np.exp(-t*13) for k,t in zip(edge,[u,1-u,v,1-v]))
        x=x+rgb(f)[...,None]*fw*a*.25*(p['Edge Fog']/20)
    return x.clip(0,1)

def cinema(x,p):
    # Print density as a logistic of log exposure, anchored so mid grey prints near 0.46.
    _,contrast,white=PRINTS[p['Paper']]
    stops=np.log2(np.maximum(linear(x),1e-5)/.18)+p['Print exposure']*.05
    k=.6*contrast*p['Print contrast']/70
    return np.clip(expit(k*stops+logit(.46))*rgb(white),0,1)

def darkroom(x,p):
    # Paper grade 2 is neutral. Each grade scales contrast in logit space by 2^0.3.
    c=2**((p['Grade']*.5-2)*.3)
    v=expit(c*logit(np.clip(x,1e-4,1-1e-4)))
    lum=y(v)
    v=np.clip(v*(1+p['Paper warmth']/20*rgb([.06,.02,-.06])*lum),0,1);lum=y(v)
    low,high=(1-lum)**2,lum**2
    return np.clip(v+v*(rgb(TONES[p['Shadow toner']])-1)*low*p['Shadows tone']/50+
                   v*(rgb(TONES[p['Highlight toner']])-1)*high*p['Highlights tone']/50,0,1)

def finish(x,p):
    mode=p['Output']
    if not mode:return x
    if mode==1:return cinema(x,p)
    if mode==2:return darkroom(x,p)
    col=x.clip(0,1)
    if mode==3:
        v=col*.935+.045
        v+=np.maximum(1-2*y(v),0)*rgb([-.015,.015,.025])
    elif mode==4:v=(col*.99+.01)*rgb([1.02,1.005,.985])
    elif mode==5:v=col+np.maximum(2*y(col)-1,0)*rgb([-.005,0,.015])
    else:
        v=(col@rgb([[1.1,-.05,-.1],[-.05,1.1,.15],[-.05,-.05,.95]])).clip(0,1)
        v+=.1*(1-v)*blur(col*np.maximum((y(col)-.65)/.35,0),max(1,max(col.shape[:2])/80))
    span=(p['White point']-p['Black point'])/100
    v=np.clip((v-p['Black point']/100)/span,0,1)
    if p['Sharpen']:
        soft=col
        for axis in [0,1]:soft=convolve1d(soft,[.25,.5,.25],axis=axis,mode='nearest')
        v+=(col-soft)*(p['Sharpen']*.05/span)
    return v.clip(0,1)
