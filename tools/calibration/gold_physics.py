"""Gold 200 daylight negative and scanner model. See Physical.md for assumptions.
Layer order is red-sensitive/cyan, green-sensitive/magenta, blue-sensitive/yellow.
All arrays end in channel or wavelength. No 3D colour LUT is used by this renderer.
"""
import numpy as np
from scipy.special import gammainc
from scipy.optimize import nnls
from scipy.ndimage import gaussian_filter
from functools import lru_cache

# Approximate graph readings inherited from Lumen Camera (E-7022, Feb 2016).
LOG_H=np.arange(-3,1.01,.25)
STATUS=np.array([
 [.21,.24,.30,.43,.56,.73,.87,.99,1.13,1.27,1.40,1.51,1.63,1.75,1.89,2.02,2.24],
 [.55,.59,.65,.78,.93,1.09,1.25,1.42,1.56,1.70,1.84,1.97,2.10,2.21,2.33,2.47,2.54],
 [.88,.93,1.02,1.17,1.32,1.48,1.65,1.84,2.01,2.17,2.34,2.48,2.62,2.75,2.88,2.99,3.10]]).T
REFERENCE=-1.14
WAVE=np.arange(400,701,10,dtype=float)
def bell(center,width):
    return np.exp(-.5*((WAVE[:,None]-np.array(center))/np.array(width))**2)
def rownorm(a):
    return a/a.sum(axis=-1,keepdims=True)
# Bounded spectral reconstruction, equal RGB gives spectrally flat reflectance.
BASIS=rownorm(bell([634,543,446],[32,28,30]))
SENS=bell([636,545,446],[31,25,24])
LENS=.96-.08*((WAVE-550)/150)**2
def illuminant(kelvin):
    """Relative radiant power of an ideal blackbody. This is not a D65 SPD."""
    w=WAVE*1e-9
    s=1/(w**5*np.expm1(.01438776877/(w*kelvin)))
    return s/s.mean()
# Photon flux is proportional to energy times wavelength / (h*c).
# The common factor and equal wavelength interval cancel in grey normalization.
WEIGHT=SENS*(WAVE*LENS)[:,None]
WEIGHT=WEIGHT/(illuminant(6500)@WEIGHT)
def expose_spectrum(radiance,ev=0):
    """Input in relative radiant power, sampled every 10 nm at WAVE."""
    a=np.asarray(radiance)
    if a.shape[-1]!=len(WAVE) or np.any(a<0) or not np.isfinite(a).all():
        raise ValueError("Expected 31 nonnegative finite spectral samples")
    return (a@WEIGHT)*(10**REFERENCE/.18)*2**ev
@lru_cache(32)
def projection(kelvin=6500):
    # Factor the exact integral for the three basis functions out of the pixel loop.
    return ((BASIS.T*illuminant(kelvin))@WEIGHT).astype('f')
# Distribution of relative photon collection areas, four effective hits per site.
RATES=4*10**(-np.linspace(-3.1,1.08,16))
P=gammainc(4,10**LOG_H[:,None]*RATES)
BASE=STATUS[0]
# Regularised nonnegative dye contributions. Status M is a density proxy.
FIT=np.vstack([P,.07*np.diff(np.eye(len(RATES)),axis=0)])
MASS=np.stack([nnls(FIT,np.r_[v,np.zeros(len(RATES)-1)])[0] for v in (STATUS-BASE).T],axis=1).astype('f')
def development(time_pct=100,temp_c=38):
    """First-order effective development rate relative to 100%, 38 C."""
    if not (1<=time_pct<=300 and 0<=temp_c<=60):raise ValueError('Invalid development settings')
    return -np.expm1(-2*time_pct/100*2**((temp_c-38)/10))/-np.expm1(-2.)
def push_pull(stops):
    """Push (+) or pull (-) processing, -2..+3 stops: (density gain, speed gain in stops, grain factor).
    Extended development raises contrast and density, recovers a little shadow speed and coarsens grain."""
    if not -2<=stops<=3:raise ValueError('Push/pull must be between -2 and +3 stops')
    return 1+.12*stops,.3*stops,2**(.25*stops)
def latent(h,rng=None,sites=0):
    """Expected dye density plus its variance, or a random deviation with rng."""
    h=np.asarray(h,dtype='f')
    mean=np.zeros_like(h);var=np.zeros_like(h)
    for rate,mass in zip(RATES.astype('f'),MASS):
        q=np.minimum(h*rate,32)
        p=np.clip(1-np.exp(-q)*(1+q*(1+q*(.5+q/6))),0,1)
        mean+=mass*p
        if rng is None:
            var+=mass*p*(1-p)
        else:
            # Sum independent developable sites per sensitivity class. A
            # binomial draw is statistically equivalent to N Bernoulli trials.
            counts=np.maximum(1,np.rint(mass*sites).astype(np.int64))
            var+=(rng.binomial(counts,p)/counts-p)*mass
    return mean,var

# Proxy spectral absorption of three dyes, orange mask and scanner bands.
DYES=bell([650,548,448],[48,39,36]).astype('f')
MASK=np.interp(WAVE,[400,450,550,650,700],[.94,.88,.55,.21,.18])
# Flat-field by dividing the scanner integral by the clear film reading.
SCANNER=rownorm((bell([645,546,449],[21,18,19])*(WAVE*10**(-MASK))[:,None]).T).T.astype('f').copy()
def scan_density(density):
    """Beer-Lambert transmission, then integrate light before taking the log."""
    flat=density.reshape(-1,3)
    light=np.exp((flat@DYES.T)*np.float32(-np.log(10.)))@SCANNER
    return -np.log10(np.maximum(light,1e-9)).reshape(density.shape)

def _reference():
    h=np.full(3,10**REFERENCE)
    d=latent(h)[0]
    ref=scan_density(d)
    # Invert local scanner cross-talk at middle grey. Maintain the density curve's toe.
    eps=.002
    jac=np.stack([(scan_density(d+e)-scan_density(d-e))/(2*eps) for e in np.eye(3)*eps])
    gamma=(latent(h*10**.5)[0]-latent(h*10**-.5)[0])
    correction=np.linalg.inv(jac)@np.diag(1/gamma)
    return ref.astype('f'),correction.astype('f')
MID,INVERSE=_reference()
BALANCE=np.array([1.045,1.,.94],dtype='f')
def positive(density):
    # Central scan calibration, followed by a soft shoulder above diffuse white.
    v=.18*10**((scan_density(density)-MID)@INVERSE)*BALANCE
    return np.minimum(.78,v)+.22*(-np.expm1(-np.maximum(0,v-.78)/.22))
def encode(v):
    return np.where(v<=.0031308,v*12.92,1.055*np.maximum(v,0)**(1/2.4)-.055).clip(0,1)
def decode(v):
    v=np.clip(v,0,1)
    return np.where(v<=.04045,v/12.92,((v+.055)/1.055)**2.4)
def colour(linear,ev=0,kelvin=6500,gain=1.):
    """Deterministic colour-only reference. Linear inputs can exceed one."""
    h=(np.maximum(linear,0)@projection(kelvin))*np.float32((10**REFERENCE/.18)*2**ev)
    return encode(positive(latent(h)[0]*gain))
def render(x,ev=0,mix=1,grain=0,halo=0,seed=0,gate=36,kelvin=6500,
           time_pct=100,temp_c=38,size=4,discrete=False,push=0):
    """sRGB image. Halation is added at exposure, granularity at dye formation."""
    linear=decode(x)
    base=encode(linear*2**ev) if ev else np.clip(x,0,1)
    if mix<=0:return base
    gain=np.float32(development(time_pct,temp_c))
    if push:
        dens,speed,coarse=push_pull(push)
        gain*=np.float32(dens);ev+=speed;grain*=coarse
    h=(linear@projection(kelvin))*np.float32((10**REFERENCE/.18)*2**ev)
    height,width=x.shape[:2]
    pitch=gate*1000/max(width,height)
    if halo:
        # Reflected photons re-expose the emulsion through the backing.
        h+=halo*np.array([.145,.031,.006],dtype='f')*gaussian_filter(h,(80/pitch,80/pitch,0),mode='reflect')
    rng=np.random.default_rng(seed)
    out=np.empty_like(h)
    # Couple adjacent dye sites only after sampling, across stripe boundaries.
    sites=max(8.,.55*pitch*pitch*(4/size)**.65)
    stripe=max(1,65536//width)
    if grain:
        noise=np.empty_like(h)
    for i in range(0,height,stripe):
        cut=slice(i,i+stripe)
        d,var=latent(h[cut],rng if grain and discrete else None,sites)
        if grain:
            noise[cut]=var if discrete else rng.standard_normal(d.shape,dtype=np.float32)*np.sqrt(var/sites)
        out[cut]=d
    if grain:
        radius=(2+size)/pitch
        if radius>.25:noise=gaussian_filter(noise,(radius,radius,0),mode='reflect')
        np.maximum(0,out+grain*noise,out=out)
    for i in range(0,height,stripe):
        cut=slice(i,i+stripe)
        out[cut]=encode(positive(out[cut]*gain))
    return base+(out-base)*mix
