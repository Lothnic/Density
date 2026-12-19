import numpy as np
from PIL import Image
from tube import Target
from engine import defaults
a=Target();r=[]
for i in range(160):
    frame=np.zeros((64,128,3),dtype=np.uint8)
    if i<10:frame[25:38,10+8*i:28+8*i]=255
    out=a.read(Image.fromarray(frame),defaults)
    r.append(out.getpixel((25,30))[0])
assert r[1]>r[10]>r[35]>r[150] and r[150]<10
assert Target().read(Image.fromarray(frame),defaults).getbbox() is None
print('PASS charge decay and new source reset',r[1],r[10],r[35],r[150])
