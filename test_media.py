"""High-bit-depth stills and publishing on filesystems without hard links."""
import os,errno,tempfile
from pathlib import Path
from unittest import mock
import numpy as np
from PIL import Image
import media,lutio
with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    ramp=np.linspace(0,65535,256).astype('uint16')[None].repeat(4,0)
    Image.fromarray(ramp).save(d/'grey16.png')
    Image.fromarray(np.linspace(0,1,256,dtype='f')[None].repeat(4,0)).save(d/'grey.tif')
    for name in ['grey16.png','grey.tif']:
        row=np.asarray(media.Media(d/name).photo)[0,:,0].astype(int)
        assert row[0]<=1 and row[-1]>=254 and np.all(np.diff(row)>=0),(name,row[::32])
    (d/'a').write_text('done')
    with mock.patch('os.link',side_effect=OSError(errno.EPERM,'no hard links')):
        lutio.publish(d/'a',d/'b')
    assert (d/'b').read_text()=='done' and not (d/'a').exists()
    (d/'c').write_text('new')
    try:lutio.publish(d/'c',d/'b')
    except FileExistsError:pass
    else:raise AssertionError('overwrote existing output')
    with mock.patch('os.link',side_effect=OSError(errno.EPERM,'no hard links')):
        try:lutio.publish(d/'c',d/'b')
        except FileExistsError:pass
        else:raise AssertionError('fallback overwrote existing output')
    assert (d/'b').read_text()=='done'
print('PASS 16-bit and float greyscale stills, hard-link fallback, no overwrite')
