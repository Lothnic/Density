"""Procedural camera gates and paper frames. All measurements scale with the short side."""
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageOps, ImageChops

styles=['Off','Film gate','35 mm · sprockets','Super 8','Instant paper']
# ui label, lower and upper settings, applicable modes
_specs={
    'Frame border':('Border',-70,60,'1234'),
    'Frame corners':('Corners',0,50,'1234'),
    'Gate softness':('Softness',0,100,'123'),
    'Gate roughness':('Rough edge',0,100,'123'),
    'Gate glow':('Edge glow',0,100,'123'),
    'Hole glow':('Hole glow',0,100,'23'),
    'Hole warmth':('Glow warmth',0,100,'23'),
    'Gate flicker':('Hole flicker',0,100,'3'),
    'Gate leaks':('Edge leaks',0,100,'3'),
    'Instant texture':('Paper texture',0,100,'4'),
    'Instant sheen':('Reflection',0,100,'4'),
    'Instant chemistry':('Chemistry',0,100,'4'),
    'Instant scratches':('Scratches',0,100,'4'),
    'Instant margin':('Margin',0,20,'4'),
}
controls=[('Frame style',0,4)]+[(k,v[1],v[2]) for k,v in _specs.items()]


def build(d,l,slider,box):
    from PyQt5.QtWidgets import QWidget,QVBoxLayout,QLabel
    box(l,'Frame style',styles)
    d.frameRows={}
    for key,(title,_,_,_) in _specs.items():
        widget=QWidget()
        l.addWidget(widget)
        row=QVBoxLayout(widget)
        row.setContentsMargins(0,0,0,0)
        slider(row,key,title)
        d.frameRows[key]=widget
    d.frameHint=QLabel('Framing crops around the center. Export dimensions stay the same.')
    d.frameHint.setObjectName('info')
    d.frameHint.setWordWrap(True)
    l.addWidget(d.frameHint)


def refresh(d):
    style=d.p['Frame style']
    for key,row in d.frameRows.items():
        row.setVisible(str(style) in _specs[key][3])
    d.frameHint.setVisible(bool(style))
    d.sl['Frame border'][1].setText(f"{1+d.p['Frame border']/100:.2f}×")


def _layer(im,color,mask):
    im.paste(color,(0,0,*im.size),mask)


def _blur(mask,sigma):
    return mask.filter(ImageFilter.GaussianBlur(max(.35,sigma)))


def _rough(mask,s,rng,amount):
    # Move the four edges independently along scanlines, leaving the middle intact.
    a=np.array(mask)
    for edges in [a,a.T]:
        n,m=edges.shape
        shifts=rng.normal(0,max(.75,s*.0028)*amount,(n,2)).round().astype(int)
        for k in [0,1]:
            edge=edges[:,k*(m//2):(m//2 if k==0 else m)]
            for offset in np.unique(shifts[:,k]):
                if offset==0: continue
                rows=shifts[:,k]==offset
                idx=np.clip(np.arange(edge.shape[1])-offset,0,edge.shape[1]-1)
                edge[rows]=edge[rows][:,idx]
    return Image.fromarray(a)


def _holes(size,style,rim):
    w,h=size
    mask=Image.new('L',size)
    pen=ImageDraw.Draw(mask)
    if style==3:
        cx,cy=rim*.46,h*.5
        dx,dy=rim*.30,rim*.41
        pen.rounded_rectangle((cx-dx,cy-dy,cx+dx,cy+dy),radius=rim*.1,fill=255)
    else:
        # Rotate the whole strip for portrait compositions.
        major,minor=max(size),min(size)
        count=min(160,max(4,round(major/(minor*.194))))
        pitch=major/count
        dx,dy=min(pitch*.205,rim*.36),rim*.24
        for i in range(count):
            x=(i+.5)*pitch
            for y in (rim*.43,minor-1-rim*.43):
                coords=(x-dx,y-dy,x+dx,y+dy) if w>=h else (y-dy,x-dx,y+dy,x+dx)
                pen.rounded_rectangle(coords,radius=min(dx,dy)*.31,fill=255)
    return _blur(mask,min(size)*.00065)


def _perforations(out,style,rim,p,frame,seed):
    s=min(out.size)
    holes=_holes(out.size,style,rim)
    warmth=p.get('Hole warmth',0)/100
    glow=p.get('Hole glow',0)/100
    flash=0.
    if style==3:
        rng=np.random.default_rng([seed,frame,581])
        flash=rng.uniform(-.32,.32)*p.get('Gate flicker',0)/100
    lit=np.array([248,240-63*warmth,223-121*warmth])
    lit=tuple(np.clip(lit*(.94+flash),0,255).astype(int).tolist())
    if glow:
        outer=_blur(holes,.32*rim)
        _layer(out,(255,round(192-78*warmth),84),outer.point(lambda v:min(255,v*glow*2.4)))
    _layer(out,(135,80,48),_blur(holes,max(.65,s*.0023)))
    _layer(out,lit,holes)
    leak=p.get('Gate leaks',0)/100
    if style==3 and leak:
        bleed=_blur(holes,.82*rim)
        _layer(out,(255,103,35),bleed.point(lambda v:min(240,v*leak*4)))


def _paper(out,gate,rng,p,s):
    w,h=out.size
    # A small repeating fibre sample stays stable between frames.
    strength=.8+.063*p.get('Instant texture',0)
    noise=rng.normal(0,strength,(384,384)).astype('f')
    noise+=np.roll(noise,1,axis=1)*.4
    paper=Image.fromarray(np.clip(noise[...,None]+[242,238,227],0,255).astype('uint8'))
    for y in range(0,h,384):
        for x in range(0,w,384):out.paste(paper,(x,y))
    # A shallow pressed seam around the emulsion.
    edge=_blur(gate,.004*s)
    _layer(out,(161,149,125),edge)


def _finish_paper(out,gate,rng,p,s):
    w,h=out.size
    chem=p.get('Instant chemistry',0)*.01
    if chem:
        bleed=ImageChops.subtract(gate,_blur(gate,s*.05))
        stains=Image.fromarray(rng.integers(60,255,(12,16),dtype='uint8')).resize((w,h),Image.Resampling.BICUBIC)
        mask=ImageChops.multiply(stains,bleed)
        _layer(out,(251,195,120),mask.point(lambda v:min(225,v*chem*1.9)))
    sheen=p.get('Instant sheen',0)*.01
    if sheen:
        x=np.linspace(0,1,384,dtype='f')
        t=x[None,:]+.58*x[:,None]
        gloss=65*np.exp(-((t-.49)/.17)**2)+28*np.exp(-((t-.76)/.035)**2)
        mask=Image.fromarray((gloss*sheen).astype('uint8')).resize((w,h),Image.Resampling.BILINEAR)
        _layer(out,(255,255,250),ImageChops.multiply(gate,mask))
    scratch=p.get('Instant scratches',0)
    if scratch:
        lines=Image.new('L',(w,h))
        pen=ImageDraw.Draw(lines)
        for i in range(1+scratch//3):
            x,y=rng.uniform(0,w),rng.uniform(0,h)
            pen.line((x,y,x+rng.normal(0,s*.022),y+rng.uniform(.01,.15)*s),
                     fill=int(rng.integers(18,80)),width=max(1,round(s*.00062)))
        _layer(out,(255,248,230),ImageChops.multiply(gate,lines))
    margin=p.get('Instant margin',0)*.01
    if margin:
        # Leave the long paper lip intact. Shrink the entire print uniformly.
        scale=1-2*margin
        paper=out.resize((max(1,round(w*scale)),max(1,round(h*scale))),Image.Resampling.LANCZOS)
        out=Image.new('RGB',(w,h),(30,30,29))
        out.paste(paper,((w-paper.width)//2,(h-paper.height)//2))
    return out


def apply(im,p,frame=0):
    style=p.get('Frame style',0)
    w,h=im.size
    s=min(w,h)
    if not style or s<8:return im
    seed=int(p.get('Seed',0))
    rng=np.random.default_rng([seed,style,353])
    border=1+p.get('Frame border',0)/100
    if style==1: margins=(.035,)*4
    elif style==2:
        margins=(.026,.118,.026,.118) if w>=h else (.118,.026,.118,.026)
    elif style==3:margins=(.148,.045,.032,.045)
    else:margins=(.06,.06,.06,.182)
    left,top,right,bottom=[max(1,round(s*border*k)) for k in margins]
    box=(left,top,w-right-1,h-bottom-1)
    corners=[0,.036,.018,.054,.006][style]+p.get('Frame corners',0)/100
    radius=min(s*corners,.5*min(w-left-right,h-top-bottom))
    gate=Image.new('L',(w,h))
    ImageDraw.Draw(gate).rounded_rectangle(box,radius=radius,fill=255)
    if style!=4 and p.get('Gate roughness',0):
        gate=_rough(gate,s,rng,p['Gate roughness']/100)
    soft=.0006+(p.get('Gate softness',0)*.00015 if style!=4 else 0)
    gate=_blur(gate,soft*s)
    out=Image.new('RGB',(w,h),[(0,0,0),(10,10,10),(28,17,13),(20,13,11),(242,238,227)][style])
    if style==4:_paper(out,gate,rng,p,s)
    # Crop without stretching. Extend the image a little underneath feathered edges.
    width,height=w-left-right,h-top-bottom
    pad=max(2,round(.056*s))
    opening=ImageOps.fit(im,(width,height),method=Image.Resampling.LANCZOS)
    ext=np.pad(np.asarray(opening),((pad,pad),(pad,pad),(0,0)),mode='edge')
    region=(left-pad,top-pad,w-right+pad,h-bottom+pad)
    out.paste(Image.fromarray(ext),region,gate.crop(region))
    if style==4:return _finish_paper(out,gate,rng,p,s)
    glow=p.get('Gate glow',0)*.01
    if glow:
        fringe=ImageChops.difference(gate,_blur(gate,s*.021))
        _layer(out,(255,111,43),fringe.point(lambda v:min(255,v*glow*1.6)))
    if style in (2,3):_perforations(out,style,max(left,top),p,frame,seed)
    return out
