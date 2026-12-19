import os,tempfile,subprocess,sys,json
from pathlib import Path
import numpy as np
from PIL import Image
os.environ['QT_QPA_PLATFORM']='offscreen'
with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    os.environ['LUMEN_PROFILE_DIR']=str(root/'stocks')
    from PyQt5.QtWidgets import QApplication,QFileDialog
    import main,stocks,engine,profile_dialog,lutio,userstocks,grain_meter,patches,fit_profile
    app=QApplication([])
    desk=main.Desk()
    errors=[];desk.warn=errors.append
    rng=np.random.default_rng(120)
    pic=Image.fromarray(rng.integers(0,256,(100,320,3),dtype='uint8'))
    pic.save(root/'in.png')
    desk.load(str(root/'in.png'))
    profile_dialog.choose=lambda parent: ('Delta100_study.cube','Delta 100 study',100,'mono',.7,'Published curve study')
    desk.add_profile()
    assert not errors,errors
    assert stocks.ids[desk.p['Stock']].startswith('USER_') and not desk.mode.isEnabled() and desk.p['Physical']==1
    p=desk.p.copy()
    a=engine.render(pic,p)
    assert np.ptp(np.asarray(a),axis=-1).max()==0
    assert a.tobytes()!=engine.render(pic,p|dict(Gauge=3)).tobytes()
    project=root/'demo.lumen'
    QFileDialog.getSaveFileName=lambda *args:(str(project),'')
    desk.save()
    record=json.loads(project.read_text())
    key=record['stock_id'];assert key.startswith('USER_')
    record['settings']['Stock']=3
    project.write_text(json.dumps(record))
    desk.load(str(project))
    assert desk.p==p
    subprocess.run([sys.executable,'batch.py','-o',str(root/'out'),'--project',str(project),str(root/'in.png')],check=True)
    assert Image.open(root/'out/in_lumen.png').tobytes()==a.tobytes()
    desk.close()
    bad=root/'bad.cube';bad.write_text('LUT_3D_SIZE 3\nnan 0 1')
    try:lutio.load(bad)
    except ValueError:pass
    else:raise AssertionError()
    identity=(np.indices((4,4,4))[::-1].transpose(1,2,3,0)*85).astype('uint8')
    for ext in ['png','tif']:
        path=root/('hald.'+ext);Image.fromarray(identity.reshape(8,8,3)).save(path)
        np.testing.assert_allclose(lutio.load(path),identity/255,atol=1e-6)
    (root/'stocks'/(key+'.rgb')).write_bytes(b'x')
    try:userstocks.read(key)
    except ValueError:pass
    else:raise AssertionError()
    for n in ['train','test']:
        grid=rng.integers(10,240,(4,6,3),dtype='uint8')
        for k,v in [('src',grid),('dst',(grid*.85+15).astype('uint8'))]:
            Image.fromarray(v).resize((180,120),Image.Resampling.NEAREST).save(root/(n+k+'.png'))
    pairs=lambda n:[(root/(n+'src.png'),root/(n+'dst.png'))]
    assert patches.extract(root/'chart.csv',pairs('train'),pairs('test'))==48
    report=fit_profile.fit_file(root/'chart.csv',root/'chart.cube')
    assert report['fitted']['mean']<report['baseline']['mean']
    for k in [1,2]:
        Image.fromarray(rng.normal(120,k*3,(192,192,3)).astype('uint8')).save(root/f'{k}.png')
    stats=grain_meter.compare(root/'1.png',root/'2.png')
    assert 1.9<stats['simulated_vs_reference']['G']['rms_ratio']<2.1
    print('PASS custom profile, persistent ID, Delta study, gauge, integrity, Hald, chart fitting, grain statistics')
