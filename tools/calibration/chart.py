"""Reproduce the numerical SDR test fixture shipped with the application."""
import colorsys
from pathlib import Path
import numpy as np
from PIL import Image,ImageDraw,ImageFont

def chart():
    im=Image.new('RGB',(1600,1100),'#111518')
    d=ImageDraw.Draw(im)
    def text(x,y,label,n=25,color='#e2e3dd'):
        d.text((x,y),label,fill=color,font=ImageFont.truetype('DejaVuSansMono.ttf',n))
    text(68,50,'LUMEN   /   01',32,'#f6c788')
    text(1160,55,'SDR    •    RGB  8 BIT')
    d.line((68,120,1532,120),fill='#666961',width=2)
    # Evenly spaced input code values. Dark to bright in 16 discrete steps.
    for i in range(16):
        a=68+i*92
        d.rectangle((a,166,a+82,290),fill=(i*17,)*3,outline='#424443')
        text(a+15,304,f'{i*17:03d}',24)
    # A continuous value ramp over the hue circle with neutral black & white.
    row=np.array([colorsys.hsv_to_rgb(i/1464,.81,1) for i in range(1464)])
    values=np.linspace(0,1,223)[:,None,None]
    strip=np.where(values<.5,2*values*row,row+2*(values-.5)*(1-row))
    im.paste(Image.fromarray(np.rint(255*strip).astype('uint8')),(68,376))
    for i,c in enumerate(['#ddaa8d','#9e6854','#5e3933','#bfc9c0','#667874','#2f4845']):
        d.rectangle((68+(i%3)*165,655+(i//3)*138,219+(i%3)*165,780+(i//3)*138),fill=c)
    text(68,961,'COLOUR PATCHES',24)
    # Siemens star and isolated point lights for evaluating detail and glow.
    y,x=np.mgrid[-144:144,-144:144]
    v=np.where(np.hypot(x,y)<=138,np.where(np.sin(np.arctan2(y,x)*36)>0,244,11),19)
    im.paste(Image.fromarray(v.astype('uint8')).convert('RGB'),(656,645))
    text(675,961,'RADIAL DETAIL',24)
    d.rectangle((1046,655,1531,918),fill=(0,0,0))
    for i,r in enumerate([2,6,15,39]):
        x=1110+116*i
        d.ellipse((x-r,785-r,x+r,785+r),fill='white')
    text(1046,961,'HIGHLIGHT SPREAD',24)
    d.line((68,1030,1532,1030),fill='#666961',width=2)
    return im

if __name__=='__main__':
    chart().save(Path(__file__).resolve().parents[2]/'Test_chart.png')
