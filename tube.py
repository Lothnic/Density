"""Three photoconductive targets with trapped charge and beam-limited readout."""
import numpy as np
from PIL import Image
from scipy.ndimage import convolve1d
import colour

class Target:
    def __init__(self):
        self.q=None
    def read(self,im,p,dt=1/30):
        im=colour.to_working(im,p)
        w,h=im.size
        # Constant target sampling density at different video export sizes.
        scale=min(1,960/max(w,h))
        size=(max(1,round(w*scale)),max(1,round(h*scale)))
        x=np.asarray(im.resize(size,Image.Resampling.BILINEAR) if scale<1 else im,dtype='f')/255
        if self.q is None or self.q.shape!=x.shape:
            self.q=np.zeros_like(x);self.trap=np.zeros_like(x);self.fatigue=np.zeros_like(x[...,:1])
        # One full read per source sample. Integrate long frame intervals in substeps.
        count=max(1,round(30*dt));dt=max(.001,min(.2,dt/count))
        light=x*(x*(.305306011*x+.682171111)+.012522878)*2**(p['Tube EV']/10)
        drive=light+3.5*np.maximum(light-.70,0)
        incoming=drive*(dt*30)
        r=p['Traps']/100
        tau=(.028+r*1.2)*np.array([1.18,.82,1.04],dtype='f')
        rate=1-np.exp(-dt/tau)
        stress=dt*np.maximum(drive.max(-1,keepdims=True)-1.1,0)*p['Fatigue']*.0325
        for _ in range(count):
            released=self.trap*rate
            captured=np.minimum(incoming*(.04+.47*r),np.maximum(0,6-self.trap+released))
            self.trap+=captured-released
            self.fatigue=np.clip(self.fatigue*np.float32(np.exp(-dt/3.5))+stress,0,1)
            q=self.q*np.float32(np.exp(-dt/.85))+incoming-captured+released
            removal=1-np.exp(-dt*(55+90*np.minimum(q,1)))
            signal=np.minimum(q*removal,(.78+.015*p['Beam'])*dt*30)
            self.q=np.clip(q-signal,0,4)
        signal/=dt*30
        signal*=1-self.fatigue*np.array([.06,.63,.015],dtype='f')
        v=np.sqrt(signal/(signal+.82))
        s=convolve1d(v,[.15,.7,.15],axis=1,mode='nearest')
        slow=convolve1d(v,[.25,0,.5,0,.25],axis=1,mode='nearest')
        luma=((s-slow)@np.array([.299,.587,.114],dtype='f'))[...,None]
        out=Image.fromarray(np.clip(((slow+luma)*1.22-.012)*255+.5,0,255).astype('uint8'))
        return out.resize((w,h),Image.Resampling.BILINEAR) if scale<1 else out
