"""Original light leaks and edge burns, evaluated as additional film exposure."""
import numpy as np
import lab

controls=[('Leak',0,100),('Leak warmth',-20,20),('Leak spread',4,40),
          ('Burn',0,100),('Burn warmth',-20,20),('Burn reach',4,40)]
initial={'Burn reach':20,'Leak spread':20}

def apply(x,p,frame):
    if not p['Leak'] and not p['Burn']:return x
    h,w=x.shape[:2]
    lin=lab.linear(x)
    # A roll has one leak position. Slow deterministic drift models gate motion.
    rng=np.random.default_rng(74811+p['Roll'])
    a=np.linspace(0,1,w,dtype='f')[None,:]
    b=np.linspace(0,1,h,dtype='f')[:,None]
    if rng.integers(2):a=1-a
    if rng.integers(2):b=1-b
    phase=rng.uniform(0,6.28)
    drift=.017*np.sin(frame*.041+phase)
    if p['Leak']:
        spread=p['Leak spread']/20
        temp=p['Leak warmth']/20
        center=.3+.36*rng.random()+drift
        # Penumbra and a narrow second reflection from the film edge.
        bow=.058*(b-center)**2+.012*np.sin(10*b+phase)
        d=(a+bow)/spread
        fog=np.exp(-np.maximum(0,d)*9-((b-center)/(.48*spread))**2)
        reflected=np.exp(-((d-.074)/.045)**2-((b-center+.14)/.36)**2)
        tint=lab.rgb([1+.7*temp,.32+.04*temp,.16-.15*temp])
        lin+=(fog+.34*reflected)[...,None]*tint*(p['Leak']*.008)
    if p['Burn']:
        reach=p['Burn reach']/20
        temp=p['Burn warmth']/20
        # Soft, irregular advancing front with a red fringe and hot centre.
        edge=.022*np.sin(20*a+phase)+.009*np.cos(43*a-1.7*phase)
        d=np.sqrt(((1-a)*.72)**2+(b+drift)**2)+edge
        t=(d-.20*reach)/(.055*reach)
        fringe=np.exp(-np.maximum(t,0)*.63)
        hot=1/(1+np.exp(np.clip(t,-50,50)))
        lin+=p['Burn']*.01*(fringe[...,None]*lab.rgb([1+.5*temp,.12,.05-.04*temp])+
                             hot[...,None]*lab.rgb([.85,.85,.65-.28*temp]))
    return lab.display(lin)
