"""Grain response controls shared by the native (pixel.inc) and Python grain paths."""
controls=[('Grain shadows',0,200),('Grain midtones',0,200),('Grain highlights',0,200),
          ('Crispness',0,100),('Dye diffusion',0,100)]
initial={'Grain shadows':100,'Grain midtones':100,'Grain highlights':100}
TONES=('Grain shadows','Grain midtones','Grain highlights')

def native(p):
    """Options tail for filmcore: tone gains, crispness, dye diffusion. Old projects get defaults."""
    return (*(p.get(k,100)/100 for k in TONES),p.get('Crispness',0)/100,p.get('Dye diffusion',0)/100)

def tone(t,p):
    """Grain gain at display luma t. Bernstein weights sum to one, so the defaults give exactly 1."""
    s,m,h=(p.get(k,100)/100-1 for k in TONES)
    return 1+s*(1-t)**2+m*2*t*(1-t)+h*t*t

def step(p):
    """Python grain cell scale: diffusion widens it, crispness tightens it."""
    return (1+p.get('Dye diffusion',0)/100)/(1+p.get('Crispness',0)/100)
