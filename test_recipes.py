"""Recipes: starter files, module semantics, preservation, missing stock, undo, browser and batch --recipe."""
import os,json,tempfile
os.environ['QT_QPA_PLATFORM']='offscreen'
from pathlib import Path
with tempfile.TemporaryDirectory() as folder:
    os.environ['LUMEN_RECIPE_DIR']=folder
    import numpy as np
    from PIL import Image
    from PyQt5.QtWidgets import QApplication,QInputDialog
    import recipes,stocks,recipe_dialog
    from engine import defaults,render
    from test_batch import invoke
    app=QApplication([])

    starters={r['name']:r for r in recipes.available()}
    assert set(starters)=={'Golden Summer','Tokyo After Midnight','Himalayan Documentary'}
    for r in starters.values():
        assert not recipes.missing(r),r
        assert json.loads(Path(r['path']).read_text())['format_version']==1
    gs=recipes.apply(defaults,starters['Golden Summer'])
    assert gs['Exposure']>0 and gs['Warmth']>0 and stocks.ids[gs['Stock']]=='GOLD_200'
    assert recipes.apply(defaults,starters['Himalayan Documentary'])['Gauge']==2
    tk=recipes.apply(defaults,starters['Tokyo After Midnight'])
    assert tk['Curve Red 64']<0<tk['Curve Blue 64'] and tk['Halation']>=50

    # A listed module owns its keys; unlisted modules stay; preserve keeps exposure and white balance.
    base=defaults|dict(Exposure=-7,Warmth=-15,Tint=9,Midtones=30,Years=12)
    out=recipes.apply(base,starters['Golden Summer'])
    assert out['Midtones']==0 and out['Years']==12 and out['Exposure']==4
    kept=recipes.apply(base,starters['Golden Summer'],preserve=True)
    assert (kept['Exposure'],kept['Warmth'],kept['Tint'])==(-7,-15,9) and kept['Grain']==22
    assert recipes.apply(defaults,dict(name='x',modules={}))==defaults

    # Tolerant reader: missing format_version and extra fields; newer versions are refused.
    loose=Path(folder)/'loose.lrecipe'
    loose.write_text(json.dumps(dict(modules={'Light':{'Exposure':3,'Future knob':1}},author='me')))
    r=recipes.read(loose);assert r['name']=='loose'
    assert recipes.missing(r)==['Unsupported setting Future knob'] and recipes.apply(defaults,r)['Exposure']==3
    loose.write_text(json.dumps(dict(format_version=99,modules={})))
    try:recipes.read(loose);raise AssertionError
    except ValueError:pass
    loose.unlink()
    gone=dict(name='gone',modules={'Stock':{'Stock':'USER_'+'0'*64}})
    assert recipes.missing(gone)[0].startswith('Missing film stock')
    try:recipes.apply(defaults,gone);raise AssertionError
    except ValueError:pass
    for bad in [{'Light':{'Exposure':99}},{'Light':{'Exposure':True}}]:
        try:recipes.apply(defaults,dict(name='bad',modules=bad));raise AssertionError
        except ValueError:pass

    # Capture/save round trip with selected modules; physical renderer drops on a non-Gold stock.
    p=defaults|dict(Exposure=5,Grain=40,Years=3)
    saved=recipes.save(recipes.capture(p,'My look',['Light','Texture']))
    mine=recipes.find('my look')
    assert set(mine['modules'])=={'Light','Texture'} and recipes.apply(defaults,mine)==defaults|dict(Exposure=5,Grain=40)
    assert recipes.apply(defaults|dict(Renderer=1,Stock=stocks.ids.index('GOLD_200')),
                         dict(name='n',modules={'Stock':{'Stock':''}}))['Renderer']==0

    # Browser applies through the desk undo stack and previews each recipe.
    from main import Desk
    w=Desk();before=w.p.copy()
    b=recipe_dialog.RecipeBrowser(w)
    assert b.list.count()==4 and all(not b.list.item(i).icon().isNull() for i in range(4))
    b.list.setCurrentRow([b.list.item(i).data(0x0100)['name'] for i in range(4)].index('Golden Summer'))
    b.apply()
    assert w.p==gs and w.history[-1][0]==before
    w.undo(False);assert w.p==before
    QInputDialog.getText=lambda *a:('Saved twice',True)
    b.save();assert b.list.count()==5 and recipes.find('Saved twice')
    b.close();w.close()

    # batch.py --recipe renders the same pixels as the engine.
    root=Path(folder)
    photo=root/'p.png'
    im=Image.fromarray(np.random.default_rng(4).integers(0,256,(40,64,3),dtype='uint8'));im.save(photo)
    paths,_=invoke('-o',root/'out','--recipe','Golden Summer','--seed',7,photo)
    with Image.open(paths[0]) as res:assert res.tobytes()==render(im,gs|dict(Seed=7)).tobytes()
    paths,_=invoke('-o',root/'out2','--recipe',saved,'--preset','Blue hour 800','--keep-exposure-wb',photo)
    assert len(paths)==1
    assert 'recipe: Golden Summer' in invoke('--list-presets')[0]
    invoke('-o',root/'bad','--recipe','No such recipe',photo,status=2)
print('PASS recipes: starters, module ownership, preserve exposure/WB, tolerant reader, missing stock, save, browser undo, batch --recipe')
