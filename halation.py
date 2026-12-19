"""Halation and push/pull development controls (see gold_physics.push_pull). All defaults are zero and reproduce 0.4.0 output.
Threshold raises the linear level where halation starts. Clip boost adds source energy to
near-clipped highlights. Broad halo is a secondary multiple-reflection scatter. Backing models
the anti-halation layer: it attenuates the single reflection once and the broad halo twice."""
import numpy as np
import lab

controls=[('Halation threshold',0,95),('Clip boost',0,100),('Broad halo',0,100),('AH backing',0,100)]
develop=[('Push pull',-2,3)]
BROAD=6.        # Broad halo radius, multiples of the profile radius (also in native/film.cpp).
BROAD_GAIN=.5   # Broad halo strength at 100%, relative to the primary spread.

def options(p):
    """(threshold, clip gain, backing transmission, broad gain) shared by the native core and the fallback.
    Transmission scales all added halation, so the broad halo is attenuated twice."""
    keep=1-p.get('AH backing',0)/100
    return p.get('Halation threshold',0)/100,p.get('Clip boost',0)/100*3,keep,p.get('Broad halo',0)/100*BROAD_GAIN*keep

def source_mask(y,p):
    """Python fallback source weight on display luma. Defaults give the 0.4.0 mask exactly."""
    t,clip,_,_=options(p)
    m=np.clip((y-(.64+.36*t))/(.36*(1-t)),0,1)
    if clip:m=m*(1+clip*np.clip(5*lab.linear(y)-4,0,1)**2)
    return m
