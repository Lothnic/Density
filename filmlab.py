"""Film Lab module controls: per-panel bypass, reset and precise numeric entry."""
import lab

NAMES=['Stock','Expired','Diffuse','Prints','Light','Color','Texture','Optics']
initial={'Bypass '+n:0 for n in NAMES}
limits={k:(0,1) for k in initial}
# Display units per slider tick where the panel shows something other than the raw tick.
UNITS={'Leak spread':.05,'Burn reach':.05,'Burn warmth':.05,'Leak warmth':.05,'Grain ISO':50,'Exposure':.1,'RAW exposure':.1,'Push':.25}

def modules():
    from engine import controls as c
    keys=lambda *groups:[k for g in groups for k,_,_ in c[g]]
    # ponytail: Input/Output space and RAW stay outside every module; they describe the source, not the look.
    return {'Stock':['Renderer','Stock','Camera','Tube EV','Traps','Beam','Fatigue','Illuminant','Dev time','Dev temp','Discrete sites']+keys('Stock','Develop'),
            'Expired':['Years','Storage','Character','Texture','Mottle','Edge Fog','Lab correction','Roll'],
            'Diffuse':['Filter','Strength','Filter warmth'],
            'Prints':['Output','Paper','Print exposure','Print contrast','Grade','Paper warmth','Shadow toner','Shadows tone',
                      'Highlight toner','Highlights tone','White point','Black point','Sharpen'],
            'Light':keys('Light','Curves'),'Color':keys('Colour','HSL'),
            'Texture':['Physical','Gauge']+keys('Emulsion','Motion','Frames'),'Optics':keys('Optics','Halo','Stray')}

def bypassed(p):
    return {k for n,keys in modules().items() if p.get('Bypass '+n) for k in keys}

def effective(p):
    """Grade as rendered: each bypassed module takes its defaults, bypass flags cleared."""
    if not any(p.get(k) for k in initial):return p
    from engine import defaults
    return p|{k:defaults[k] for k in bypassed(p)}|initial

def reset(d,name):
    from engine import defaults
    d.remember();d.p.update({k:defaults[k] for k in modules()[name]});d.p['Bypass '+name]=0;d.sync()

def parse(k,text):
    """Typed display value -> slider tick, clamped to the control's range."""
    from engine import limits as lim
    t=text.strip().lower().rstrip('%×x').strip()
    if k=='Grain ISO' and t=='auto':return 0
    unit=lab.ticks[k][3] if k in lab.ticks else UNITS.get(k,1)
    lo,hi=lim[k]
    v=(float(t)-1)*100 if k=='Frame border' else float(t)/unit
    return max(lo,min(hi,round(v)))

def header(d,layout,name):
    from PyQt5.QtWidgets import QHBoxLayout,QCheckBox,QPushButton
    h=QHBoxLayout();layout.addLayout(h)
    b=QCheckBox('Bypass');b.setToolTip(f'Render {name} at its defaults. Settings are kept.');h.addWidget(b);h.addStretch()
    b.clicked.connect(lambda v:d.choice('Bypass '+name,int(v)))
    r=QPushButton('Reset');r.setToolTip(f'Return {name} to its defaults');h.addWidget(r)
    r.clicked.connect(lambda:reset(d,name))
    if not hasattr(d,'bypass'):d.bypass={}
    d.bypass[name]=b

def entry(d,k,num):
    """Commit a typed value from a slider's value field through the undo stack."""
    try:v=parse(k,num.text())
    except ValueError:v=d.p[k]
    if v!=d.p[k]:d.remember();d.p[k]=v
    d.sync()

def refresh(d):
    for n,b in getattr(d,'bypass',{}).items():b.setChecked(bool(d.p['Bypass '+n]))
