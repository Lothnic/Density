"""Measure Gold 200 chart, flat-field and bright-edge captures. See docs/gold-lab.md."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
from scipy.signal import fftconvolve

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import fit_profile
import gold_physics as gold
import grain_meter
import patches
import rawdev


def digest(path):
    with path.open('rb') as f:
        h = hashlib.sha256()
        for chunk in iter(lambda: f.read(1024 * 1024), b''):
            h.update(chunk)
    return h.hexdigest()


def number(x, low, high):
    if type(x) not in (float, int) or not low <= x <= high:
        raise ValueError(f'Expected a number in [{low}, {high}], received {x!r}')
    return x


def label(x):
    if not isinstance(x, str) or not x.strip():
        raise ValueError('Empty or invalid label')
    return x.strip()


def swatches(path, frame, role):
    """Median of each cell, linear sRGB for camera input and code values for positives."""
    raw = rawdev.is_raw(path)
    if raw:
        if role != 'input':
            raise ValueError('Only the camera input may be RAW')
        rgb, matrix = rawdev.develop(str(path), path.stat().st_mtime_ns)
        rawdev.develop.cache_clear()
        scale = 65535
    elif path.suffix.lower() == '.npy':
        rgb = np.load(path, mmap_mode='r', allow_pickle=False)
        if rgb.dtype.kind != 'u' or rgb.dtype.itemsize not in (1, 2) or rgb.ndim != 3 or rgb.shape[2] != 3:
            raise ValueError('Charts require uint8/uint16 RGB .npy')
        scale = np.iinfo(rgb.dtype).max
    else:
        rgb = patches._srgb(path)
        scale = 255

    height, width = rgb.shape[:2]
    x, y, w, h = frame.get(role + '_box', [0, 0, width, height])
    rows, cols = frame.get('grid', [4, 6])
    if (any(type(i) is not int for i in (x, y, w, h, rows, cols))
            or min(x, y) < 0 or x+w > width or y+h > height or min(rows, cols) < 1
            or w < 8*cols or h < 8*rows):
        raise ValueError(f'{role} needs a valid chart box with at least 8 × 8 pixels per cell')
    xs = list(patches._spans(w, cols, .25))
    crop = rgb[y:y+h, x:x+w]
    samples, clipped = [], []
    for sy in patches._spans(h, rows, .25):
        for sx in xs:
            cell = crop[sy, sx]
            clipped.append(float(np.any((cell == 0) | (cell == scale), axis=2).mean()))
            cell = cell.astype(np.float64) / scale
            if raw:
                cell = np.maximum(0, cell @ matrix.T)
            samples.append(np.median(cell, axis=(0, 1)))
    samples = np.array(samples)
    if not np.isfinite(samples).all():
        raise ValueError(f'Nonfinite channel in {path}')
    if not raw and role == 'input':
        samples = gold.decode(samples)
    return samples, clipped


def density(path, pitch):
    """Transmission-domain circular aperture, then log density. No scanner deconvolution."""
    _, _, bits, data = grain_meter.load(path, None)
    if bits != 16 or np.any((data <= 0) | (data >= 255)):
        raise ValueError('Transmission requires unclipped, black/white-normalized 16-bit samples')
    if not 0.1 <= pitch <= 8:
        raise ValueError('Transmission requires 0.1–8 µm per pixel')
    radius = 24 / pitch
    r = int(np.ceil(radius))
    if min(data.shape[:2]) < max(64, 12*r):
        raise ValueError('Transmission patch must span at least six aperture diameters')
    # Subpixel coverage at the rim of the 48 µm diameter circular aperture.
    y, x = np.ogrid[-r:r+1, -r:r+1]
    offsets = (np.arange(8) + .5) / 8 - .5
    mask = sum(((x+i)**2 + (y+j)**2 <= radius**2).astype(float) for i in offsets for j in offsets)
    result = {}
    for name, plane in zip('RGB' if data.shape[-1] == 3 else 'Y', data.transpose(2, 0, 1)):
        d = -np.log10(fftconvolve(plane/255, mask/mask.sum(), mode='valid'))
        residual, span = grain_meter.residual(d)
        result[name] = dict(mean_density=float(d.mean()), trend_span_density=span,
                            rms48_x1000=float(residual.std()*1000))
    return result


def edge(path, pitch, cut):
    """Bright left, dark right. Integrate the normalized dark-side excess in linear light."""
    _, _, _, data = grain_meter.load(path, None)
    width = data.shape[1]
    if data.shape[2] != 3 or type(cut) is not int or not 16 <= cut <= width-32:
        raise ValueError('Supply a vertical RGB edge with >=16 bright and >=32 dark columns')
    profile = np.median(gold.decode(data/255), axis=0)
    bright = np.median(profile[:cut//2], axis=0)
    dark = np.median(profile[width-(width-cut)//4:], axis=0)
    if np.any(bright-dark < .1):
        raise ValueError('Edge needs clear bright-to-dark contrast in each channel')
    tail = (profile[cut:] - dark) / (bright-dark)
    return dict(bright=bright.tolist(), dark=dark.tolist(), normalized_tail_rgb=tail.tolist(),
                signed_area_um=(pitch * tail.sum(axis=0)).tolist(),
                clipped_fraction=float(np.mean((data == 0) | (data == 255))))


def spatial(frame, paths):
    kind = frame['kind']
    pitch = number(frame['pitch_um'], .1, 100)
    if kind == 'transmission':
        return density(paths['scan'], pitch)
    if kind == 'grain':
        return grain_meter.compare(paths['scan'], paths['render'])
    if kind == 'edge':
        profiles = {role: edge(path, pitch, frame['edge_x']) for role, path in paths.items()}
        if len({len(p['normalized_tail_rgb']) for p in profiles.values()}) != 1:
            raise ValueError('Edge patches must have matched widths')
        return profiles
    raise ValueError(f'Unknown measurement {kind}')


def average(charts, errors):
    """Equal rolls, equal frames in a roll, equal patches within a frame."""
    rolls = {}
    for chart, score in zip(charts, errors):
        rolls.setdefault(chart['roll'], []).append(score)
    return float(np.mean([np.mean(scores) for scores in rolls.values()]))


def prediction(chart, offset):
    return gold.colour(chart['input'], ev=chart['ev'] + offset, kelvin=chart['kelvin'])


def score(charts, frozen):
    def loss(offset):
        return average(charts, [fit_profile.metrics(prediction(c, offset), c['scan'])['mean']
                                for c in charts])

    # Tenths of a stop, the same increments as the desktop exposure slider.
    offset = (number(frozen['offset_ev'], -2, 2) if frozen is not None
              else min(range(-20, 21), key=lambda n: (loss(n/10), abs(n))) / 10)
    for c in charts:
        estimates = dict(digital=gold.encode(c['input']), nominal=prediction(c, 0),
                         calibrated=prediction(c, offset))
        if 'render' in c:
            estimates['render'] = c['render']
        c['metrics'] = {name: fit_profile.metrics(rgb, c['scan']) for name, rgb in estimates.items()}
        c['patch_delta_e76'] = {name: np.linalg.norm(fit_profile.lab_d65(rgb) -
                                fit_profile.lab_d65(c['scan']), axis=1).tolist()
                                for name, rgb in estimates.items()}
        c['calibrated_srgb'] = estimates['calibrated'].tolist()
        c['scan_srgb'] = c.pop('scan').tolist()
        c['input_linear'] = c.pop('input').tolist()
        c.pop('render', None)
    common = set.intersection(*(set(c['metrics']) for c in charts))
    means = {name: average(charts, [c['metrics'][name]['mean'] for c in charts])
             for name in sorted(common)}
    return offset, means


def measure(manifest, calibration=None):
    manifest = Path(manifest)
    spec = json.loads(manifest.read_text(encoding='utf-8'))
    protocol = label(spec['protocol'])
    stage = 'fit' if calibration is None else 'holdout'
    if spec['stage'] != stage:
        raise ValueError('Use --holdout FIT_REPORT for a holdout manifest only')
    model = {name: digest(ROOT / name) for name in ('gold_physics.py', 'rawdev.py', 'fit_profile.py',
                                                    'grain_meter.py', 'patches.py', 'tools/gold_lab.py')}
    frozen, excluded_rolls, excluded_files = None, set(), set()
    if calibration is not None:
        frozen = json.loads(Path(calibration).read_text(encoding='utf-8'))
        if frozen['stage'] != 'fit' or frozen['protocol'] != protocol or frozen['model_sha256'] != model:
            raise ValueError('Use a fit report from the same protocol and model revision')
        excluded_rolls = {f['roll'].casefold() for f in frozen['frames']}
        excluded_files = {h for f in frozen['frames'] for key, h in f['files_sha256'].items()
                          if key != 'render'}

    charts, frames, ids, chart_scans = [], [], set(), set()
    roles = dict(chart=['input', 'scan'], grain=['scan', 'render'],
                 transmission=['scan'], edge=['scan', 'render'])
    for f in spec['frames']:
        name, roll, kind = label(f['id']), label(f['roll']), label(f['kind'])
        if name in ids or roll.casefold() in excluded_rolls:
            raise ValueError(f'{name}: duplicate frame ID or reused calibration roll')
        ids.add(name)
        if kind not in roles:
            raise ValueError(f'{name}: unknown frame kind {kind}')
        required = roles[kind] + (['render'] if kind == 'chart' and 'render' in f else [])
        paths = {key: manifest.parent / label(f[key]) for key in required}
        hashes = {key: digest(path) for key, path in paths.items()}
        if hashes.get('render') == hashes['scan']:
            raise ValueError(f'{name}: simulated output must differ from the reference file')
        if excluded_files.intersection(hashes.values()):
            raise ValueError(f'{name}: file already present in calibration data')
        result = dict(id=name, roll=roll, kind=kind, files_sha256=hashes,
                      ev=number(f['ev'], -8, 8))
        if kind == 'chart':
            if hashes['scan'] == hashes['input']:
                raise ValueError(f'{name}: input and scan must be separate captures')
            scan_id = hashes['scan'], tuple(f.get('scan_box', ()))
            if scan_id in chart_scans:
                raise ValueError(f'{name}: repeated scan patch')
            chart_scans.add(scan_id)
            result['kelvin'] = number(f['kelvin'], 2800, 9000)
            result['clipped_fraction_by_patch'] = {}
            for key, path in paths.items():
                result[key], clipped = swatches(path, f, key)
                result['clipped_fraction_by_patch'][key] = clipped
            charts.append(result)
        else:
            result['pitch_um'] = f['pitch_um']
            result['measurement'] = spatial(f, paths)
        frames.append(result)
    if not charts:
        raise ValueError('At least one paired chart is required')
    offset, means = score(charts, frozen)
    return dict(stage=stage, protocol=protocol,
                manifest_sha256=digest(manifest), model_sha256=model,
                calibration_sha256=digest(Path(calibration)) if frozen is not None else None,
                offset_ev=offset, at_limit=abs(offset) == 2, mean_delta_e76=means, frames=frames)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('manifest', type=Path)
    parser.add_argument('--holdout', type=Path, metavar='FIT_REPORT',
                        help='Evaluate an independent manifest with frozen calibration')
    parser.add_argument('-o', '--output', type=Path, required=True)
    args = parser.parse_args()
    try:
        report = measure(args.manifest, args.holdout)
        payload = json.dumps(report, allow_nan=False, indent=2)
        with args.output.open('x', encoding='utf-8') as out:
            out.write(payload + '\n')
    except (ValueError, KeyError, TypeError, OSError) as exc:
        parser.error(str(exc))
    print(report['stage'], 'EV correction', report['offset_ev'], 'mean ΔE76', report['mean_delta_e76'])


if __name__ == '__main__':
    main()
