"""A grayscale sensitometry study. Generates an importable 33^3 display RGB cube."""
from pathlib import Path
import numpy as np
from scipy.interpolate import PchipInterpolator
import lutio

def study(n=33):
    # Approximate visual readings from the ILFORD DELTA 100 PROFESSIONAL
    # characteristic curve, Processing section, ID-11 stock, 8.5 min, 20 C.
    h=np.arange(12)/4
    density=[.28,.39,.53,.70,.85,1.01,1.17,1.32,1.48,1.64,1.80,1.96]
    curve=PchipInterpolator(h,density)
    rgb=np.indices((n,n,n),dtype=float)[::-1].transpose(1,2,3,0)/(n-1)
    lin=np.where(rgb<=.04045,rgb/12.92,((rgb+.055)/1.055)**2.4)
    y=lin@np.array([.2126,.7152,.0722])
    # These assumptions describe a virtual display rendering, not measured film.
    def output(v):
        u=1.5+np.log10(np.maximum(v,1e-8)/.18)
        d=np.where(u<0,.18+.10*np.exp(4*u),curve(np.clip(u,0,2.75)))
        return 1/(1+np.exp(-3.55*(d-1.21)))
    val=.018+.963*(output(y)-output(0))/(output(1)-output(0))
    return np.repeat(val[...,None],3,axis=3).astype('f')

if __name__=='__main__':
    lutio.save_cube(Path('Delta100_study.cube'),study())
