from PyQt5.QtCore import Qt,QPointF,QRectF
from PyQt5.QtGui import QColor,QPainter,QPen,QLinearGradient
from PyQt5.QtWidgets import *
import lab,stocks,curves,hsl,scopes,frames,keyframes,rawdev,colour,filmlab
from inspector import inspect_grain
from engine import controls,defaults,looks,limits
import profile_dialog

class AgePad(QWidget):
    def __init__(self,desk):
        super().__init__();self.d=desk;self.setFixedHeight(151)
        self.setCursor(Qt.CrossCursor)
        self.setToolTip('Left to right increases age. Drag upward to increase all three damage controls.')
    def area(self):return QRectF(19,16,self.width()-38,self.height()-32)
    def paintEvent(self,e):
        g=QPainter(self);g.setRenderHint(QPainter.Antialiasing);r=self.area()
        grad=QLinearGradient(r.bottomLeft(),r.topRight());grad.setColorAt(0,QColor('#193b42'));grad.setColorAt(.5,QColor('#48413b'));grad.setColorAt(1,QColor('#a05135'))
        g.setBrush(grad);g.setPen(Qt.NoPen);g.drawRoundedRect(r,6,6)
        g.setPen(QColor(255,255,255,38))
        for i in range(1,5):
            t=i/5
            g.drawLine(QPointF(r.x()+t*r.width(),r.top()),QPointF(r.x()+t*r.width(),r.bottom()))
            g.drawLine(QPointF(r.left(),r.y()+t*r.height()),QPointF(r.right(),r.y()+t*r.height()))
        p=self.d.p;x=r.left()+r.width()*p['Years']/50;y=r.bottom()-r.height()*sum(p[k] for k in ('Texture','Mottle','Edge Fog'))/60
        g.setPen(QColor(255,232,203,140));g.drawLine(QPointF(x,r.top()),QPointF(x,r.bottom()));g.drawLine(QPointF(r.left(),y),QPointF(r.right(),y))
        g.setPen(QColor('#efe6df'));g.drawText(r.adjusted(8,6,-8,-5),Qt.AlignTop|Qt.AlignLeft,'Damage ↑')
        g.drawText(r.adjusted(8,6,-8,-5),Qt.AlignRight|Qt.AlignBottom,'50 years')
        g.setBrush(QColor('#fac37e'));g.setPen(QPen(QColor('#1d2021'),2));g.drawEllipse(QPointF(x,y),7,7)
    def mousePressEvent(self,e):
        if e.button()==Qt.LeftButton:self.d.remember();self.movePad(e)
    def mouseMoveEvent(self,e):
        if e.buttons()&Qt.LeftButton:self.movePad(e)
    def movePad(self,e):
        r=self.area();x=max(0,min(50,round(50*(e.x()-r.x())/r.width())))
        y=max(0,min(20,round(20*(r.bottom()-e.y())/r.height())))
        self.d.p.update(Years=x,Texture=y,Mottle=y);self.d.p['Edge Fog']=y;self.d.sync()

def build(d,body):
    panel=QWidget();panel.setFixedWidth(410);body.addWidget(panel)
    side=QVBoxLayout(panel);side.setContentsMargins(0,0,0,0);side.setSpacing(12)
    panel.setStyleSheet("""
    QTabWidget::pane {border:0;background:#1c2024}
    QTabBar::tab{background:#22262a;color:#a6b0b8;font-size:13px;padding:11px 13px;border-bottom:2px solid #35393d}
    QTabBar::tab:selected{color:#ffd199;border-bottom:2px solid #ffc272;background:#292b2c}
    QTabBar::tab:hover{color:white}
    QCheckBox{spacing:10px;padding:5px} QCheckBox::indicator{width:18px;height:18px;border:1px solid #888;border-radius:5px;background:#24282c}
    QCheckBox::indicator:checked{background:#ffc272;border:2px solid #9c6530}
    QLabel#head{color:#efb976;font:bold 12px 'DejaVu Sans';padding-top:9px}
    QLabel#num,QLineEdit#num{color:#efc48f;font:12px 'DejaVu Sans Mono'}
    QPushButton{font-size:13px;padding:7px 9px}
    QComboBox{font-size:13px;padding:8px}
    """)
    d.sl={};d.boxes={};d.groups={}
    def row(l):
        h=QHBoxLayout();l.addLayout(h);return h
    def button(l,title,fn):
        b=QPushButton(title);l.addWidget(b);b.clicked.connect(lambda:fn());return b
    def label(l,title,tag='head'):
        a=QLabel(title);a.setObjectName(tag);l.addWidget(a);return a
    def box(l,key,items):
        b=QComboBox();b.addItems(items);b.setMaxVisibleItems(16);l.addWidget(b);d.boxes[key]=b
        b.activated[int].connect(lambda v:d.choice(key,v));return b
    def slider(l,k,title=None):
        h=row(l);label(h,title or k,'').setFixedWidth(119)
        lo,hi=limits[k];s=QSlider(Qt.Horizontal);s.setRange(lo,hi);s.setValue(d.p[k]);h.addWidget(s,1)
        s.setMinimumHeight(24)
        num=QLineEdit();num.setObjectName('num');h.addWidget(num);num.setFixedWidth(56);num.setAlignment(Qt.AlignVCenter|Qt.AlignRight)
        num.editingFinished.connect(lambda:filmlab.entry(d,k,num))
        s.sliderPressed.connect(d.remember);s.valueChanged.connect(lambda v:d.adjust(k,v))
        d.sl[k]=(s,num);h.addWidget(keyframes.button(d,k))
    def group(l,key):
        w=QWidget();l.addWidget(w);g=QVBoxLayout(w);g.setContentsMargins(0,0,0,0);g.setSpacing(8);d.groups[key]=w;return g
    def tab(t,title):
        s=QScrollArea();s.setWidgetResizable(True);s.setHorizontalScrollBarPolicy(Qt.ScrollBarAlwaysOff)
        w=QWidget();s.setWidget(w);t.addTab(s,title);l=QVBoxLayout(w);l.setContentsMargins(9,4,10,10);l.setSpacing(8)
        filmlab.header(d,l,title)
        return l
    header=row(side);label(header,'DEVELOP','title');header.addStretch()
    button(header,'Reset all',lambda:d.preset('Clean'))
    d.pages=QTabWidget();side.addWidget(d.pages);d.film=QTabWidget();d.pages.addTab(d.film,'Film')
    d.pages.tabBar().setExpanding(True);d.film.tabBar().setExpanding(True)
    l=tab(d.film,'Stock');label(l,'FILM STOCK')
    d.renderer=box(l,'Renderer',['Instant · stock profiles','Physical · Gold 200','Tube · colour video'])
    g=group(l,'tube')
    label(g,'VIDEO TUBE   /   THREE TARGETS')
    for k in ('Tube EV','Traps','Beam','Fatigue'):slider(g,k)
    note=label(g,'Play a clip to build charge. Traps extend trails. Beam controls discharge. Fatigue changes the response after overload. Seeking clears the history.','info')
    note.setWordWrap(True)
    l=group(l,'filmcontrols')
    d.presets=QComboBox();l.addWidget(d.presets)

    d.presets.addItem('Clean')
    for names_group in ([stocks.label(stocks.profiles[k]) for k in stocks.builtin_keys],
                  [stocks.label(r) for r in stocks.profiles.values() if r.get('custom')],list(looks)[1:7]):
        if names_group:
            d.presets.insertSeparator(d.presets.count())
            d.presets.addItems(names_group)
    d.presets.addItem('Custom')
    d.presets.model().item(d.presets.count()-1).setEnabled(False)
    d.presets.setStyleSheet('QComboBox {combobox-popup: 0;}')
    d.presets.setMaxVisibleItems(12)
    d.presets.view().setItemDelegate(profile_dialog.StatusDelegate(d.presets))  # view(): QComboBox::setItemDelegate deletes the base delegate
    d.presets.activated[str].connect(d.preset)
    button(l,'Add film profile…',d.add_profile)
    slider(l,'Mix','Intensity')
    d.stockinfo=label(l,'','info');d.stockinfo.setWordWrap(True)
    g=group(l,'gold')
    label(g,'GOLD 200   /   NEGATIVE AND SCAN')
    slider(g,'Illuminant','Light (K)');slider(g,'Dev time','Dev time (%)');slider(g,'Dev temp','Dev temp (°C)')
    slider(g,'Push pull','Push/pull (stops)')
    box(g,'Discrete sites',['Grain · fast variance','Grain · count developed sites'])
    info=label(g,'Simulated lighting and development. Start at 6500 K, 100% and 38 °C. Use Direct output to inspect the scan.','info')
    info.setWordWrap(True)
    stockLayout=l
    l=group(l,'instant')
    label(l,'COLOUR TRANSFORM')
    d.mode=box(l,'Camera',['Direct LUT','Camera reconstruction','Editor reconstruction'])
    button(l,'Isolate colour table',d.isolate)
    l=stockLayout
    label(l,'ACTIVE FILM SETTINGS');d.summary=label(l,'','info');d.summary.setWordWrap(True)
    l.addStretch()
    l=tab(d.film,'Expired');d.ageText=label(l,'');d.pad=AgePad(d);l.addWidget(d.pad)
    slider(l,'Years');h=row(l)
    for title in ['Storage','Character']:
        sub=QVBoxLayout();h.addLayout(sub,1);label(sub,title.upper());box(sub,title,lab.choices[title])
    for k in ['Texture','Mottle','Edge Fog']:slider(l,k)
    d.correction=QCheckBox('Lab correction');l.addWidget(d.correction)
    d.correction.clicked.connect(lambda v:d.choice('Lab correction',int(v)))
    h=row(l);button(h,'New roll',lambda:d.choice('Roll',(d.p['Roll']+1)%1000000));button(h,'Fresh film',lambda:d.choice('Years',0))
    l.addStretch()
    l=tab(d.film,'Diffuse');label(l,'DIFFUSION FILTER');box(l,'Filter',lab.FILTERS)
    g=group(l,'diffusion');slider(g,'Strength');slider(g,'Filter warmth','Warmth')
    d.filterText=label(l,'','info');d.filterText.setWordWrap(True);l.addStretch()
    l=tab(d.film,'Prints');label(l,'OUTPUT');box(l,'Output',lab.OUTPUTS)
    d.outText=label(l,'','info');d.outText.setWordWrap(True)
    g=group(l,'cinema');label(g,'PRINT STOCK');box(g,'Paper',lab.choices['Paper'])
    slider(g,'Print exposure','Exposure');slider(g,'Print contrast')
    g=group(l,'darkroom');slider(g,'Grade');slider(g,'Paper warmth')
    for zone in ['Shadow','Highlight']:
        k=zone+' toner';label(g,k.upper());box(g,k,lab.TONERS);slider(g,zone+'s tone','Amount')
    g=group(l,'scan');label(g,'SCANNER')
    for k in ['White point','Black point','Sharpen']:slider(g,k)
    l.addStretch()
    for name,parts in [('Light',['Light']),('Color',['Colour']),('Texture',['Emulsion','Motion']),('Optics',['Optics'])]:
        l=tab(d.pages,name)
        if name=='Light':rawdev.build(d,l,slider,group)
        for part in parts:
            label(l,part.upper())
            if part=='Emulsion':
                d.model=box(l,'Physical',['Classic grain','Physical grain'])
                label(l,'EMULSION WIDTH')
                box(l,'Gauge',['35 mm still · 36 mm','35 mm cinema · 24 mm','Super 16 · 12.5 mm','Super 8 · 5.8 mm','Medium format · 56 mm','16 mm · 10.3 mm','65 mm · 52.5 mm','70 mm print · 48.6 mm','Large format 4×5 · 121 mm'])
                d.inspectGrain=button(l,'Inspect physical grain…',lambda:inspect_grain(d))
                d.inspectGrain.setToolTip('Compare physical grain with the same grade at zero grain. Your settings stay unchanged.')
            for k,_,_ in controls[part]:slider(l,k,{'Seed':'Grain seed','Weave':'Gate weave','Warmth':'Temperature','Size':'Grain scale','Chroma':'Color grain'}.get(k))
        if name=='Light':curves.build(d,l)
        if name=='Color':hsl.build(d,l,slider)
        if name=='Color':label(l,'COLOUR MANAGEMENT');box(l,'Input space',colour.INPUTS);box(l,'Output space',colour.OUTPUTS)
        if name=='Texture':
            label(l,'FRAME')
            frames.build(d,l,slider,box)
        if name=='Optics':
            label(l,'HALATION')
            for k,_,_ in controls['Halo']:slider(l,k,{'Halation threshold':'Threshold','AH backing':'Backing'}.get(k))
            label(l,'STRAY LIGHT')
            for k,_,_ in controls['Stray']:slider(l,k)
        l.addStretch()
    scopes.install(d,side)
    assert set(d.sl)==set(limits)-set(lab.other)-{"Frame style"}-{k for k,_,_ in curves.controls}-set(filmlab.initial)

def refresh(d):
    curves.refresh(d)
    p=d.p
    for k,b in d.boxes.items():b.setCurrentIndex(p[k])
    for k,(s,num) in d.sl.items():
        s.blockSignals(True);s.setValue(p[k]);s.blockSignals(False)
        if k in lab.ticks:
            v=lab.ticks[k][3]*p[k]
            txt=str(int(v)) if k in ('Traps','Beam','Fatigue','Illuminant','Dev time','Dev temp','Years') else f'{v:.3f}' if k=='Strength' else f'{v:.2f}'
        elif k in ('Leak spread','Burn reach','Burn warmth','Leak warmth'):txt=f'{p[k]/20:.2f}'
        elif k=='Grain ISO':txt=str(50*p[k]) if p[k] else 'Auto'
        elif k=='Exposure':txt=f"{p[k]/10:+.1f}"
        elif k=='Push':txt=f"{p[k]/4:.2f}"
        elif k=='Mix':txt=str(p[k])+'%'
        elif k=='Push pull':txt=f"{p[k]:+d}" if p[k] else '0'
        else:txt=str(p[k])
        num.setText(txt)
    frames.refresh(d)
    rawdev.refresh(d)
    filmlab.refresh(d)
    key=stocks.ids[p['Stock']];r=stocks.profiles.get(key)
    d.presets.setCurrentText(stocks.label(r) if r else next((n for n,v in looks.items() if defaults|v==p),'Custom'))
    d.stockinfo.setText(f"{r['category']}  ·  ISO {r['iso']}  ·  {r['grid']}³" if r else 'Digital base   /   Choose a stock for LUT intensity.')
    tube=p['Renderer']==2
    sim=p['Renderer']==1
    d.groups['tube'].setVisible(tube);d.groups['filmcontrols'].setVisible(not tube)
    for tabs in [d.film,d.pages]:
        if tube:tabs.setCurrentIndex(0)
        for i in range(1,tabs.count()):tabs.setTabEnabled(i,not tube)
    d.groups['gold'].setVisible(sim);d.groups['instant'].setVisible(not sim)
    d.model.setEnabled(not sim);d.inspectGrain.setEnabled(not sim)
    for k in ['Grain ISO','Chroma']:d.sl[k][0].setEnabled(not sim)
    if sim:
        d.stockinfo.setText('Gold 200  ·  31 wavelengths  ·  16 grain classes per layer')
        d.model.setCurrentIndex(1)
    d.mode.setEnabled(not (r and r.get('custom')))
    d.stockinfo.setToolTip(r.get('source','') if r else '')
    d.sl['Mix'][0].setEnabled(bool(r))
    mode=p['Output'];f=p['Filter'];years=p['Years']
    d.summary.setText(f"Age       {years} yr\nDiffuse   {lab.FILTERS[f]}\nPrint     {lab.OUTPUTS[mode]}")
    damage=sum(p[k] for k in ('Texture','Mottle','Edge Fog'))/60
    d.ageText.setText(f"{years} YEARS    /    DAMAGE {damage:.0%}    /    ROLL {p['Roll']+1}" if years else 'FRESH   /   Drag right to age the roll')
    d.pad.update();d.correction.setChecked(bool(p['Lab correction']))
    d.correction.setText('Lab correction   ·   '+('On' if p['Lab correction'] else 'Off'))
    d.boxes['Character'].setEnabled(not (r and r['is_bw']))
    for k,show in [('cinema',mode==1),('darkroom',mode==2),('scan',mode>=3),('diffusion',f>0)]:d.groups[k].setVisible(show)
    d.filterText.setText(['No diffusion filter.','Soft scatter and a broad glow.','Highlight-weighted glow preserves darker areas.','Fine glints with three scatter scales.','Broad, low-contrast diffusion.','Three scales of subtle highlight scatter.'][f])
    d.outText.setText(['No additional print or scanner treatment.','Use a colour negative for a conventional print.','Grade, paper colour and split toning.','Minilab scan with cool shadows.','Warm optical paper response.','Cool illumination in highlights.','Projection colour and highlight flare.'][mode])
