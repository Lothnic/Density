"""Desktop film renderer. Inputs and outputs are display-referred RGB."""
import numpy as np
import gold_physics
import stocks,lab,filmcore,hsl,curves,straylight,frames,rawdev,colour,grainctl,filmlab
import temporal
import halation
from PIL import Image,ImageFilter,ImageDraw

controls={
'Stock': [('Mix',0,100)],
'Light': [('Exposure',-30,30),('Midtones',-100,100),('Whites',-100,100),('Blacks',-100,100),('Contrast',-100,100),('Shadows',-100,100),('Highlights',-100,100)],
'Colour': [('Warmth',-100,100),('Tint',-100,100),('Vibrance',-100,100),('Saturation',-100,100),('Fade',0,100)],
'Optics': [('Bloom',0,100),('Halation',0,100),('Vignette',0,100),('Acutance',0,50),('Vintage Lens',0,100)],
'Emulsion': [('Grain',0,100),('Size',1,10),('Chroma',0,100),('Seed',0,9999),('Grain ISO',0,64),('Dust',0,100),('Analogize',0,200),('Push',0,16),('Flash',0,100)],
'Motion': [('Flicker',0,100),('Weave',0,100),('Jitter',0,100),('Breathing',0,100)]}
controls['Motion']+=temporal.controls
controls['Emulsion']+=grainctl.controls
lab.other.update(colour.other);lab.initial.update(colour.initial)
controls.update(RAW=rawdev.controls,HSL=hsl.controls,Curves=curves.controls,Stray=straylight.controls,Frames=frames.controls)
controls.update(Halo=halation.controls,Develop=halation.develop)
defaults={k:lo if lo>0 else 0 for group in controls.values() for k,lo,hi in group}
defaults.update(lab.initial,Mix=100,**straylight.initial,**grainctl.initial)
limits={k:(lo,hi) for group in controls.values() for k,lo,hi in group}
limits.update({k:v[:2] for k,v in lab.ticks.items()})
limits.update({k:(0,v) for k,v in lab.other.items()})
defaults.update(filmlab.initial);limits.update(filmlab.limits)
def stock_recipe(key):
    r=stocks.profiles[key]
    if r.get('custom'):
        return dict(Stock=stocks.ids.index(key),Camera=0,Grain=0 if r['kind']=='creative' else 32,
                    Size=4,Chroma=0,Halation=0,Bloom=0,Physical=int(r['kind']!='creative'))
    return dict(Stock=stocks.ids.index(key),Grain=32,Size=4,Chroma=0,
                Halation=round(min(100,r['halation_strength']*60)),Bloom=round(100*r['bloom']))
looks={
'Clean':{},
'Amber 200':dict(Warmth=26,Contrast=14,Shadows=12,Saturation=12,Grain=26,Size=3,Chroma=15,Halation=24,Fade=9),
'Blue hour 800':dict(Warmth=-32,Contrast=25,Shadows=15,Highlights=-18,Grain=45,Size=5,Chroma=32,Halation=60,Bloom=22,Vignette=24),
'Soft portrait':dict(Warmth=13,Saturation=-17,Contrast=-8,Fade=15,Bloom=27,Grain=17,Size=2),
'Ink 400':dict(Saturation=-100,Contrast=42,Grain=39,Size=4,Shadows=-9,Vignette=22),
'Coastal slide':dict(Saturation=40,Contrast=32,Warmth=-8,Grain=12,Highlights=-15),
'Home movie':dict(Warmth=32,Fade=28,Grain=50,Size=6,Chroma=27,Weave=37,Flicker=44,Dust=40,Bloom=27,Vignette=48)}
looks.update({stocks.label(r):stock_recipe(k) for k,r in stocks.profiles.items()})
looks.update({a:looks[b] for a,b in stocks.aliases.items() if b in looks})
def to_image(x):
    return Image.fromarray(np.clip(x*255+.5,0,255).astype('uint8'))
def render(im,p,frame=0,precise=False,span=0):
    # frame is the film exposure index; callers with a clip clock map it with temporal.exposure.
    # span: full-frame long side when im is a proxy or crop, so grain keeps its film scale.
    p=filmlab.effective(p)
    if p==defaults:return im.copy()
    im=rawdev.apply(im,p)
    if p['Renderer']==2:
        from tube import Target
        return Target().read(im,p)
    im=colour.to_working(im,p)
    w,h=im.size
    rng=np.random.default_rng(3481+frame)
    x=np.asarray(im,dtype='f')/255
    ev=p['Exposure']/10+(temporal.flicker(p,frame) if p['Film fps'] else rng.normal())*p['Flicker']*.0012
    sim=p['Renderer']==1
    if sim and stocks.ids[p['Stock']]!='GOLD_200':
        raise ValueError('Physical rendering requires Kodak Gold 200')
    if ev and not sim:
        # Source is 8-bit. A 256-entry sRGB decode/expose/encode table is exact here.
        ramp=np.arange(256,dtype='f')/255
        transfer=lab.display(lab.linear(ramp)*2**ev)
        x=transfer[np.asarray(im)]
    x*=np.array([1+p['Warmth']*.002,1,1-p['Warmth']*.002],dtype='f')
    y=(x[:,:,0]*.2126+x[:,:,1]*.7152+x[:,:,2]*.0722)[:,:,None].clip(0,1)
    x+=(p['Shadows']*(1-y)**3+p['Highlights']*y**3)*.002
    if p['Midtones'] or p['Whites'] or p['Blacks']:
        x+=(p['Midtones']*4*y*(1-y)+p['Whites']*y**5+p['Blacks']*(1-y)**5)*.002
    if p['Tint']:x*=lab.rgb([1+p['Tint']*.001,1-p['Tint']*.0016,1+p['Tint']*.001])
    if p['Vibrance']:
        x+=(x-lab.y(x))*(1-np.clip(np.ptp(x,axis=2,keepdims=True),0,1))*p['Vibrance']*.01
    if p['Push']:x=(x-.4)*(1+p['Push']*.025)+.4+p['Push']*.004
    if p['Flash']:
        xx=np.linspace(-1,1,w,dtype='f');yy=np.linspace(-1,1,h,dtype='f')
        x+=np.exp(-1.4*(yy[:,None]**2+xx**2))[...,None]*p['Flash']*.004*(1-x)
    if p['Analogize']:x+=(lab.blur(x,.95)-x)*p['Analogize']*.004
    x=(x-.45)*(1+p['Contrast']*.007)+.45
    x=x*(1-.004*p['Fade'])+.0024*p['Fade']
    x=curves.apply(x,p)
    x=hsl.apply(x,p)
    key=stocks.ids[p['Stock']]
    r=stocks.profiles.get(key,{})
    if p['Vintage Lens']:
        edge=np.minimum(1,np.linspace(-1,1,h,dtype='f')[:,None]**2+np.linspace(-1,1,w,dtype='f')**2)
        x+=(lab.blur(x,max(1,max(w,h)/750))*.86-x)*(edge[...,None]*p['Vintage Lens']*.01)
    x=lab.diffuse(x,p)
    x=straylight.apply(x,p,frame)
    native=not sim and filmcore.enabled() and (bool(key and p['Mix']) or bool(p['Halation']) or bool(p['Physical'] and p['Grain']))
    gate=filmcore.GATES[p['Gauge']]
    if p['Bloom'] or (not native and p['Halation']):
        scale=max(1,max(w,h)/800)
        sm=to_image(x*np.clip((y-.64)/.36,0,1)).resize((max(1,int(w/scale)),max(1,int(h/scale))))
        t,boost,keep,broad=halation.options(p)
        # Own halation source only when threshold or clip boost change it. Taken before bloom.
        hs=to_image(x*halation.source_mask(y,p)/(1+boost)).resize(sm.size) if t or boost else sm
        def glow(rad,sm=sm):
            return np.asarray(sm.filter(ImageFilter.GaussianBlur(max(.6,rad*max(sm.size)/800))).resize((w,h)),dtype='f')/255
        if p['Bloom']: x+=glow(15)*p['Bloom']*.009
        if not native and p['Halation']:
            # Radius in micrometres on film; glow() takes 1/800ths of the long side.
            rad=r.get('halation_radius',80)/1000/gate*800*1.5
            spread=glow(rad,hs)+broad*glow(rad*halation.BROAD,hs) if broad else glow(rad,hs)
            x+=np.maximum(0,spread-glow(1,hs))*(1+boost)*np.array(r.get('halation_rgb',[1,.35,.12]),dtype='f')*p['Halation']*.024*keep
    if p['Vignette']:
        radius=np.linspace(-1,1,h,dtype='f')[:,None]**2+np.linspace(-1,1,w,dtype='f')**2
        x*=(1-radius[:,:,None]**1.5*.0029*p['Vignette'])
    if p['Acutance']:
        x+=p['Acutance']*.02*(x-lab.blur(x,.9))
    x=lab.age(x,p,r)
    if p['Grain ISO']:
        r=r|dict(iso=50*p['Grain ISO'])
    if sim:
        x=gold_physics.render(x,ev=ev,mix=p['Mix']/100,grain=p['Grain']/100,halo=p['Halation']/100*halation.options(p)[2],push=p['Push pull'],
            seed=3481+p['Seed']+frame,gate=gate,kelvin=100*p['Illuminant'],
            time_pct=p['Dev time'],temp_c=p['Dev temp'],size=p['Size'],discrete=p['Discrete sites'])
    elif native:
        x=filmcore.process(x,p,frame,span=span)
    if not sim and not native and key and p['Mix']:
        x=np.array(stocks.apply(to_image(x),key,p['Camera'],p['Mix']),dtype='f')/255
    x=lab.finish(lab.damage(x,p,r),p)
    if not sim and p['Grain'] and not (native and p['Physical']):
        ref=span or max(w,h)
        # Cells finer than a proxy pixel are averaged by the downscale below.
        step=max(1,(36/gate)*p['Size']*.00065*ref*(r.get('iso',200)/200)**.25*grainctl.step(p))*(max(w,h)/ref)
        grain_rng=np.random.default_rng(3481+frame+p["Seed"]) if p["Seed"] else rng
        def noise():
            n=grain_rng.standard_normal((max(1,round(h/step)),max(1,round(w/step))),dtype=np.float32)
            return np.asarray(Image.fromarray(n).resize((w,h),Image.Resampling.BILINEAR))[:,:,None]
        c=p['Chroma']/100
        n=noise()*(1-c)
        if c:n=n+c*np.concatenate([noise() for _ in range(3)],axis=2)
        shape=.22+3.12*y*(1-y)
        if p['Physical']:
            # ponytail: Python fallback for physical grain. Amplitude follows the Gold 200
            # developable-site variance (gold_physics.latent); no dye clouds. The native core is exact.
            unit=np.float32(10**gold_physics.REFERENCE/.18)
            var=gold_physics.latent(np.repeat(lab.linear(y)*unit,3,axis=2))[1][...,1:2]
            ref=gold_physics.latent(np.full(3,lab.linear(np.float32(.46))*unit,dtype='f'))[1][1]
            shape=np.sqrt(var/ref)*(.22+3.12*.46*.54)
        shape=shape*grainctl.tone(y,p)/(1+p['Dye diffusion']/100)
        x+=n*shape*p['Grain']*.0011*r.get('grain_coeff',1)*(r.get('iso',200)/200)**.5
    if p['Saturation']:
        grey=(x[:,:,0]*.2126+x[:,:,1]*.7152+x[:,:,2]*.0722)[:,:,None]
        x=grey+(x-grey)*(1+p['Saturation']/100)
    if precise and not (p['Dust'] or p.get('Scratches') or p['Weave'] or p['Jitter'] or p['Breathing'] or p.get('Frame style',0)):
        # ponytail: float result for 16-bit/float writers. Dust, motion and frames stay 8-bit PIL operations.
        return np.clip(x,0,1).astype('f')
    out=to_image(x)
    if p['Dust'] and p['Film fps']:temporal.dust(out,p,frame)
    elif p['Dust']:
        pen=ImageDraw.Draw(out)
        for _ in range(int(p['Dust']*.7)):
            a,b=rng.integers(w),rng.integers(h)
            r=max(1,int(rng.uniform(.0003,.0017)*max(w,h)))
            col=int(rng.choice([33,223]))
            pen.ellipse((a,b,a+r,b+r),fill=(col,)*3)
    out=temporal.scratches(out,p,frame)
    if (p['Weave'] or p['Jitter'] or p['Breathing']) and min(w,h)>4:
        m=p['Weave']*.00008
        a,b=temporal.weave(p,frame,m) if p['Film fps'] else rng.uniform(0,2*m,2)
        z=p['Breathing']*.00016*(1+np.sin(frame*.095));j=p['Jitter']*.00008
        out=out.transform((w,h),Image.Transform.AFFINE,(1-2*m-2*z,0,(a+z)*w,0,1-2*m-2*j-2*z,(b+z+j*(1+np.sin(frame*1.72)))*h),Image.Resampling.BILINEAR)
    return frames.apply(out,p,frame)
