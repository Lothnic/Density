import json, subprocess as sp, os, tempfile
from fractions import Fraction
from contextlib import closing, suppress
from pathlib import Path
import numpy as np
from PIL import Image,ImageOps
from engine import render
import temporal
import filmlab
from lutio import publish
from portable import tool
from keyframes import evaluate
import rawdev
import colour
import stills
import vcodec
from vcodec import VIDEO as _VIDEO


def nvenc_available(size=(320, 180), fps=24):
    """Require a real H.264 packet. FFmpeg can list NVENC without a usable driver."""
    w, h = (d + d % 2 for d in size)
    cmd = [tool('ffmpeg'), '-v', 'error', '-nostdin', '-f', 'lavfi', '-i',
           f'color=black:size={w}x{h}:rate={fps}', '-frames:v', '1',
           *_VIDEO['nvenc'], '-pix_fmt', 'yuv420p', '-f', 'h264', 'pipe:1']
    try:
        result = sp.run(cmd, stdout=sp.PIPE, stderr=sp.DEVNULL, timeout=8)
    except (OSError, sp.TimeoutExpired):
        return False
    return result.returncode == 0 and bool(result.stdout)


def _encoders(size, fps, encoder=None):
    mode = os.environ.get('LUMEN_ENCODER', 'x264') if encoder is None else encoder
    mode = mode.strip().lower()
    if mode in vcodec.CODECS and mode not in ('auto', 'nvenc', 'x264'):
        return vcodec.candidates(mode, size, fps)
    if mode == 'x264':
        return ['x264']
    if mode not in ('auto', 'nvenc'):
        raise ValueError('LUMEN_ENCODER must be one of '+', '.join(vcodec.CODECS))
    if nvenc_available(size, fps):
        return ['nvenc', 'x264'] if mode == 'auto' else ['nvenc']
    if mode == 'nvenc':
        raise ValueError('NVENC probe failed for this clip. Check FFmpeg and the NVIDIA driver or use LUMEN_ENCODER=auto.')
    return ['x264']


class _EncoderError(ValueError):
    """Only encoder failures should trigger a software retry."""


def _rgb8(im):
    """convert('RGB') clips high-bit-depth grey (I;16, I, F) to 0..255. Scale it first."""
    if im.mode in ('I;16','I;16B','I;16L','I'):
        a=np.asarray(im,dtype=np.int64)
        # 'I' is usually 16-bit data in a 32-bit container.
        im=Image.fromarray((np.clip(a,0,65535)>>8).astype('uint8'))
    elif im.mode=='F':
        im=Image.fromarray((np.nan_to_num(np.clip(np.asarray(im),0,1))*255+.5).astype('uint8'))
    return im.convert('RGB')


class Media:
    def __init__(self,path):
        self.path=str(Path(path).resolve())
        self.duration=0
        self.last_encoder=self.last_output=None
        try:
            if rawdev.is_raw(path):self.photo=rawdev.load(path)
            else:
                with Image.open(path) as im:self.photo=_rgb8(ImageOps.exif_transpose(im))
            self.size=self.photo.size
        except Image.UnidentifiedImageError:
            self.photo=None
            d=json.loads(sp.check_output([tool('ffprobe'),'-v','error','-of','json','-show_streams','-show_format',self.path]))
            v=next(s for s in d['streams'] if s['codec_type']=='video' and not s.get('disposition',{}).get('attached_pic'))
            self.duration=float(v.get('duration') or d['format']['duration'])
            self.fps=Fraction(v['avg_frame_rate'] if v['avg_frame_rate']!='0/0' else v['r_frame_rate']).limit_denominator(1001)
            if not 0<self.fps<=240 or not self.duration>0:raise ValueError('Invalid clip timing')
            self.size=(v['width'],v['height'])
            self.audio=any(s['codec_type']=='audio' for s in d['streams'])
            if any(int(s.get('rotation',0))%180 for s in v.get('side_data_list',[])): self.size=self.size[::-1]
    def frames(self,start,end,width=0,rate=None):
        fps=rate or self.fps
        w,h=self.size
        if width:
            f=min(1,width/max(w,h));w,h=max(1,round(w*f)),max(1,round(h*f))
        cmd=[tool('ffmpeg'),'-loglevel','error','-nostdin','-ss',str(start),'-i',self.path,'-t',str(end-start),'-map','0:V:0','-vf',f'fps={fps},scale={w}:{h}','-pix_fmt','rgb24','-f','rawvideo','pipe:1']
        proc=sp.Popen(cmd,stdout=sp.PIPE)
        try:
            while True:
                data=proc.stdout.read(w*h*3)
                if not data:break
                yield Image.frombytes('RGB',(w,h),data)
            if proc.wait():raise ValueError('Video decoding failed')
        finally:
            if proc.poll() is None:proc.kill()
            proc.stdout.close()
            proc.wait()
    def _encode(self,tmp,p,start,end,codec,progress,cancel,keys=None,audio=True):
        w,h=self.size
        cmd=[tool('ffmpeg'),'-loglevel','error','-nostdin','-f','rawvideo','-pix_fmt','rgb24',
             '-s',f'{w}x{h}','-r',str(self.fps),'-i','pipe:0',
             *(['-ss',str(start),'-t',str(end-start),'-i',self.path] if audio else []),
             '-map','0:v',*(['-map','1:a:0?'] if audio else []),'-vf','pad=ceil(iw/2)*2:ceil(ih/2)*2'+colour.video_filter(p),
             *_VIDEO[codec],'-pix_fmt',vcodec.PIX[codec][0],*vcodec.audio_args(codec),'-movflags','+faststart',str(tmp)]
        from tube import Target
        tube=Target() if p.get('Renderer')==2 else None
        enc=sp.Popen(cmd,stdin=sp.PIPE)
        n=0
        try:
            with closing(self.frames(start,end)) as frames:
                held=None
                for n,im in enumerate(frames,1):
                    if cancel():return False
                    q=evaluate(p,keys or {},start+(n-1)/float(self.fps))
                    # One film exposure is rendered once and held across the output frames it spans.
                    e=temporal.exposure(round(start*float(self.fps))+n-1,self.fps,q)
                    if tube:rgb=colour.to_output(tube.read(im,q,1/float(self.fps)),q).tobytes()
                    elif e!=held:rgb,held=colour.to_output(render(im,q,e),q).tobytes(),e
                    try:
                        enc.stdin.write(rgb)
                    except BrokenPipeError as exc:
                        raise _EncoderError(f'{codec} encoder stopped during export') from exc
                    progress(min(99,int(100*n/float(self.fps)/(end-start))))
            try:
                enc.stdin.close()
            except BrokenPipeError as exc:
                raise _EncoderError(f'{codec} encoder stopped during finalization') from exc
            if not n:raise ValueError('The selected range contains no frames')
            if enc.wait():raise _EncoderError(f'{codec} could not encode the selected range')
            return True
        finally:
            if enc.poll() is None:enc.kill()
            enc.wait()
            with suppress(BrokenPipeError):enc.stdin.close()

    def export(self,path,p,start=0,end=None,progress=lambda v:None,cancel=lambda:False,encoder=None,keys=None,audio=True):
        # Bypass wins over keyframes, as in the preview: drop keys of bypassed modules.
        keys={k:v for k,v in (keys or {}).items() if k not in filmlab.bypassed(p)}
        p=filmlab.effective(p)
        target=Path(path).resolve()
        if target.exists():raise ValueError('Choose a new output filename')
        self.last_encoder=self.last_output=None
        if cancel():return
        if not self.photo and stills.ext(target) in stills.SEQUENCE:
            self.last_output=stills.sequence(self,target,p,start,self.duration if end is None else end,progress,cancel,keys) or None
            return
        with tempfile.TemporaryDirectory(dir=target.parent) as folder:
            tmp=Path(folder)/target.name
            codec=None
            if self.photo:
                stills.save(tmp,self.photo,evaluate(p,keys or {},0))
            else:
                end=self.duration if end is None else end
                previous=-1
                def report(value):
                    nonlocal previous
                    if value>previous:
                        previous=value
                        progress(value)
                candidates=_encoders(self.size,self.fps,encoder)
                for codec in candidates:
                    if cancel():return
                    try:
                        if not self._encode(tmp,p,start,end,codec,report,cancel,keys,audio):return
                    except _EncoderError:
                        if cancel():return
                        if codec == candidates[-1]:raise
                        # A device can become busy or disappear after a successful probe.
                        # Restart from the original trim and discard the incomplete MP4.
                        tmp.unlink(missing_ok=True)
                    else:
                        break
            if not cancel():
                publish(tmp,target)
                self.last_encoder,self.last_output=codec,target
                progress(100)
