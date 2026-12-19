"""Video export codecs: which FFmpeg encoders really work here and what an export writes."""
import subprocess as sp
from functools import lru_cache
from portable import tool

# Encoder key -> FFmpeg video arguments. media._VIDEO is this dict.
VIDEO = {
    'x264': ['-c:v', 'libx264', '-preset', 'veryfast', '-crf', '17'],
    'nvenc': ['-c:v', 'h264_nvenc', '-preset', 'p5', '-rc', 'vbr', '-cq', '17', '-b:v', '0'],
    'x265': ['-c:v', 'libx265', '-preset', 'fast', '-crf', '18', '-tag:v', 'hvc1', '-x265-params', 'log-level=error'],
    'hevc_nvenc': ['-c:v', 'hevc_nvenc', '-preset', 'p5', '-rc', 'vbr', '-cq', '19', '-b:v', '0', '-tag:v', 'hvc1'],
    'prores_hq': ['-c:v', 'prores_ks', '-profile:v', '3', '-vendor', 'apl0'],
    'prores_4444': ['-c:v', 'prores_ks', '-profile:v', '4', '-vendor', 'apl0'],
    'dnxhr_hq': ['-c:v', 'dnxhd', '-profile:v', 'dnxhr_hq'],
    'dnxhr_hqx': ['-c:v', 'dnxhd', '-profile:v', 'dnxhr_hqx'],
    'svtav1': ['-c:v', 'libsvtav1', '-preset', '8', '-crf', '30'],
    'av1_nvenc': ['-c:v', 'av1_nvenc', '-preset', 'p5', '-rc', 'vbr', '-cq', '30', '-b:v', '0'],
}
# Encoder key -> (pixel format, bit depth). Frames arrive as 8-bit RGB and use FFmpeg's default limited-range matrix.
PIX = {
    'x264': ('yuv420p', 8), 'nvenc': ('yuv420p', 8),
    'x265': ('yuv420p10le', 10), 'hevc_nvenc': ('p010le', 10),
    'prores_hq': ('yuv422p10le', 10), 'prores_4444': ('yuv444p10le', 10),
    'dnxhr_hq': ('yuv422p', 8), 'dnxhr_hqx': ('yuv422p10le', 10),
    'svtav1': ('yuv420p10le', 10), 'av1_nvenc': ('p010le', 10),
}
# Choice key -> (label, container, encoder keys tried in order). The H.264 keys keep media's policy.
CODECS = {
    'auto': ('H.264 · Auto', 'mp4', ['nvenc', 'x264']),
    'nvenc': ('H.264 · NVENC', 'mp4', ['nvenc']),
    'x264': ('H.264 · x264', 'mp4', ['x264']),
    'h265': ('H.265 / HEVC', 'mp4', ['hevc_nvenc', 'x265']),
    'prores_hq': ('ProRes 422 HQ', 'mov', ['prores_hq']),
    'prores_4444': ('ProRes 4444', 'mov', ['prores_4444']),
    'dnxhr_hq': ('DNxHR HQ', 'mov', ['dnxhr_hq']),
    'dnxhr_hqx': ('DNxHR HQX', 'mov', ['dnxhr_hqx']),
    'av1': ('AV1', 'mp4', ['av1_nvenc', 'svtav1']),
}
_MOV = {'prores_hq', 'prores_4444', 'dnxhr_hq', 'dnxhr_hqx'}


def audio_args(enc):
    return ['-c:a', 'pcm_s16le'] if enc in _MOV else ['-c:a', 'aac', '-b:a', '192k']


@lru_cache(maxsize=1)
def listed():
    """Encoder names this FFmpeg build was compiled with."""
    try:
        out = sp.run([tool('ffmpeg'), '-hide_banner', '-nostdin', '-encoders'], stdout=sp.PIPE,
                     stderr=sp.DEVNULL, text=True, timeout=8).stdout
    except (OSError, sp.TimeoutExpired):
        return frozenset()
    return frozenset(line.split()[1] for line in out.splitlines() if line[:2] == ' V' and len(line.split()) > 1)


@lru_cache(maxsize=None)
def works(enc, size=(320, 180), fps=24):
    """Listed is not enough: hardware encoders and size limits only show in a real encode."""
    if VIDEO[enc][1] not in listed():
        return False
    w, h = (d + d % 2 for d in size)
    cmd = [tool('ffmpeg'), '-v', 'error', '-nostdin', '-f', 'lavfi', '-i', f'color=black:size={w}x{h}:rate={fps}',
           '-frames:v', '1', *VIDEO[enc], '-pix_fmt', PIX[enc][0], '-f', 'null', '-']
    try:
        return sp.run(cmd, stdout=sp.DEVNULL, stderr=sp.DEVNULL, timeout=8).returncode == 0
    except (OSError, sp.TimeoutExpired):
        return False


def candidates(key, size, fps):
    found = [enc for enc in CODECS[key][2] if works(enc, tuple(size), fps)]
    if not found:
        raise ValueError(f'{CODECS[key][0]} is not available in this FFmpeg build or at this frame size')
    return found


def available(size=(320, 180), fps=24):
    return [key for key in CODECS if any(works(enc, tuple(size), fps) for enc in CODECS[key][2])]


def describe(key, size, fps, has_audio, audio=True):
    """What the export will write, for the pre-export confirmation."""
    label, ext, encs = CODECS[key]
    enc = next((e for e in encs if works(e, tuple(size), fps)), encs[-1])
    pix, depth = PIX[enc]
    sound = 'None (source has no audio)' if not has_audio else 'Off' if not audio else \
        'PCM 16-bit' if enc in _MOV else 'AAC 192 kb/s'
    return '\n'.join([
        f'Codec  {label}  ({VIDEO[enc][1]})',
        f'Container  .{ext}',
        f'Pixel format  {pix}',
        f'Bit depth  {depth}-bit' + ('  (from 8-bit RGB render)' if depth > 8 else ''),
        'Range  Limited (TV)',
        f'Frame rate  {float(fps):.3f} fps  ({fps})',
        f'Audio  {sound}',
    ])


def dialog(parent, src, current='auto'):
    """Pre-export confirmation. exec_() it, then choice() gives (codec key, audio)."""
    from PyQt5.QtWidgets import QDialog, QVBoxLayout, QComboBox, QLabel, QCheckBox, QDialogButtonBox
    keys = available(src.size, src.fps)
    has_audio = getattr(src, 'audio', False)
    box = QDialog(parent)
    box.setWindowTitle('Video export')
    lay = QVBoxLayout(box)
    box.pick = QComboBox()
    for key in keys:
        box.pick.addItem(CODECS[key][0], key)
    box.pick.setCurrentIndex(max(0, box.pick.findData(current)))
    box.sound = QCheckBox('Include source audio')
    box.sound.setChecked(has_audio)
    box.sound.setEnabled(has_audio)
    box.info = QLabel('No working video encoder was found. Check FFmpeg.')
    def refresh():
        if box.pick.currentData():
            box.info.setText(describe(box.pick.currentData(), src.size, src.fps, has_audio, box.sound.isChecked()))
    box.pick.currentIndexChanged.connect(refresh)
    box.sound.toggled.connect(refresh)
    buttons = QDialogButtonBox(QDialogButtonBox.Ok | QDialogButtonBox.Cancel)
    buttons.accepted.connect(box.accept)
    buttons.rejected.connect(box.reject)
    buttons.button(QDialogButtonBox.Ok).setEnabled(bool(keys))
    for widget in (box.pick, box.info, box.sound, buttons):
        lay.addWidget(widget)
    refresh()
    box.choice = lambda: (box.pick.currentData(), box.sound.isChecked())
    return box
