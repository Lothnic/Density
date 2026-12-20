"""Frame-accurate transport: source timestamps, frame stepping, readout and an audio waveform strip."""
import json, subprocess as sp
from bisect import bisect_right
from functools import lru_cache
import numpy as np
from portable import tool
from PyQt5.QtCore import Qt, QThreadPool, pyqtSignal
from PyQt5.QtGui import QPainter, QColor
from PyQt5.QtWidgets import QWidget

RATE, HOP = 8000, 80  # audio decoded at 8 kHz, one peak per 10 ms
EPS = .0005  # the scrubber holds whole milliseconds


@lru_cache(8)
def timestamps(path):
    """Sorted presentation times of the first video stream, relative to the file start as ffmpeg -ss counts."""
    d = json.loads(sp.check_output([tool('ffprobe'), '-v', 'error', '-select_streams', 'V:0', '-of', 'json',
                                    '-show_entries', 'packet=pts_time:format=start_time', path]))
    t0 = float(d.get('format', {}).get('start_time') or 0)
    return tuple(sorted({float(p['pts_time']) - t0 for p in d.get('packets', [])
                        if p.get('pts_time') not in (None, 'N/A')}))


@lru_cache(8)
def peaks(path):
    """Absolute peak (0..1) of the first audio stream for each 10 ms. Empty without audio."""
    # ponytail: whole track decoded in memory (~16 kB/s at 8 kHz), cached per clip for the session.
    # Stream it in chunks if hour-long clips matter.
    proc = sp.run([tool('ffmpeg'), '-v', 'error', '-nostdin', '-i', path, '-map', '0:a:0', '-ac', '1',
                   '-ar', str(RATE), '-f', 's16le', 'pipe:1'], stdout=sp.PIPE, stderr=sp.DEVNULL)
    a = np.abs(np.frombuffer(proc.stdout[:len(proc.stdout) // 2 * 2], '<i2').astype('i4'))
    if proc.returncode or not a.size:
        return np.zeros(0, 'f')
    a = np.pad(a, (0, -a.size % HOP))
    return (a.reshape(-1, HOP).max(1) / 32768).astype('f')


def index(pts, fps, t):
    """Source frame on screen at t seconds."""
    if pts:
        return max(0, bisect_right(pts, t + EPS) - 1)
    return max(0, int((t + EPS) * fps))


def time_of(pts, fps, i):
    """Presentation time of source frame i, clamped to the clip."""
    if pts:
        return pts[max(0, min(i, len(pts) - 1))]
    return max(0, i) / fps


def readout(t, frame, pending=False):
    return f'{t:.3f} s{" …" if pending else ""}   ·   frame {frame}'


def _analyse(path):
    try:
        pts = timestamps(path)
    except Exception:
        pts = ()
    try:
        wave = peaks(path)
    except Exception:
        wave = np.zeros(0, 'f')
    return pts, wave


class Wave(QWidget):
    """Waveform strip under the scrubber. Also owns the clip's frame timestamps."""
    analysed = pyqtSignal(str, object, object)

    def __init__(self):
        super().__init__()
        self.setFixedHeight(26)
        self.path, self.pts, self.peaks, self.duration = None, (), np.zeros(0, 'f'), 0
        self.analysed.connect(self._done)

    def load(self, path, duration):
        self.path, self.pts, self.peaks, self.duration = path, (), np.zeros(0, 'f'), duration
        self.update()
        if path:
            # Desk.shutdown waits for the global pool, so the signal never outlives the widget.
            QThreadPool.globalInstance().start(lambda: self.analysed.emit(path, *_analyse(path)))

    def _done(self, path, pts, wave):
        if path == self.path:
            self.pts, self.peaks = pts, wave
            self.update()

    def paintEvent(self, e):
        n, w, h = self.peaks.size, self.width() - 12, self.height()
        if not n or w < 2 or not self.duration:
            return
        # Map the clip duration onto the slider groove (6 px handle inset on each side).
        span = min(n, max(1, round(self.duration * RATE / HOP)))
        edges = np.minimum(np.linspace(0, span, w + 1).astype(int)[:-1], n - 1)
        col = np.maximum.reduceat(self.peaks, edges)
        pen = QPainter(self)
        pen.setPen(QColor('#6f7c86'))
        mid = h / 2
        for x, v in enumerate(col):
            r = max(.5, v * mid)
            pen.drawLine(6 + x, round(mid - r), 6 + x, round(mid + r))
        pen.end()
