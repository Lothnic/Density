"""Camera RAW: a synthetic DNG through rawpy, RAW grade keys, cache, UI visibility, batch."""
import os,sys,json,struct,tempfile
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
from unittest import mock
import numpy as np
import rawdev,media,batch
from engine import render,defaults

def dng(path,w=64,h=48,orientation=1):
    """Minimal uncompressed RGGB DNG. Camera RGB is linear sRGB; as-shot neutral 0.5,1,0.8."""
    neutral=np.array([.5,1,.8])
    scene=np.full((h,w,3),.18);scene[:,:w//2]=[.6,.1,.1]  # red left half, grey right half
    cam=scene*neutral*4000
    cfa=np.empty((h,w));cfa[0::2,0::2]=cam[0::2,0::2,0];cfa[0::2,1::2]=cam[0::2,1::2,1]
    cfa[1::2,0::2]=cam[1::2,0::2,1];cfa[1::2,1::2]=cam[1::2,1::2,2]
    data=cfa.astype('<u2').tobytes()
    xyz2srgb=[[3.2406,-1.5372,-.4986],[-.9689,1.8758,.0415],[.0557,-.204,1.057]]
    srat=lambda vals:[(round(v*10000),10000) for v in vals]
    tags={254:(4,[0]),256:(4,[w]),257:(4,[h]),258:(3,[16]),259:(3,[1]),262:(3,[32803]),274:(3,[orientation]),
          277:(3,[1]),278:(4,[h]),279:(4,[len(data)]),284:(3,[1]),33421:(3,[2,2]),33422:(1,[0,1,1,2]),
          50706:(1,[1,4,0,0]),50708:(2,b'Lumen Test\0'),50717:(4,[4000]),
          50721:(10,srat(sum(xyz2srgb,[]))),50728:(5,srat(neutral)),50778:(3,[21])}
    fmt={1:'B',3:'H',4:'I',5:'I',10:'i'}
    pack=lambda typ,vals:vals if typ==2 else struct.pack(f'<{len(vals)}{fmt[typ]}',*vals)
    tags[273]=(4,[0])
    base=8+2+12*len(tags)+4;blobs=b'';ifd=b''
    for tag,(typ,vals) in sorted(tags.items()):
        if typ in (5,10):vals=[n for pair in vals for n in pair]
        raw=pack(typ,vals);count=len(vals)//(2 if typ in (5,10) else 1)
        if len(raw)<=4:ifd+=struct.pack('<HHI',tag,typ,count)+raw.ljust(4,b'\0')
        else:ifd+=struct.pack('<HHII',tag,typ,count,base+len(blobs));blobs+=raw+b'\0'*(len(raw)%2)
    i=ifd.index(struct.pack('<HHI',273,4,1))+8
    ifd=ifd[:i]+struct.pack('<I',base+len(blobs))+ifd[i+4:]
    out=b'II*\0'+struct.pack('<IH',8,len(tags))+ifd+b'\0'*4+blobs+data
    Path(path).write_bytes(out)

with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    dng(d/'a.dng');dng(d/'r.DNG',orientation=6)
    m=media.Media(d/'a.dng');a=np.asarray(m.photo,dtype=float)
    assert m.size==(64,48) and m.duration==0
    grey=a[24,48];red=a[24,8]
    assert np.ptp(grey)<=3 and 100<grey[1]<140,grey          # camera WB: neutral, 0.18 linear ~ 118 sRGB
    assert red[0]>red[1]+80 and red[0]>red[2]+80,red
    r=media.Media(d/'r.DNG');assert r.size==(48,64)           # orientation respected
    assert render(m.photo,defaults).tobytes()==m.photo.tobytes()
    assert rawdev.apply(m.photo,defaults) is m.photo          # v1-v4 projects: unchanged
    def px(**k):return np.asarray(render(m.photo,defaults|k),dtype=float)[24,48]
    assert px(**{'RAW exposure':10})[1]>grey[1]+30
    warm=px(**{'RAW temp':60});assert warm[0]>warm[2]+20,warm
    mag=px(**{'RAW tint':60});assert mag[1]<min(mag[0],mag[2])-10,mag
    thumb=m.photo.copy();thumb.thumbnail((32,32))             # preview path keeps the RAW link
    assert thumb.info.get('raw') and render(thumb,defaults|{'RAW exposure':10}).tobytes()!=thumb.tobytes()
    # Session cache per mtime.
    hits=rawdev.develop.cache_info().hits;media.Media(d/'a.dng')
    assert rawdev.develop.cache_info().hits>hits
    miss=rawdev.develop.cache_info().misses;os.utime(d/'a.dng',ns=(1,1));media.Media(d/'a.dng')
    assert rawdev.develop.cache_info().misses==miss+1
    # Missing rawpy gives a clear error.
    rawdev.develop.cache_clear()
    with mock.patch.dict(sys.modules,{'rawpy':None}):
        try:media.Media(d/'a.dng')
        except ValueError as e:assert 'rawpy' in str(e)
        else:raise AssertionError('no error without rawpy')
    # Batch with a project carrying RAW keys.
    (d/'g.lumen').write_text(json.dumps(dict(version=4,settings={'RAW exposure':5})))
    assert batch.main(['-o',str(d/'out'),'--project',str(d/'g.lumen'),str(d/'a.dng')])in(0,None)
    assert (d/'out'/'a_lumen.png').exists()
    # Light panel shows RAW sliders only for RAW sources.
    from PIL import Image
    from main import QApplication,Desk
    app=QApplication([]);w=Desk();w.show();w.warn=lambda e:(_ for _ in ()).throw(AssertionError(e))
    Image.new('RGB',(8,8)).save(d/'p.png')
    w.load(str(d/'a.dng'));assert not w.groups['raw'].isHidden()
    w.sl['RAW exposure'][0].setValue(10);assert w.sl['RAW exposure'][1].text()=='+1.0'
    w.load(str(d/'p.png'));assert w.groups['raw'].isHidden()
    w.close()
print('PASS RAW develop with camera WB and orientation, RAW exposure/temp/tint, mtime cache, missing rawpy, batch, Light panel')
