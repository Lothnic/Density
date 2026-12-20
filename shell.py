"""Application shell: workspace tabs, collapsible sidebars, status area and theme."""
from pathlib import Path
from PyQt5.QtCore import Qt
from PyQt5.QtGui import QKeySequence
from PyQt5.QtWidgets import QTabBar, QWidget, QVBoxLayout, QLabel, QPushButton, QShortcut, QApplication, QLineEdit, QAbstractSpinBox

WORKSPACES = ['Library', 'Develop', 'Film Lab', 'Motion', 'Deliver']
# Workspace -> (develop page, film sub-tab) shown in the right sidebar; None hides it.
PAGES = {'Library': None, 'Develop': ('Light', None), 'Film Lab': ('Film', 'Stock'),
         'Motion': ('Texture', None), 'Deliver': ('Film', 'Prints')}
PREVIEW_FPS = 12  # matches Desk.toggle's preview sampling


def theme():
    return Path(__file__).with_name('theme.qss').read_text(encoding='utf-8')


def select(tabs, title):
    i = next((i for i in range(tabs.count()) if tabs.tabText(i) == title), -1)
    if i >= 0 and tabs.isTabEnabled(i):
        tabs.setCurrentIndex(i)


class Shell:
    def __init__(self, desk, head, body, foot):
        self.d = desk
        self.collapsed = False
        self.panels = []  # (widget, workspace)
        self.develop = desk.pages.parentWidget()
        self.left, self.right = self.bar('left'), self.bar('right')
        self.left.setFixedWidth(260)
        body.insertWidget(0, self.left)
        body.replaceWidget(self.develop, self.right)
        self.right.layout().insertWidget(0, self.develop, 1)
        self.add(desk.library, 'Library', 'left')

        self.tabs = QTabBar()
        self.tabs.setObjectName('workspaces')
        self.tabs.setDrawBase(False)
        self.tabs.setUsesScrollButtons(False)
        for name in WORKSPACES:
            self.tabs.addTab(name)
        head.insertWidget(1, self.tabs)
        self.tabs.currentChanged.connect(lambda i: self.apply())

        i = foot.indexOf(desk.backend)
        self.histogram = QPushButton('Histogram')
        self.histogram.setCheckable(True)
        self.histogram.setChecked(True)
        self.histogram.setObjectName('status')
        self.histogram.setToolTip('Show or hide the preview histogram')
        self.histogram.toggled.connect(desk.scopes.setVisible)
        self.resolution = QLabel()
        self.rate = QLabel()
        for n, w in enumerate((self.histogram, self.resolution, self.rate)):
            if isinstance(w, QLabel):
                w.setObjectName('info')
            foot.insertWidget(i+n, w)
        desk.backend.setToolTip('Active renderer')

        key = QShortcut(QKeySequence(Qt.Key_Tab), desk)
        key.setContext(Qt.WindowShortcut)
        key.activated.connect(self.toggle)
        self.tabs.setCurrentIndex(WORKSPACES.index('Film Lab'))  # today's startup view
        self.apply()
        self.refresh()

    @property
    def workspace(self):
        return WORKSPACES[self.tabs.currentIndex()]

    def show(self, name):
        self.tabs.setCurrentIndex(WORKSPACES.index(name))

    def bar(self, name):
        w = QWidget()
        w.setObjectName(name)
        layout = QVBoxLayout(w)
        layout.setContentsMargins(0, 0, 0, 0)
        layout.addStretch()
        return w

    def add(self, widget, workspace, side='right'):
        """Show widget in a sidebar, only while workspace is active."""
        self.panels.append((widget, workspace))
        bar = self.left if side == 'left' else self.right
        bar.layout().insertWidget(bar.layout().count()-1, widget)
        if hasattr(self, 'tabs'):
            self.apply()

    def toggle(self):
        # Text fields keep Tab for focus traversal; elsewhere Tab collapses the sidebars.
        if isinstance(QApplication.focusWidget(), (QLineEdit, QAbstractSpinBox)):
            self.d.focusNextChild()
            return
        self.collapsed = not self.collapsed
        self.apply()

    def apply(self):
        ws = self.workspace
        page = PAGES[ws]
        self.develop.setVisible(page is not None)
        if page:
            select(self.d.pages, page[0])
            if page[1]:
                select(self.d.film, page[1])
        for widget, name in self.panels:
            widget.setVisible(name == ws)
        for bar in (self.left, self.right):
            used = any(not w.isHidden() for w in bar.findChildren(QWidget, options=Qt.FindDirectChildrenOnly))
            bar.setVisible(not self.collapsed and used)

    def refresh(self):
        src = self.d.src  # stand-ins in tests may lack fields, so read them defensively
        size = getattr(src, 'size', None)
        self.resolution.setText(f'{size[0]} × {size[1]}' if size else '—')
        self.rate.setText(f'Playback {PREVIEW_FPS} fps  /  source {float(src.fps):.3g} fps'
                          if getattr(src, 'duration', 0) else 'Still')

def install(desk, head, body, foot):
    desk.setStyleSheet(theme())
    desk.shell = Shell(desk, head, body, foot)
    return desk.shell
