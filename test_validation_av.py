"""A/V sync of exported MP4s at the start and end of the range, for a rotated and a VFR clip.
Each source flashes white with a simultaneous 1 kHz beep at 0.3 s and 1.6 s."""
import json, subprocess as sp
from pathlib import Path
from tempfile import TemporaryDirectory
import numpy as np
from engine import defaults, looks
from media import Media

FLASHES = (.3, 1.6)
VIDEO = ("color=black:s=160x96:r=30:d=2,drawbox=w=iw:h=ih:color=white:t=fill:"
         "enable='between(t,0.3,0.4)+between(t,1.6,1.7)'")
AUDIO = "aevalsrc='(between(t,0.3,0.4)+between(t,1.6,1.7))*sin(2*PI*1000*t)':s=48000:d=2"
grade = defaults | looks['Kodak Gold 200'] | dict(Grain=20, Halation=40)


def ffmpeg(*args):
    sp.run(['ffmpeg', '-v', 'error', '-nostdin', *args], check=True)


def onsets(path, start):
    """Times of the first flash frame and the first beep sample in each half of the output."""
    info = json.loads(sp.check_output(['ffprobe', '-v', 'error', '-of', 'json', '-show_streams',
                                       '-show_entries', 'frame=pts_time', '-select_streams', 'v', str(path)]))
    v = info['streams'][0]
    w, h = v['width'], v['height']
    pts = np.array([float(f['pts_time']) for f in info['frames']])
    luma = np.frombuffer(sp.check_output(['ffmpeg', '-v', 'error', '-i', str(path), '-f', 'rawvideo',
                                          '-pix_fmt', 'gray', 'pipe:1']), np.uint8).reshape(-1, h*w).mean(1)
    pcm = np.abs(np.frombuffer(sp.check_output(['ffmpeg', '-v', 'error', '-i', str(path), '-vn', '-ac', '1',
                                                '-ar', '48000', '-f', 's16le', 'pipe:1']), '<i2').astype(int))
    assert len(luma) == len(pts)
    found = []
    for flash in FLASHES:
        t = flash-start
        lit = pts[(luma > 128) & (np.abs(pts-t) < .3)]
        first = max(0, round((t-.25)*48000))
        found.append((lit[0], (np.flatnonzero(pcm[first:] > 8000)[0]+first)/48000))
    return (w, h), pts, len(pcm)/48000, found


with TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    ffmpeg('-f', 'lavfi', '-i', VIDEO, '-f', 'lavfi', '-i', AUDIO, '-c:v', 'libx264', '-c:a', 'aac',
           '-shortest', str(tmp/'base.mp4'))
    ffmpeg('-display_rotation', '90', '-i', str(tmp/'base.mp4'), '-c', 'copy', str(tmp/'rotated.mp4'))
    # Variable frame rate: 30 fps for the first second, then 10 fps.
    ffmpeg('-f', 'lavfi', '-i', VIDEO, '-f', 'lavfi', '-i', AUDIO, '-vf', "select='lt(t,1)+not(mod(n,3))'",
           '-fps_mode', 'vfr', '-c:v', 'libx264', '-c:a', 'aac', str(tmp/'vfr.mp4'))
    for name, size in [('rotated', (96, 160)), ('vfr', (160, 96))]:
        src = Media(tmp/f'{name}.mp4')
        assert src.size == size, (name, src.size)
        for start, end in [(0, src.duration), (.2, 1.75)]:
            out = tmp/f'{name}_{start}.mp4'
            src.export(out, grade, start, end)
            dims, pts, audio, found = onsets(out, start)
            frame = 1/float(src.fps)
            assert dims == size, (name, dims)
            # Start: first frame at zero. End: video and audio both span the requested range.
            assert pts[0] == 0 and abs(pts[-1]+frame-(end-start)) <= frame+.001, (name, start, pts[-1])
            assert abs(audio-(end-start)) <= .03, (name, start, audio)
            for flash, (lit, beep) in zip(FLASHES, found):
                assert abs(lit-beep) <= frame+.005, (name, start, flash, lit, beep)
                assert abs(beep-(flash-start)) <= .005, (name, start, flash, beep)
print('PASS A/V sync at start and end for rotated and variable-frame-rate clips, full and trimmed')
