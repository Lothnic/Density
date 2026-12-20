"""Versioned JSON profile files: .lstock, .lgrain and .lprint (.lrecipe belongs to recipes.py).

Every file is one record: format, format_version, origin, version, status,
reference, sha256 and content. The checksum covers the canonical JSON of content.
"""
from pathlib import Path
import hashlib,json,os

FORMAT_VERSION=1
KINDS=('.lstock','.lgrain','.lprint')
STATUSES=('Experimental','Calibrated','Reference-matched','Verified')
REFERENCES=('none','datasheet','measurement','reference-image')
MAX_BYTES=8*1024*1024

def checksum(content):
    return hashlib.sha256(json.dumps(content,sort_keys=True,separators=(',',':')).encode()).hexdigest()

def text(v,limit):
    return isinstance(v,str) and v.strip()!='' and len(v)<=limit and v.isprintable()

def validate(doc,kind=None):
    """Return doc unchanged or raise ValueError. kind is the file suffix, such as '.lstock'."""
    if not isinstance(doc,dict):raise ValueError('Profile file must hold a JSON object')
    if doc.get('format') not in KINDS or (kind and doc['format']!=kind):raise ValueError('Wrong profile format')
    v=doc.get('format_version')
    if type(v)!=int or not 1<=v<=FORMAT_VERSION:raise ValueError('Unsupported profile format version')
    if not text(doc.get('origin'),120) or not text(doc.get('version'),32):raise ValueError('Invalid origin or version')
    if doc.get('status') not in STATUSES or doc.get('reference') not in REFERENCES:raise ValueError('Invalid status or reference type')
    if doc['status']!='Experimental' and doc['reference']=='none':raise ValueError(doc['status']+' needs a reference type')
    c=doc.get('content')
    if not isinstance(c,dict):raise ValueError('Missing content')
    if doc['format']!='.lstock':
        s=c.get('settings')
        if not isinstance(s,dict) or not all(isinstance(k,str) and type(x) in (int,float) for k,x in s.items()):
            raise ValueError('Content needs a settings object of numbers')
    if doc.get('sha256')!=checksum(c):raise ValueError('Profile file failed its checksum')
    return doc

def make(kind,content,origin='Lumen Desk',version='1',status='Experimental',reference='none'):
    return validate(dict(format=kind,format_version=FORMAT_VERSION,origin=origin,version=version,
                         status=status,reference=reference,sha256=checksum(content),content=content),kind)

def load(path):
    path=Path(path)
    if path.stat().st_size>MAX_BYTES:raise ValueError('Profile file is too large')
    return validate(json.loads(path.read_text(encoding='utf-8')),path.suffix.lower())

def save(path,content,**info):
    """Write a record for path's suffix. Returns the record."""
    path=Path(path)
    doc=make(path.suffix.lower(),content,**info)
    tmp=path.with_name(path.name+'.part')
    tmp.write_text(json.dumps(doc,indent=1),encoding='utf-8')
    os.replace(tmp,path)
    return doc

def status(record):
    return record.get('status','Experimental')
