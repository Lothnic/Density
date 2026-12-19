"""Collect a LUT path and its film simulation metadata without opening or copying the file."""
from pathlib import Path

from PyQt5.QtCore import Qt
from PyQt5.QtWidgets import (
    QComboBox, QDialog, QDialogButtonBox, QDoubleSpinBox, QFileDialog,
    QFormLayout, QLabel, QLineEdit, QSpinBox, QVBoxLayout,
)

FILTERS = (
    '3D LUTs (*.cube *.CUBE *.png *.PNG *.tif *.TIF *.tiff *.TIFF);;'
    'Cube (*.cube *.CUBE);;Hald images (*.png *.PNG *.tif *.TIF *.tiff *.TIFF)'
)


class ProfileDialog(QDialog):
    def __init__(self, parent, path):
        super().__init__(parent)
        self.path = str(path)
        self.setWindowTitle('Lumen Desk   /   Add film profile')
        self.setFixedWidth(484)
        self.setStyleSheet("""
            QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
                background:#262b30;color:#f3f0ed;border:1px solid #434b51;
                border-radius:5px;padding:7px 10px;min-height:18px}
            QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus,
            QComboBox:focus {border-color:#efb976}
            QLabel#note {font-size:13px;color:#acb9c1}
        """)
        root = QVBoxLayout(self)
        root.setContentsMargins(22, 20, 22, 18)
        root.setSpacing(13)
        title = QLabel('Add film profile')
        title.setObjectName('title')
        root.addWidget(title)
        filename = QLabel()
        filename.setObjectName('info')
        filename.setTextFormat(Qt.PlainText)
        filename.setText(filename.fontMetrics().elidedText(Path(path).name, Qt.ElideMiddle, 420))
        filename.setToolTip(self.path)
        root.addWidget(filename)

        form = QFormLayout()
        form.setHorizontalSpacing(18)
        form.setVerticalSpacing(10)
        form.setFieldGrowthPolicy(QFormLayout.AllNonFixedFieldsGrow)
        root.addLayout(form)
        self.name = QLineEdit()
        self.name.setMaxLength(64)
        self.name.setText(' '.join(Path(path).stem.replace('_', ' ').split()))
        self.name.setPlaceholderText('Name shown in Film')
        form.addRow('&Name', self.name)

        self.kind = QComboBox()
        for label, kind in (('Creative', 'creative'), ('Color negative', 'negative'),
                            ('Color positive / slide', 'positive'), ('Black and white', 'mono')):
            self.kind.addItem(label, kind)
        form.addRow('&Type', self.kind)

        self.iso = QSpinBox()
        self.iso.setRange(6, 6400)
        self.iso.setValue(200)
        form.addRow('&ISO', self.iso)

        self.grain = QDoubleSpinBox()
        self.grain.setRange(0, 2)
        self.grain.setDecimals(2)
        self.grain.setSingleStep(.05)
        self.grain.setValue(1)
        self.grain.setSuffix(' ×')
        form.addRow('&Grain factor', self.grain)

        self.source = QLineEdit()
        self.source.setMaxLength(120)
        self.source.setPlaceholderText('Creator, scan or collection (optional)')
        form.addRow('&Source', self.source)

        note = QLabel('Use a 3D .cube or Hald PNG/TIFF with sRGB input and output only. '
                      'ISO and grain tune the simulation. Importing a LUT does not verify '
                      'a match to real film.')
        note.setWordWrap(True)
        note.setObjectName('note')
        root.addWidget(note)

        buttons = QDialogButtonBox(QDialogButtonBox.Cancel | QDialogButtonBox.Ok)
        self.confirm = buttons.button(QDialogButtonBox.Ok)
        self.confirm.setText('Add profile')
        self.confirm.setObjectName('go')
        self.confirm.setDefault(True)
        self.confirm.setEnabled(bool(self.name.text().strip()))
        self.name.textChanged.connect(lambda text: self.confirm.setEnabled(bool(text.strip())))
        buttons.accepted.connect(self.accept)
        buttons.rejected.connect(self.reject)
        root.addWidget(buttons)
        self.name.setFocus()
        self.name.selectAll()

    def values(self):
        return (self.path, self.name.text().strip(), self.iso.value(), self.kind.currentData(),
                self.grain.value(), self.source.text().strip() or 'User import')


def choose(parent):
    path, _ = QFileDialog.getOpenFileName(parent, 'Choose a 3D LUT or Hald image', '', FILTERS)
    if not path:
        return None
    dialog = ProfileDialog(parent, path)
    try:
        if dialog.exec_() == QDialog.Accepted:
            return dialog.values()
        return None
    finally:
        dialog.deleteLater()
