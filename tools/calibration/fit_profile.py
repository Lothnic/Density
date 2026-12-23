"""Fit a 33³ sRGB film profile from paired chart measurements.

Usage
    python tools/calibration/fit_profile.py patches.csv MyRoll.cube
    python tools/calibration/fit_profile.py patches.csv MyRoll.cube --ridge 0.004

Use the following CSV header and one row per matched patch. The example rows
illustrate the format. A real fit needs at least 12 distinct training colors,
spanning all three channels, and at least one separate test color.

split,input_r,input_g,input_b,target_r,target_g,target_b
train,113.2,80,57,121,84,61
test,72,117,188,78,118,183

Measure corresponding patch interiors on your own reference photo and positive
film scan under matched illumination. Both images must already be sRGB. Use
averages in 0–255 code values, including decimals if available. Keep scanner
settings fixed across the chart. Include neutrals and saturated colors across
the exposure range. Reserve independent colors or chart captures for testing.
The same input RGB triplet cannot appear on both sides of the split.

A ridge-regularized quadratic estimates the change from input to target in sRGB
code space. The correction fades smoothly toward identity far from measured
colors. Validation samples the resulting trilinear LUT on test patches and
compares it with passing input colors through unchanged. Reported Delta E is
CIE76 in D65-referenced Lab. Tune on separate training data, as repeated tuning
on the test set makes the reported error optimistic.

This captures an overall color transform for this capture and scan workflow.
It cannot identify film chemistry, infer unmeasured spectral responses, or
model grain, halation and other spatial effects. Sparse patches or mismatched
lighting can produce poor fits even if training errors are small.
"""
import argparse
import csv
import os
from pathlib import Path
import tempfile

import numpy as np
from scipy.spatial import cKDTree

from lutio import save_cube, publish
from stocks import sample


COLUMNS = ('split', 'input_r', 'input_g', 'input_b', 'target_r', 'target_g', 'target_b')


def read_patches(path):
    """Return train inputs, train targets, test inputs, test targets in [0, 1]."""
    groups = {'train': [], 'test': []}
    with Path(path).open(encoding='utf-8-sig', newline='') as source:
        reader = csv.DictReader(source, strict=True)
        names = reader.fieldnames or []
        if len(names) != len(COLUMNS) or set(names) != set(COLUMNS):
            raise ValueError('CSV needs these columns: ' + ','.join(COLUMNS))
        for row in reader:
            which = (row['split'] or '').strip().lower()
            if which not in groups or None in row:
                raise ValueError(f'Line {reader.line_num} needs train or test and six patch values')
            try:
                values = [float(row[k]) for k in COLUMNS[1:]]
            except (TypeError, ValueError) as exc:
                raise ValueError(f'Line {reader.line_num} needs six numeric patch values') from exc
            if not all(0 <= v <= 255 for v in values):
                raise ValueError(f'Line {reader.line_num} requires finite sRGB values from 0 to 255')
            groups[which].append(values)
    train = {tuple(pair[:3]) for pair in groups['train']}
    test = {tuple(pair[:3]) for pair in groups['test']}
    if len(train) < 12 or not test:
        raise ValueError('Supply at least 12 distinct training colors and one held-out test color')
    if train & test:
        raise ValueError('The same input RGB appears in train and test')
    a, b = (np.asarray(groups[key], dtype=np.float64) / 255 for key in ('train', 'test'))
    if np.linalg.matrix_rank(a[:, :3] - a[:, :3].mean(axis=0)) < 3:
        raise ValueError('Training colors must span all three RGB dimensions')
    return a[:, :3], a[:, 3:], b[:, :3], b[:, 3:]


def _basis(rgb):
    r, g, b = (rgb * 2 - 1).T
    return np.column_stack((np.ones_like(r), r, g, b, r*r, g*g, b*b, r*g, r*b, g*b))


def fit_cube(x, target, ridge=.002):
    """Fit against training pairs only. Return a normalized [B,G,R,3] array."""
    if not np.isfinite(ridge) or ridge <= 0:
        raise ValueError('Ridge must be positive and finite')
    design = _basis(x)
    # Penalize curvature more strongly than a global offset or color matrix.
    penalty = np.diag([.1] + [1.] * 3 + [4.] * 6)
    coefficients = np.linalg.solve(design.T @ design / len(x) + ridge * penalty,
                                   design.T @ (target - x) / len(x))
    grid = np.indices((33, 33, 33), dtype=np.float64)[::-1].reshape(3, -1).T / 32
    distances, _ = cKDTree(x).query(grid)
    # Full correction within 0.25 RGB units, with a smooth tail of width 0.35.
    weight = np.exp(-(np.maximum(distances - .25, 0) / .35)**2)
    adjusted = grid + weight[:, None] * (_basis(grid) @ coefficients)
    return np.clip(adjusted, 0, 1).reshape(33, 33, 33, 3).astype(np.float32)


def lab_d65(rgb):
    """Convert normalized sRGB to CIELAB under the sRGB D65 white point."""
    rgb = np.asarray(rgb, dtype=np.float64)
    linear = np.where(rgb <= .04045, rgb / 12.92, ((rgb + .055) / 1.055)**2.4)
    matrix = np.array([[.4124564, .3575761, .1804375],
                       [.2126729, .7151522, .0721750],
                       [.0193339, .1191920, .9503041]])
    xyz = (linear @ matrix.T) / [.95047, 1., 1.08883]
    d = 6 / 29
    f = np.where(xyz > d**3, np.cbrt(xyz), xyz / (3*d*d) + 4/29)
    x, y, z = np.moveaxis(f, -1, 0)
    return np.stack([116*y - 16, 500*(x-y), 200*(y-z)], axis=-1)


def metrics(actual, target):
    delta = np.linalg.norm(lab_d65(actual) - lab_d65(target), axis=-1)
    return dict(rmse=float(np.sqrt(np.mean((actual-target)**2)) * 255),
                mean=float(delta.mean()), median=float(np.median(delta)),
                p95=float(np.percentile(delta, 95)), maximum=float(delta.max()))


def fit_file(csv_path, output_path, ridge=.002):
    """Publish the profile only to a new path. Return held-out metrics."""
    output = Path(output_path).absolute()
    if output.suffix.lower() != '.cube':
        raise ValueError('Choose a .cube output path')
    if os.path.lexists(output):
        raise FileExistsError(f'Choose a new output path. {output} already exists.')
    x, target, test, truth = read_patches(csv_path)
    cube = fit_cube(x, target, ridge)
    report = dict(train=len(x), test=len(test), baseline=metrics(test, truth),
                  fitted=metrics(sample(cube, test), truth))
    # Publish only a complete file. publish also refuses concurrent overwrites.
    with tempfile.TemporaryDirectory(dir=output.parent) as folder:
        tmp = Path(folder) / output.name
        save_cube(tmp, cube)
        publish(tmp, output)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('csv_path', type=Path)
    parser.add_argument('output_path', type=Path)
    parser.add_argument('--ridge', type=float, default=.002, help='positive regularization strength (default 0.002)')
    args = parser.parse_args()
    try:
        report = fit_file(args.csv_path, args.output_path, args.ridge)
    except (OSError, csv.Error, ValueError, np.linalg.LinAlgError) as exc:
        parser.error(str(exc))
    print(f"Training patches {report['train']}    Held-out patches {report['test']}")
    print('Held-out RGB RMSE in 8-bit levels and Delta E 76 in CIELAB D65')
    print('              RMSE     mean   median      p95      max')
    for key in ('baseline', 'fitted'):
        print(f"{key:10s} {report[key]['rmse']:7.3f} {report[key]['mean']:8.3f}"
              f" {report[key]['median']:8.3f} {report[key]['p95']:8.3f} {report[key]['maximum']:8.3f}")
    if report['fitted']['mean'] >= report['baseline']['mean']:
        print('Warning. The profile did not reduce held-out mean Delta E. Check the matched patches.')
    print(f'Saved 33³ sRGB profile to {args.output_path}')


if __name__ == '__main__':
    main()
