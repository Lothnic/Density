import os,sys,json,profile_dialog,engine,stocks,panel,filmcore,library,projects,keyframes,copy,colour,stills
import vcodec
import recipe_dialog
from engine import limits
from pathlib import Path
from PyQt5.QtWidgets import *
from PyQt5.QtGui import QPixmap,QKeySequence
from PyQt5.QtCore import Qt,QTimer,QThread,QThreadPool,pyqtSignal
from engine import render,controls,defaults,looks
from media import Media
import rawdev
from preview import Preview, Seek, to_qimage
import transport

class Writer(QThread):
    update=pyqtSignal(int)
    def run(self):
        self.error=''
        try:self.src.export(*self.args,encoder=self.encoder,keys=self.keys,audio=getattr(self,'audio',True),progress=self.update.emit,cancel=self.isInterruptionRequested)
        except Exception as exc:self.error=str(exc)

class Desk(QWidget):
    def __init__(self):
        super().__init__()
        self.setWindowTitle('Lumen Desk   /   Film studio')
        self.resize(1190,790)
        self.setAcceptDrops(True)
        self.src=self.raw=self.stream=self.worker=None
        self.frame=0
        self.pixmap=None
        self.preview=Preview(self,lambda im,p,f:render(im,p,f,span=max(self.src.size)))
        self.preview.ready.connect(self.display)
        self.preview.failed.connect(self.preview_error)
        self.seeking=False
        self.raw_time=0
        self.decoder=Seek(self)
        self.decoder.ready.connect(self.seek_ready)
        self.decoder.failed.connect(self.seek_failed)
        self.seek_delay=QTimer(self)
        self.seek_delay.setSingleShot(True)
        self.seek_delay.timeout.connect(self.seek)
        QApplication.instance().aboutToQuit.connect(self.shutdown)
        self.p=defaults.copy()
        self.kf={};self.keybuttons={}
        self.history=[]
        self.redos=[]
        self.timer=QTimer(self); self.timer.timeout.connect(self.tick)
        self.delay=QTimer(self); self.delay.setSingleShot(True); self.delay.timeout.connect(self.paint)
        self.fit=QTimer(self);self.fit.setSingleShot(True);self.fit.timeout.connect(self.rescale)
        self.setStyleSheet("""
        QWidget{background:#16191c;color:#e8e7e1;font:14px 'DejaVu Sans'}
        QPushButton,QComboBox,QDoubleSpinBox{background:#2a2e33;border:1px solid #383f46;border-radius:5px;padding:8px 12px}
        QPushButton:hover,QPushButton:checked{background:#415058}
        QPushButton:disabled{color:#798188}
        #go{background:#ffc272;color:#171411;font-weight:bold}
        #title{color:#ffc272;font:bold 17px 'DejaVu Sans'}
        #info{color:#a9b4bc;font:12px 'DejaVu Sans Mono'}
        #stage{background:#0c0e10;color:#999fa2;font:18px 'DejaVu Sans';border-radius:7px}
        QSlider::groove:horizontal{height:4px;background:#424950;border-radius:2px}
        QSlider::sub-page:horizontal{background:#dba461}
        QSlider::handle:horizontal{width:12px;background:#ffe1b4;margin:-4px 0;border-radius:6px}
        QScrollArea{border:none}""")
        root=QVBoxLayout(self);root.setContentsMargins(20,16,20,16);root.setSpacing(15)
        def row(parent):
            layout=QHBoxLayout();parent.addLayout(layout);return layout
        def label(parent,text,name=''):
            lab=QLabel(text);lab.setObjectName(name);parent.addWidget(lab);return lab
        def btn(parent,text,fn,key=None):
            b=QPushButton(text);b.clicked.connect(lambda:fn());parent.addWidget(b)
            if key:b.setShortcut(QKeySequence(key))
            return b
        head=row(root);label(head,'◒   LUMEN  DESK','title');head.addStretch()
        btn(head,'Library',lambda:self.library.setVisible(not self.library.isVisible()),'Ctrl+L')
        btn(head,'Test chart',self.demo)
        btn(head,'Open media',self.choose,'Ctrl+O')
        btn(head,'Open edit',self.restore)
        btn(head,'Recipes',lambda:recipe_dialog.browse(self))
        btn(head,'Save edit',self.save,'Ctrl+S')
        self.output=btn(head,'Export  ↗',self.export,'Ctrl+E');self.output.setObjectName('go')
        body=row(root);body.setSpacing(20)
        self.library=library.Library(self);body.addWidget(self.library)
        left=QVBoxLayout();body.addLayout(left,1)
        strip=row(left);self.name=label(strip,'NO MEDIA','info');self.name.setSizePolicy(QSizePolicy.Ignored,QSizePolicy.Preferred);strip.setStretch(0,1)
        btn(strip,'Undo',lambda:self.undo(False),'Ctrl+Z')
        btn(strip,'Redo',lambda:self.undo(True),'Ctrl+Shift+Z')
        self.compare=btn(strip,'Original',self.paint,'B');self.compare.setCheckable(True)
        self.stage=label(left,'Drop a photo or clip here\n\nOpen media    ·    Ctrl + O','stage')
        self.stage.setAlignment(Qt.AlignCenter);self.stage.setMinimumSize(340,250)
        self.stage.setSizePolicy(QSizePolicy.Ignored,QSizePolicy.Expanding)
        self.transport=QWidget();left.addWidget(self.transport);bar=QVBoxLayout(self.transport)
        r=row(bar);self.play=btn(r,'Play',self.toggle,'Space')
        self.pos=keyframes.Scrubber(self);col=QVBoxLayout();col.setSpacing(2);r.addLayout(col);col.addWidget(self.pos);self.wave=transport.Wave();col.addWidget(self.wave);self.pos.sliderReleased.connect(self.seek);self.pos.actionTriggered.connect(self.step)
        self.pos.sliderPressed.connect(self.stop)
        self.clock=label(r,'0.00 s','info')
        self.pos.sliderMoved.connect(lambda ms:self.clock.setText(self.readout(ms/1000)))
        r=row(bar);self.bounds=[]
        for text in ['In','Out']:
            label(r,text);spin=QDoubleSpinBox();spin.setDecimals(3);spin.setSuffix(' s');r.addWidget(spin)
            self.bounds.append(spin)
            btn(r,'Set '+text.lower(),lambda s=spin:s.setValue(self.pos.value()/1000))
            btn(r,'Go to '+text.lower(),lambda s=spin:self.goto(s.value()),'Shift+'+text[0])
        r.addStretch()
        self.encoder=QComboBox()
        for key,name in [('auto','Auto H.264'),('nvenc','NVIDIA NVENC'),('x264','CPU x264')]:
            self.encoder.addItem(name,key)
        self.encoder.setCurrentIndex(max(0,self.encoder.findData(os.environ.get('LUMEN_ENCODER','auto'))))
        self.encoder.setToolTip('MP4 export encoder. Auto tests NVENC and falls back to x264. Playback is silent.')
        r.addWidget(self.encoder)
        self.transport.hide()
        panel.build(self,body);self.sync()
        foot=row(root);self.status=label(foot,'LOCAL   /   Originals stay untouched','info');foot.addStretch()
        self.space=label(foot,colour.describe(self.p),'info')
        self.backend=label(foot,filmcore.device(),'info')
        self.cancel=btn(foot,'Cancel export',self.abort);self.cancel.hide()
        self.project=None;self.autosave=projects.Autosave(self)
    def choice(self,k,v):
        self.remember()
        if k=='Renderer' and self.p['Renderer']==2:self.pages.setCurrentIndex(0)
        if k=='Renderer' and v==1:
            if stocks.ids[self.p['Stock']]!='GOLD_200':
                self.p.update(Stock=stocks.ids.index('GOLD_200'),Grain=32,Size=4,Halation=15,Mix=100)
        self.p[k]=v;self.sync()
    def isolate(self):
        if not self.p['Stock']:return self.warn('Choose a named stock first')
        self.remember();self.p=defaults|dict(Stock=self.p['Stock'],Camera=0);self.sync()
    def remember(self):
        self.history=(self.history+[self.p.copy()])[-80:];self.redos.clear()
    def undo(self,redo):
        a,b=(self.redos,self.history) if redo else (self.history,self.redos)
        if a:b.append(self.p);self.p=a.pop();self.sync()
    def preset(self,name):
        name=stocks.aliases.get(name,name)
        if name in looks:
            self.remember()
            if name in stocks.names:
                recipe=looks[name]
                if stocks.ids[recipe['Stock']]!='GOLD_200':self.p['Renderer']=0
                if self.p==defaults or self.p==defaults|dict(Stock=self.p['Stock'],Camera=0):
                    self.p=defaults|recipe
                else:
                    # Preserve independent Film modules, light and colour adjustments.
                    if not self.p['Stock'] and self.p['Grain']==0 and self.p['Size']==1:
                        self.p.update(Grain=32,Size=4)
                    old_custom=stocks.ids[self.p['Stock']].startswith('USER_')
                    self.p.update({k:v for k,v in recipe.items() if k in ('Stock','Bloom','Halation')})
                    if 'Camera' in recipe:self.p['Camera']=0
                    elif old_custom:self.p['Camera']=defaults['Camera']
                    
            else:self.p=defaults|looks[name]
        self.sync()
    def adjust(self,k,v):
        if not self.sl[k][0].isSliderDown():self.remember()
        if k in self.kf:keyframes.put(self.kf,k,self.raw_time,v)
        self.p[k]=v;self.sync()
    def key_toggle(self,k):
        keyframes.toggle(self.kf,k,self.raw_time,self.p[k]);self.sync()
    def key_ease(self,k):
        keyframes.cycle(self.kf,k,self.raw_time);self.sync()
    def sync(self):
        panel.refresh(self)
        if hasattr(self,'space'):self.space.setText(colour.describe(self.p))
        if hasattr(self,'backend'):self.backend.setText(('Tube · CPU' if self.p['Renderer']==2 else 'Physical · CPU') if self.p['Renderer'] else filmcore.device())
        # Retire the old result immediately, even during the debounce interval.
        self.preview.invalidate()
        self.delay.start(30)
    def dragEnterEvent(self,e):
        if e.mimeData().hasUrls():e.acceptProposedAction()
    def dropEvent(self,e):self.load(e.mimeData().urls()[0].toLocalFile())
    def add_profile(self):
        args=profile_dialog.choose(self)
        if not args:return
        try:
            key=stocks.register(*args)
            name=stocks.label(stocks.profiles[key])
            limits['Stock']=(0,len(stocks.profiles))
            engine.lab.other['Stock']=len(stocks.profiles)
            looks[name]=engine.stock_recipe(key)
            if self.presets.findText(name)<0:self.presets.insertItem(self.presets.count()-1,name)
            self.preset(name)
            self.status.setText('Added local film profile')
        except Exception as ex:self.warn(ex)
    def demo(self):
        self.load(str(Path(__file__).with_name('Test_chart.png')))
        self.preset('Clean')
        self.preset('Kodak Gold 200')
        self.p.update(Physical=1,Chroma=35,Size=4,Seed=42)
        self.pages.setCurrentIndex(0)
        self.film.setCurrentIndex(0)
        self.sync()
    def choose(self):self.load(QFileDialog.getOpenFileName(self,'Open a photo or video','',f'Media (*);;{rawdev.FILTER}')[0])
    def restore(self):self.load(QFileDialog.getOpenFileName(self,'Open edit','','Lumen edit (*.lumen)')[0])
    def warn(self,e):QMessageBox.warning(self,'Lumen Desk',str(e) or 'Unsupported media')
    def load(self,path):
        if not path:return
        self.stop()
        try:
            d={};project=relinked=None
            if path.endswith('.lumen'):
                project,d=path,projects.read(path)
                path=projects.locate(d,project)
                if not path:
                    path=relinked=projects.relink(self,d['media'])
                    if not path:return
            src=Media(path)
            kf=keyframes.clean(d.get('keyframes',{}))
            p=defaults|stocks.resolve(d)
            if set(p)!=set(defaults) or any(type(v)!=int or not limits[k][0]<=v<=limits[k][1] for k,v in p.items()):raise ValueError('Invalid edit settings')
            if p['Renderer']==1 and stocks.ids[p['Stock']]!='GOLD_200':raise ValueError('Physical mode requires Gold 200')
            start,end=d.get('range',[0,src.duration])
            if src.duration and not 0<=start<end<=src.duration+.001:raise ValueError('Invalid trim range')
            if src.photo:
                raw=src.photo.copy();raw.thumbnail((1300,950))
            else:raw=next(src.frames(start,src.duration,1100))
            self.src=src;self.raw=raw;self.p=p;self.kf=kf;self.history=[];self.redos=[]
            self.frame=0 if src.photo else round(start*float(src.fps))
            self.raw_time=start
            self.pixmap=None
            if hasattr(self,'scopes'):self.scopes.clear()
            self.stage.setText('Developing preview…')
            self.compare.setChecked(False);self.transport.setVisible(bool(src.duration))
            self.pos.setRange(0,max(0,int(src.duration*1000)-1));self.pos.setValue(round(start*1000))
            for s,v in zip(self.bounds,[start,end]):s.setRange(0,src.duration);s.setValue(v)
            self.wave.load(None if src.photo else src.path,src.duration)
            self.name.setText(f'{Path(path).name[:32]}   /   {src.size[0]} × {src.size[1]}')
            self.sync();self.paint()
            self.project=project;self.autosave.mark(dirty=bool(relinked))
        except Exception as e:self.warn(e)
    def paint(self):
        self.delay.stop()
        if self.raw is None or self.seeking:return
        t=self.pos.value()/1000;self.clock.setText(self.readout(t))
        # Keyframed settings follow the displayed frame's time, as in export.
        now=0 if self.src.photo else self.raw_time
        q=keyframes.evaluate(self.p,self.kf,now)
        if q!=self.p:self.p=q;panel.refresh(self)
        keyframes.refresh(self,now,not self.src.photo)
        if self.compare.isChecked() or self.p==defaults:
            self.preview.invalidate()
            self.display(to_qimage(self.raw))
        else:
            self.preview.submit(self.raw,self.p,self.frame,self.raw_time,self.src)
    def display(self,image):
        self.backend.setText(('Tube · CPU' if self.p['Renderer']==2 else 'Physical · CPU') if self.p['Renderer'] else filmcore.device())
        if hasattr(self,'scopes'):self.scopes.set_image(image)
        self.pixmap=QPixmap.fromImage(image)
        self.rescale()
    def rescale(self):
        if self.pixmap is not None:
            self.stage.setPixmap(self.pixmap.scaled(self.stage.size(),Qt.KeepAspectRatio,Qt.SmoothTransformation))
    def preview_error(self,message):
        self.stop()
        self.pixmap=None
        if hasattr(self,'scopes'):self.scopes.clear()
        self.stage.setText('Preview failed. Try another setting.')
        self.warn(message)
    def resizeEvent(self,e):self.fit.start(35)
    def stop(self):
        self.timer.stop();self.play.setText('Play')
        if self.stream is not None:self.stream.close();self.stream=None
        self.seek_delay.stop()
        self.decoder.invalidate()
        if self.seeking:
            self.seeking=False
            self.pos.setValue(round(self.raw_time*1000))
            self.clock.setText(self.readout(self.raw_time))
            self.delay.start(0)
    def step(self,action):
        n={QAbstractSlider.SliderSingleStepAdd:1,QAbstractSlider.SliderSingleStepSub:-1}.get(action)
        if n and self.src and not self.src.photo:self.pos.setSliderPosition(self.frame_ms(n))
        if action!=QAbstractSlider.SliderMove:self.seek_delay.start(0)
    def seek(self):
        if not self.src or self.src.photo:return
        t=min(self.pos.value()/1000,max(0,self.src.duration-1/float(self.src.fps)))
        fps=float(self.src.fps);t=transport.time_of(self.wave.pts,fps,transport.index(self.wave.pts,fps,t))
        self.stop()
        self.delay.stop()
        self.preview.invalidate()
        self.seeking=True
        self.pos.setValue(round(t*1000))
        self.clock.setText(self.readout(t,True))
        self.decoder.submit(self.src,t)
    def readout(self,t,pending=False):
        fps=float(self.src.fps) if self.src and not self.src.photo else 1
        return transport.readout(t,transport.index(self.wave.pts,fps,t),pending)
    def frame_ms(self,n):
        # Step by source frames from the newest target, so repeated keys accumulate during a seek.
        fps=float(self.src.fps);pts=self.wave.pts
        return round(transport.time_of(pts,fps,transport.index(pts,fps,self.pos.value()/1000)+n)*1000)
    def goto(self,t):
        if self.src and not self.src.photo:self.pos.setValue(round(t*1000));self.seek()
    def keyPressEvent(self,e):
        # Reached only when the focused widget ignores the key, so curves and spin boxes keep their arrows.
        n={Qt.Key_Left:-1,Qt.Key_Comma:-1,Qt.Key_Right:1,Qt.Key_Period:1}.get(e.key())
        if n and self.src and not self.src.photo:self.pos.setValue(self.frame_ms(n));self.seek_delay.start(0)
        else:super().keyPressEvent(e)
    def seek_ready(self,result):
        self.seeking=False
        self.raw,self.frame,self.raw_time=result
        self.paint()
    def seek_failed(self,message):
        self.stop()
        self.warn(message)
    def toggle(self):
        if not self.src or self.src.photo:return
        if self.stream is not None:self.stop();return
        a,b=[s.value() for s in self.bounds]
        if a>=b:self.warn('Out must follow In');return
        t=self.pos.value()/1000
        self.stop()
        self.t=t if a<=t<b-.09 else a
        self.stream=self.src.frames(self.t,b,720,12);self.timer.start(83);self.play.setText('Pause')
    def tick(self):
        # Backpressure prevents a slow render from being invalidated on every tick.
        if self.stream is None or self.preview.busy or self.delay.isActive():return
        try:
            self.raw=next(self.stream)
            self.raw_time=self.t
            self.frame=round(self.t*float(self.src.fps))
            self.pos.setValue(round(self.t*1000));self.paint();self.t+=1/12
        except StopIteration:self.stop()
        except Exception as e:self.stop();self.warn(e)
    def save(self):
        if not self.src:return self.warn('Open media first')
        path=QFileDialog.getSaveFileName(self,'Save edit',self.project or '','Lumen edit (*.lumen)')[0]
        if not path:return
        if not path.endswith('.lumen'):path+='.lumen'
        try:
            if Path(path).resolve()==Path(self.src.path):raise ValueError('Choose a separate edit file')
            # Written beside the target, then swapped, so a failed write never truncates the old edit.
            projects.write_atomic(path,json.dumps(self.autosave.record(path),indent=2))
            self.project=path;self.autosave.mark();projects.mark_handled()
            self.status.setText('Saved edit  /  '+Path(path).name)
        except Exception as e:self.warn(e)
    def export(self):
        if not self.src:return self.warn('Open media first')
        self.stop();a,b=[s.value() for s in self.bounds]
        if self.src.duration and a>=b:return self.warn('Out must follow In')
        photo=bool(self.src.photo);codec,audio=self.encoder.currentData(),True
        if not photo:
            box=vcodec.dialog(self,self.src,codec)
            if not box.exec_():return
            codec,audio=box.choice();vext='.'+vcodec.CODECS[codec][1]
        kinds=stills.PHOTO if photo else {vext:vext[1:].upper(),**stills.SEQUENCE}
        path,fmt=QFileDialog.getSaveFileName(self,'Choose a new file','',';;'.join(f'{v} (*{k})' for k,v in kinds.items()))
        if not path:return
        if stills.ext(path) not in kinds:path+=next((k for k,v in kinds.items() if fmt.startswith(v+' (')),next(iter(kinds)))
        self.worker=Writer();self.worker.encoder=codec;self.worker.audio=audio;self.worker.src=self.src;self.worker.keys=copy.deepcopy(self.kf);self.worker.args=(path,self.p.copy(),a,b)
        self.output.setEnabled(False);self.cancel.show();self.status.setText('Rendering…')
        self.worker.update.connect(lambda n:self.status.setText(f'Export   /   {n}%'))
        self.worker.finished.connect(self.done);self.worker.start()
    def abort(self):
        if self.worker:self.worker.requestInterruption()
    def done(self):
        self.backend.setText(('Tube · CPU' if self.p['Renderer']==2 else 'Physical · CPU') if self.p['Renderer'] else filmcore.device())
        self.output.setEnabled(True);self.cancel.hide()
        msg='Saved  /  '+self.worker.src.last_output.name if self.worker.src.last_output else 'Export cancelled'
        if msg.startswith('Saved') and self.worker.src.last_encoder:
            msg+='  /  '+self.worker.src.last_encoder
        if self.worker.error:msg='Export failed';self.warn(self.worker.error)
        self.status.setText(msg);self.worker=None
    def shutdown(self):
        self.stop();self.delay.stop();self.fit.stop()
        if self.worker:
            self.abort()
            self.worker.wait()
        self.library.stop.set()
        self.preview.shutdown()
        self.decoder.shutdown()
        QThreadPool.globalInstance().waitForDone()
    def closeEvent(self,e):
        if self.worker:
            self.stop();self.abort();e.ignore();return
        self.shutdown();e.accept()
if __name__=='__main__':
    app=QApplication(sys.argv);window=Desk();window.show()
    if sys.argv[1:]==['--demo']:window.demo()
    elif len(sys.argv)>1:window.load(sys.argv[1])
    else:projects.offer_recovery(window)
    sys.exit(app.exec_())
