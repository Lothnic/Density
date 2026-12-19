"""Input and output colour spaces. The grade itself always runs in sRGB display RGB.

The OpenColorIO config is built here in code. The reference space is linear light with
Rec.709/sRGB primaries and a D65 white. Default settings (sRGB in, sRGB out) never touch
OCIO, so existing edits render exactly as before."""
import io,struct
from functools import cache
import numpy as np
from PIL import Image,ImageCms

# name: (xy primaries R,G,B, xy white, transfer). Transfer is 'srgb', 'linear' or a pure gamma.
SPACES={
'sRGB':(((.64,.33),(.3,.6),(.15,.06)),(.3127,.329),'srgb'),
'Rec.709':(((.64,.33),(.3,.6),(.15,.06)),(.3127,.329),2.4),
'Display P3':(((.68,.32),(.265,.69),(.15,.06)),(.3127,.329),'srgb'),
'Adobe RGB':(((.64,.33),(.21,.71),(.15,.06)),(.3127,.329),563/256),
'Linear':(((.64,.33),(.3,.6),(.15,.06)),(.3127,.329),'linear'),
'ACEScg':(((.713,.293),(.165,.83),(.128,.044)),(.32168,.33767),'linear')}
INPUTS=list(SPACES)
OUTPUTS=INPUTS[:4]
other={'Input space':len(INPUTS)-1,'Output space':len(OUTPUTS)-1}
initial={'Input space':0,'Output space':0}
# ffmpeg -color_primaries/-color_trc names. ffmpeg has no Adobe RGB primaries tag.
VIDEO={'sRGB':('bt709','iec61966-2-1'),'Rec.709':('bt709','bt709'),
       'Display P3':('smpte432','iec61966-2-1'),'Adobe RGB':(None,'bt470m')}
BRADFORD=np.array([[.8951,.2664,-.1614],[-.7502,1.7135,.0367],[.0389,-.0685,1.0296]])
D50=np.array([.9642,1,.8249])

def _xyz(xy):
    x,y=xy;return np.array([x/y,1,(1-x-y)/y])

def _adapt(src,dst):
    """Bradford matrix from XYZ white src to XYZ white dst."""
    return np.linalg.inv(BRADFORD)@np.diag((BRADFORD@dst)/(BRADFORD@src))@BRADFORD

def to_xyz(name,white=None):
    """Linear RGB to XYZ, adapted to `white` (XYZ) when given."""
    prim,w,_=SPACES[name]
    m=np.array([_xyz(p) for p in prim]).T
    m=m*np.linalg.solve(m,_xyz(w))
    return m if white is None else _adapt(_xyz(w),white)@m

@cache
def _config():
    import PyOpenColorIO as ocio
    cfg=ocio.Config.CreateRaw()
    to_ref=lambda name:np.linalg.inv(to_xyz('Linear'))@to_xyz(name,_xyz(SPACES['Linear'][1]))
    for name,(_,_,trc) in SPACES.items():
        steps=[]
        if trc=='srgb':
            steps.append(ocio.ExponentWithLinearTransform(gamma=[2.4]*3+[1],offset=[.055]*3+[0]))
        elif trc!='linear':
            steps.append(ocio.ExponentTransform(value=[trc]*3+[1]))
        m=np.eye(4);m[:3,:3]=to_ref(name)
        steps.append(ocio.MatrixTransform(m.ravel().tolist()))
        cs=ocio.ColorSpace(name=name)
        cs.setTransform(ocio.GroupTransform(steps),ocio.COLORSPACE_DIR_TO_REFERENCE)
        cfg.addColorSpace(cs)
    cfg.setRole(ocio.ROLE_SCENE_LINEAR,'Linear')
    return cfg

def convert(x,src,dst):
    """Float RGB (h,w,3) from one named space to another, clipped to 0..1."""
    x=np.ascontiguousarray(x,dtype=np.float32)
    if src!=dst:_config().getProcessor(src,dst).getDefaultCPUProcessor().applyRGB(x)
    return x.clip(0,1)

def _convert8(im,src,dst):
    if src==dst:return im
    x=convert(np.asarray(im,dtype=np.float32)/255,src,dst)
    return Image.fromarray((x*255+.5).astype('uint8'))

def to_working(im,p):
    """Source pixels in the chosen input space to sRGB for the grade."""
    return _convert8(im,INPUTS[p.get('Input space',0)],'sRGB')

def to_output(im,p):
    """Graded sRGB to the chosen output space."""
    return _convert8(im,'sRGB',OUTPUTS[p.get('Output space',0)])

def describe(p):
    return f"{INPUTS[p.get('Input space',0)]}  →  {OUTPUTS[p.get('Output space',0)]}"

def _s15(v):return struct.pack('>i',round(v*65536))

def _tag(sig,data):return sig+bytes(4)+data

def _mluc(text):
    s=text.encode('utf-16-be')
    return _tag(b'mluc',struct.pack('>II2s2sII',1,12,b'en',b'US',len(s),28)+s)

@cache
def icc(name):
    """ICC profile bytes for an output space. sRGB comes from ImageCms itself."""
    if name=='sRGB':return ImageCms.ImageCmsProfile(ImageCms.createProfile('sRGB')).tobytes()
    _,w,trc=SPACES[name]
    # ponytail: LittleCMS can build any matrix/TRC profile, but Pillow only exposes sRGB.
    # This writes the same ICC v4 matrix/TRC layout by hand.
    m=to_xyz(name,D50)
    curve=_tag(b'para',struct.pack('>HH',3,0)+b''.join(map(_s15,(2.4,1/1.055,.055/1.055,1/12.92,.04045)))) \
        if trc=='srgb' else _tag(b'para',struct.pack('>HH',0,0)+_s15(trc))
    xyz=lambda v:_tag(b'XYZ ',b''.join(map(_s15,v)))
    tags=[(b'desc',_mluc(name)),(b'cprt',_mluc('No copyright, use freely')),(b'wtpt',xyz(D50)),
          (b'chad',_tag(b'sf32',b''.join(map(_s15,_adapt(_xyz(w),D50).ravel())))),
          (b'rXYZ',xyz(m[:,0])),(b'gXYZ',xyz(m[:,1])),(b'bXYZ',xyz(m[:,2])),
          (b'rTRC',curve),(b'gTRC',curve),(b'bTRC',curve)]
    table,body,seen=b'',b'',{}
    start=128+4+12*len(tags)
    for sig,data in tags:
        if data not in seen:
            seen[data]=start+len(body);body+=data+bytes(-len(data)%4)
        table+=sig+struct.pack('>II',seen[data],len(data))
    size=start+len(body)
    head=struct.pack('>I4sI4s4s4s12s4s4sI4s4sQI',size,b'',0x04300000,b'mntr',b'RGB ',b'XYZ ',bytes(12),
                     b'acsp',b'',0,b'',b'',0,0)+b''.join(map(_s15,D50))+bytes(4+16+28)
    return head+struct.pack('>I',len(tags))+table+body

def save(im,path,p,**kw):
    """Write a still in the output space with its ICC profile embedded."""
    space=OUTPUTS[p.get('Output space',0)]
    to_output(im,p).save(path,icc_profile=icc(space),**kw)

def video_filter(p):
    """FFmpeg filter suffix that tags frames. The matrix stays the BT.601 conversion Lumen has
    always used, so YUV output is unchanged. Encoder -color_* options are ignored by FFmpeg 8."""
    prim,trc=VIDEO[OUTPUTS[p.get('Output space',0)]]
    return (f',scale=out_color_matrix=bt601:out_range=tv,setparams='
            +(f'color_primaries={prim}:' if prim else '')+f'color_trc={trc}:colorspace=smpte170m:range=tv')
