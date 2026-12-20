"""One preview in flight. Only the newest pending request is retained."""
from PyQt5.QtCore import QThread, Qt, pyqtSignal, pyqtSlot
from PyQt5.QtGui import QImage
import temporal
import filmlab
import rawdev


def to_qimage(image):
    # Take ownership of the storage before the PIL image leaves this thread.
    return QImage(image.tobytes(), *image.size, image.width * 3, QImage.Format_RGB888).copy()


class Latest(QThread):
    """Run a single job while retaining at most one replacement."""
    failed = pyqtSignal(str)

    def __init__(self, parent):
        super().__init__(parent)
        self.generation = 0
        self.current = self.pending = self.result = None
        self.finished.connect(self._complete, Qt.QueuedConnection)

    @property
    def busy(self):
        # The completion event can still be queued after isRunning() becomes false.
        return self.current is not None

    def invalidate(self):
        self.generation += 1
        self.pending = None

    def submit(self, *args):
        self.invalidate()
        self.pending = (self.generation, args)
        if not self.busy:
            self._launch()

    def _launch(self):
        self.current, self.pending = self.pending, None
        self.start()

    def run(self):
        # No widgets or pixmaps on the worker thread.
        try:
            self.result = self.process(*self.current[1])
        except Exception as exc:
            self.result = str(exc) or 'Could not render preview'

    @pyqtSlot()
    def _complete(self):
        current = self.current[0] == self.generation
        result = self.result
        self.current = self.result = None
        if self.pending is not None:
            self._launch()
        if current:
            if isinstance(result, str):
                self.failed.emit(result)
            else:
                self.ready.emit(result)

    def shutdown(self):
        self.invalidate()
        # Never destroy a QThread or release a native buffer while a pass is running.
        self.wait()


class Preview(Latest):
    ready = pyqtSignal(QImage)

    def __init__(self, parent, renderer):
        super().__init__(parent)
        self.renderer = renderer
        self.tube = None
        self.stamp = None
        self.source = None

    def submit(self, image, settings, frame, seconds=0, source=None):
        # Media creates a fresh RGB image for each frame. Its pixels are read-only.
        super().submit(image, dict(filmlab.effective(settings)), frame, seconds, source)

    def process(self, image, settings, frame, seconds, source):
        if settings.get('Renderer')==2:
            from tube import Target
            dt=0 if self.stamp is None else seconds-self.stamp
            if self.tube is None or self.source is not source or not 0<dt<.25:
                self.tube=Target();dt=1/30
            self.source=source;self.stamp=seconds
            return to_qimage(self.tube.read(rawdev.apply(image,settings),settings,dt))
        self.tube=self.source=self.stamp=None
        frame = temporal.exposure(frame, getattr(source, 'fps', None), settings)
        return to_qimage(self.renderer(image, settings, frame))


class Seek(Latest):
    ready = pyqtSignal(object)

    def process(self, source, seconds):
        # FFmpeg starts at the first frame at or after -ss. Back off half a millisecond so a
        # frame-aligned time returns that frame rather than the next one.
        stream = source.frames(max(0, seconds - .0005), source.duration, 1100)
        try:
            return next(stream), round(seconds*float(source.fps)), seconds
        except StopIteration:
            raise ValueError('No frame available at the selected time') from None
        finally:
            stream.close()
