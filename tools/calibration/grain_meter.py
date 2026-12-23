"""Compare noise in two corresponding uniform film patches.

    python tools/calibration/grain_meter.py scan.png render.png --crop 320 160 256 256
    python tools/calibration/grain_meter.py scan.npy render.tif --json > measurement.json

Use the same pixel pitch, orientation, tone encoding and exposure in both
inputs. Select a flat region away from lettering, edges, dust and clipping.
Use native resolution without sharpening, denoising or lossy compression.
Crop coordinates are X Y WIDTH HEIGHT from the upper left after EXIF rotation.
Omit --crop for pre-cropped patches. Use 256x256 or larger where practical.
Inputs may be 8-bit RGB/grayscale PNG or TIFF, 16-bit grayscale PNG/TIFF,
or unsigned 8/16-bit NumPy arrays in HxW or HxWx3 RGB order. Convert a 16-bit
RGB scan to uint16 .npy with a depth-preserving decoder before measurement.

Each channel is independently detrended with a quadratic surface. Correlation
uses actual overlapping pixel pairs. X and Y lags refer to columns and rows.
The same grain pattern need not occur in both patches. Scanner noise, optics,
sampling, quantization and processing also contribute to the residual. These
are observed code-value statistics, not calibrated optical-density granularity.
Repeat on several independent patches at each exposure.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageOps

LAGS = (1, 2, 4, 8)
PAIRS = ((0, 1), (0, 2), (1, 2))


def load(path, crop):
    path = Path(path)
    if path.suffix.lower() == '.npy':
        source = np.load(path, mmap_mode='r', allow_pickle=False)
        if source.dtype.kind != 'u' or source.dtype.itemsize not in (1, 2):
            raise ValueError('NumPy samples must be uint8 or uint16')
        if source.ndim not in (2, 3) or source.ndim == 3 and source.shape[2] != 3:
            raise ValueError('Expected HxW or HxWx3 samples')
        size = source.shape[1], source.shape[0]
        bits = source.dtype.itemsize * 8
        area = region(size, crop)
        x, y, right, bottom = area
        data = source[y:bottom, x:right]
    else:
        with Image.open(path) as im:
            if im.format not in ('PNG', 'TIFF') or getattr(im, 'n_frames', 1) != 1:
                raise ValueError('Use a single lossless PNG, TIFF or .npy')
            if im.format == 'PNG':
                with path.open('rb') as stream:
                    bits = stream.read(25)[24]
            else:
                if im.tag_v2.get(259, 1) not in (1, 5, 8, 32946, 32773):
                    raise ValueError('Use an uncompressed or lossless LZW, Deflate or PackBits TIFF')
                bits = im.tag_v2.get(258, (1,))[0]
            if bits == 16 and im.mode == 'RGB':
                raise ValueError('Preserve 16-bit RGB precision by supplying a uint16 RGB .npy')
            if bits not in (8, 16) or im.mode not in ('L', 'RGB', 'I;16', 'I;16B', 'I;16L', 'I'):
                raise ValueError('Use unsigned grayscale or RGB without alpha')
            image = ImageOps.exif_transpose(im)
            size = image.size
            area = region(size, crop)
            data = np.asarray(image.crop(area))
            if data.min() < 0 or data.max() >= 2**bits:
                raise ValueError('Unexpected sample range')
    if data.ndim == 2:
        data = data[..., None]
    return size, area, bits, data.astype(np.float64)*(255./(2**bits-1))


def region(size, crop):
    x, y, w, h = crop if crop is not None else (0, 0, *size)
    if x < 0 or y < 0 or x+w > size[0] or y+h > size[1]:
        raise ValueError('Crop lies outside the source')
    if min(w, h) < 64 or max(w, h) > 2048:
        raise ValueError('Choose a patch 64 to 2048 pixels on each side using --crop')
    return x, y, x+w, y+h


def residual(a):
    # Orthogonal sampled polynomials on a rectangular grid. Retain only
    # terms of total degree <= 2 to avoid fitting out fine grain.
    def axis(length):
        v = np.linspace(-1, 1, length)
        q = v*v - np.mean(v*v)
        return (np.ones(length), v/np.linalg.norm(v)*np.sqrt(length),
                q/np.linalg.norm(q)*np.sqrt(length))
    ys, xs = axis(a.shape[0]), axis(a.shape[1])
    trend = np.zeros_like(a)
    for i, y in enumerate(ys):
        for x in xs[:3-i]:
            basis = y[:, None]*x
            trend += basis*np.mean(basis*a)
    return a-trend, float(np.ptp(trend))


def corr(a, b):
    a, b = a-a.mean(), b-b.mean()
    denom = np.sqrt(np.mean(a*a)*np.mean(b*b))
    if denom < 1e-14:
        return None
    return float(np.clip(np.mean(a*b)/denom, -1, 1))


def measure(patch):
    stats, planes = {}, []
    channels = 'RGB' if patch.shape[2] == 3 else 'Y'
    for label, values in zip(channels, np.moveaxis(patch, -1, 0)):
        clipped = np.mean((values <= 0) | (values >= 255))
        if clipped > .01:
            raise ValueError(f'{label} has {clipped:.1%} clipped pixels. Choose a patch below 1%')
        a, span = residual(values)
        rms = np.sqrt(np.mean(a*a))
        # Detect large gradients and remaining scene structure. Checks are
        # screening heuristics and cannot prove the patch contains only grain.
        cells = [block.mean() for row in np.array_split(a, 4) for block in np.array_split(row, 4, axis=1)]
        if span > 24 or np.std(cells) > max(1.5, .60*rms):
            raise ValueError(f'{label} has excessive shading or structure. Choose a more uniform patch')
        if rms < 1e-7:
            rms = 0.
            a.fill(0)
        stats[label] = dict(mean=float(values.mean()), rms=float(rms),
                            trend_span=span, clipped_fraction=float(clipped),
                            acf_x=[corr(a[:, :-k], a[:, k:]) for k in LAGS],
                            acf_y=[corr(a[:-k], a[k:]) for k in LAGS])
        planes.append(a)
    pairs = {'RGB'[i]+'RGB'[j]: corr(planes[i], planes[j]) for i, j in PAIRS} if len(planes)==3 else {}
    return dict(channels=stats, correlation=pairs)


def compare(reference, simulated, crop=None):
    inputs = []
    for path in (reference, simulated):
        try:
            size, box, bits, data = load(path, crop)
            info = measure(data)
            inputs.append((size, box, bits, info))
        except (ValueError, OSError, Image.DecompressionBombError) as exc:
            raise ValueError(f'{path} — {exc}') from exc
    (size, box, rb, ref), (size2, _, sb, sim) = inputs
    if size != size2:
        raise ValueError('Source dimensions differ. Supply aligned images at the same resolution')
    if ref['channels'].keys() != sim['channels'].keys():
        raise ValueError('Both inputs must use RGB or both grayscale')
    warnings = []
    if rb != sb:
        warnings.append('Bit depths differ. Quantization can change apparent grain.')
    changes = {}
    for ch, r in ref['channels'].items():
        s = sim['channels'][ch]
        if abs(r['mean']-s['mean']) > 5:
            warnings.append(f'{ch} mean differs by more than 5 levels. Match tones before fitting grain.')
        if not r['rms'] or not s['rms']:
            warnings.append(f'{ch} has a zero residual in at least one patch. Some metrics are undefined.')
        changes[ch] = dict(rms_delta=s['rms']-r['rms'],
                           rms_ratio=s['rms']/r['rms'] if r['rms'] else None)
    return dict(unit='0–255 equivalent code levels', box_xyxy=box, bit_depths=[rb, sb],
                lags_px=LAGS, reference=ref, simulated=sim, simulated_vs_reference=changes,
                warnings=warnings)


def summary(report):
    def fmt(v):
        return 'n/a' if v is None else f'{v:.3f}'
    print('Patch bounds', *report['box_xyxy'], ' / ', report['unit'])
    print('Autocorrelation lags in pixels', *report['lags_px'])
    for name in ('reference', 'simulated'):
        print(name.upper())
        for ch, values in report[name]['channels'].items():
            print(f"  {ch}  mean {values['mean']:.2f}  RMS {values['rms']:.3f}  trend span {values['trend_span']:.2f}")
            for axis in ('x', 'y'):
                print('     ACF', axis, ' '.join(fmt(v) for v in values['acf_'+axis]))
        for pair, value in report[name]['correlation'].items():
            print(f'  {pair}  correlation {fmt(value)}')
    print('SIMULATED VS REFERENCE')
    for ch, delta in report['simulated_vs_reference'].items():
        print(f"  {ch}  RMS delta {delta['rms_delta']:+.3f}  RMS ratio {fmt(delta['rms_ratio'])}")
    for warning in report['warnings']:
        print('Warning —', warning)
    print('Residuals include scanner and processing noise.')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('reference')
    parser.add_argument('simulated')
    parser.add_argument('--crop', nargs=4, type=int, metavar=('X', 'Y', 'WIDTH', 'HEIGHT'))
    parser.add_argument('--json', action='store_true', help='write machine-readable statistics to stdout')
    args = parser.parse_args()
    try:
        report = compare(args.reference, args.simulated, args.crop)
    except ValueError as error:
        parser.error(str(error))
    if args.json:
        print(json.dumps(report, indent=2, allow_nan=False))
    else:
        summary(report)


if __name__ == '__main__':
    main()
