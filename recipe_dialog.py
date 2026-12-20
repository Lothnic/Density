"""Recipes browser: thumbnail previews, missing-dependency flags, apply through the desk's undo stack."""
from pathlib import Path
from PIL import Image
from PyQt5.QtCore import Qt,QSize
from PyQt5.QtGui import QIcon,QPixmap
from PyQt5.QtWidgets import (QCheckBox,QDialog,QHBoxLayout,QInputDialog,QLabel,QListWidget,
                             QListWidgetItem,QMessageBox,QPushButton,QVBoxLayout)
import recipes
from engine import render
from preview import to_qimage

class RecipeBrowser(QDialog):
    def __init__(self,desk):
        super().__init__(desk)
        self.d=desk
        self.setWindowTitle('Lumen Desk   /   Recipes')
        self.resize(720,520)
        root=QVBoxLayout(self)
        self.list=QListWidget();self.list.setViewMode(QListWidget.IconMode);self.list.setIconSize(QSize(180,135))
        self.list.setResizeMode(QListWidget.Adjust);self.list.setMovement(QListWidget.Static);self.list.setSpacing(8)
        self.list.itemDoubleClicked.connect(self.apply)
        self.list.currentItemChanged.connect(self.select)
        root.addWidget(self.list,1)
        self.info=QLabel('');self.info.setWordWrap(True);root.addWidget(self.info)
        self.preserve=QCheckBox('Preserve exposure and white balance');root.addWidget(self.preserve)
        self.preserve.toggled.connect(self.populate)
        root.addWidget(QLabel('Modules saved by “Save current”'))
        self.modules=QListWidget();self.modules.setFlow(QListWidget.LeftToRight);self.modules.setWrapping(True)
        self.modules.setMaximumHeight(70);root.addWidget(self.modules)
        for name in recipes.MODULES:
            it=QListWidgetItem(name,self.modules);it.setCheckState(Qt.Checked if name!='Tube' else Qt.Unchecked)
        row=QHBoxLayout();root.addLayout(row)
        self.go=QPushButton('Apply');self.go.clicked.connect(lambda:self.apply());row.addWidget(self.go)
        b=QPushButton('Save current…');b.clicked.connect(self.save);row.addWidget(b)
        row.addStretch()
        b=QPushButton('Close');b.clicked.connect(self.accept);row.addWidget(b)
        self.populate()

    def source(self):
        im=self.d.raw if self.d.raw is not None else Image.open(Path(__file__).with_name('Test_chart.png')).convert('RGB')
        im=im.copy();im.thumbnail((180,135));return im

    def populate(self):
        row=max(0,self.list.currentRow())
        self.list.clear()
        thumb=self.source()
        for r in recipes.available():
            problems=recipes.missing(r)
            try:im=render(thumb,recipes.apply(self.d.p,r,self.preserve.isChecked()))
            except Exception as ex:im=thumb;problems=problems or [str(ex)]
            it=QListWidgetItem(QIcon(QPixmap.fromImage(to_qimage(im)))," ⚠ ".join([r['name']]+problems[:1]),self.list)
            it.setData(Qt.UserRole,r);it.setToolTip('\n'.join(problems) or r['path'])
        self.list.setCurrentRow(min(row,self.list.count()-1))

    def select(self,item):
        r=item and item.data(Qt.UserRole)
        if not r:return
        problems=recipes.missing(r)
        self.info.setText(f"{r['name']}   ·   {', '.join(r['modules'])}"+('\nNeeds: '+'; '.join(problems) if problems else ''))

    def apply(self,item=None):
        item=item or self.list.currentItem()
        if not item:return
        try:p=recipes.apply(self.d.p,item.data(Qt.UserRole),self.preserve.isChecked())
        except ValueError as ex:return QMessageBox.warning(self,'Lumen Desk',str(ex))
        self.d.remember();self.d.p=p;self.d.sync()

    def save(self):
        name,ok=QInputDialog.getText(self,'Save recipe','Recipe name')
        if not ok or not name.strip():return
        mods=[self.modules.item(i).text() for i in range(self.modules.count()) if self.modules.item(i).checkState()==Qt.Checked]
        recipe=recipes.capture(self.d.p,name.strip(),mods)
        try:recipes.save(recipe)
        except FileExistsError:
            if QMessageBox.question(self,'Lumen Desk',f'Replace the recipe “{name.strip()}”?')!=QMessageBox.Yes:return
            try:recipes.save(recipe,replace=True)
            except Exception as ex:return QMessageBox.warning(self,'Lumen Desk',str(ex) or 'Could not save recipe')
        except Exception as ex:return QMessageBox.warning(self,'Lumen Desk',str(ex) or 'Could not save recipe')
        self.populate()

def browse(desk):
    RecipeBrowser(desk).exec_()
