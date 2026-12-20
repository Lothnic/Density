"""Versioned profile files: round trips, checksums, status rules, .lstock import/export and the menu badge."""
import os,json,hashlib,tempfile
from pathlib import Path
tmp=Path(tempfile.mkdtemp())
os.environ['LUMEN_PROFILE_DIR']=str(tmp/'a')
os.environ['QT_QPA_PLATFORM']='offscreen'
import numpy as np
import formats,userstocks

def fails(f):
    try:f()
    except ValueError:return True
    return False

# Every kind round-trips with version, origin, status, reference and checksum.
for kind in formats.KINDS:
    c={'name':'x','edge':2,'table':''} if kind=='.lstock' else {'settings':{'Grain':32,'Size':4.5}}
    p=tmp/('t'+kind)
    doc=formats.save(p,c,origin='Test bench',version='2.1',status='Calibrated',reference='measurement')
    assert formats.load(p)==doc and doc['format_version']==formats.FORMAT_VERSION and doc['format']==kind
    assert doc['sha256']==hashlib.sha256(json.dumps(c,sort_keys=True,separators=(',',':')).encode()).hexdigest()
    bad=dict(doc,content=dict(c,extra=1))
    assert fails(lambda:formats.validate(bad))
assert fails(lambda:formats.validate(formats.load(tmp/'t.lgrain'),'.lprint'))
assert fails(lambda:formats.validate(dict(formats.load(tmp/'t.lgrain'),format_version=99)))
assert fails(lambda:formats.make('.lgrain',{'settings':{}},status='Verified'))  # needs a reference
assert fails(lambda:formats.make('.lgrain',{'settings':{}},status='Great'))
assert fails(lambda:formats.make('.lrecipe',{'settings':{}}))  # recipes.py owns .lrecipe
assert fails(lambda:formats.make('.lgrain',{'settings':{'Grain':'a'}}))
assert formats.status({})=='Experimental'

# Existing user profiles keep their key: default status adds nothing to the metadata.
m=userstocks.meta('Old',200,'negative',1,'User import',2)
assert set(m)=={'name','iso','kind','grain','source','edge'}
raw=np.random.default_rng(1).random((2,2,2,3)).astype('<f4').tobytes()
assert userstocks.digest(m,raw)=='USER_'+hashlib.sha256(json.dumps(m,sort_keys=True).encode()+raw).hexdigest()

# Install from .cube, export .lstock, reinstall elsewhere: identical key and table.
cube=tmp/'look.cube'
cube.write_text('LUT_3D_SIZE 2\n'+''.join(f'{r*.9:.6f} {g*.8:.6f} {b:.6f}\n' for b in (0,1) for g in (0,1) for r in (0,1)))
key,info=userstocks.install(cube,'Look',400,'negative',1.2,'Test',{})
assert info['status']=='Experimental'
doc=userstocks.export(key,tmp/'look.lstock',origin='Test bench')
assert doc['status']=='Experimental' and doc['content']['name']=='Look'
os.environ['LUMEN_PROFILE_DIR']=str(tmp/'b')
key2,_=userstocks.install(tmp/'look.lstock','Look',400,'negative',1.2,'Test',{})
assert key2==key and np.array_equal(userstocks.read(key2)[1],userstocks.read(key)[1])

# A calibrated .lstock keeps its status and gets its own key; tampering is refused.
d=json.loads((tmp/'look.lstock').read_text())
formats.save(tmp/'cal.lstock',d['content'],status='Calibrated',reference='measurement')
key3,info3=userstocks.install(tmp/'cal.lstock','Look cal',400,'negative',1.2,'Test',{})
assert key3!=key and info3['status']=='Calibrated' and info3['reference']=='measurement'
assert userstocks.read(key3)[0]['status']=='Calibrated'
assert userstocks.export(key3,tmp/'cal2.lstock')['status']=='Calibrated'
d['content']['iso']=800
(tmp/'bad.lstock').write_text(json.dumps(d))
assert fails(lambda:userstocks.install(tmp/'bad.lstock','Bad',400,'negative',1,'Test',{}))

# The stock menu shows the status after the name; item text stays the plain name.
from PyQt5.QtWidgets import QApplication,QComboBox,QStyleOptionViewItem
import stocks,profile_dialog
app=QApplication([])
assert key3 in stocks.profiles
combo=QComboBox();gold=stocks.label(stocks.profiles['GOLD_200'])
combo.addItems(['Clean',stocks.label(stocks.profiles[key3]),gold])
combo.insertSeparator(1)
dl=profile_dialog.StatusDelegate(combo);combo.view().setItemDelegate(dl)
texts=[]
for i in range(combo.count()):
    o=QStyleOptionViewItem();dl.initStyleOption(o,combo.model().index(i,0));texts.append(o.text)
assert texts==['Clean','','Custom · Look cal   ·   Calibrated',gold+'   ·   Experimental'],texts
assert combo.itemText(2)=='Custom · Look cal'
dl.sizeHint(QStyleOptionViewItem(),combo.model().index(1,0))  # base separator delegate must still be alive
dlg=profile_dialog.ProfileDialog(None,tmp/'cal.lstock')
assert dlg.values()[1:]==('Look',400,'negative',1.2,'Test')
print('PASS 3 versioned formats, checksums, status rules, .lstock import/export, legacy keys and menu status')
