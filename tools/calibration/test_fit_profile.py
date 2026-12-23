"""Synthetic chart checks. These numbers measure software behavior only."""
import csv
from itertools import product
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import sys

import numpy as np
import fit_profile as fp


def write(path, rows):
    with path.open('w', encoding='utf-8', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(fp.COLUMNS)
        writer.writerows(rows)


def example():
    # Independent off-grid test points and a known warm, mildly nonlinear curve.
    train = np.array(list(product(np.linspace(0, 1, 5), repeat=3)))
    test = np.random.default_rng(42).uniform(low=.05, high=.95, size=(60, 3))
    rows = []
    for split, x in [('train', train), ('test', test)]:
        r, g, b = x.T
        target = np.column_stack([.05+.90*r+.04*g, .025+.90*g+.05*r*b, .01+.87*b+.04*g])
        rows.extend([[split, *(src*255), *(dst*255)] for src, dst in zip(x, target)])
    return rows


def main(folder):
    # Reference D65 values for black, white and sRGB red.
    np.testing.assert_allclose(fp.lab_d65([[0, 0, 0], [1, 1, 1], [1, 0, 0]]),
                               [[0, 0, 0], [100, 0, 0], [53.241, 80.092, 67.203]], atol=.002)
    rows = example()
    chart = folder / 'chart.csv'
    profile = folder / 'fit.cube'
    write(chart, rows)
    report = fp.fit_file(chart, profile)
    assert report['train'] == 125 and report['test'] == 60
    assert report['fitted']['rmse'] < .2 and report['fitted']['mean'] < .2
    for k in report['fitted']:
        assert report['fitted'][k] < report['baseline'][k] * .1
    x, y, test, truth = fp.read_patches(chart)
    expected = fp.fit_cube(x, y)
    # Inspect the serialized red-fastest rows independently of the LUT reader.
    data = np.array([[float(t) for t in line.split()] for line in profile.read_text().splitlines()
                     if line.strip() and line.strip()[0] in '0123456789+-.'])
    cube = data.reshape(33, 33, 33, 3)
    assert cube.min() >= 0 and cube.max() <= 1
    np.testing.assert_allclose(cube, expected, atol=1e-6)
    assert fp.metrics(fp.sample(cube, test), truth)['rmse'] < .2
    assert cube[0, 0, -1, 0] > .9 and cube[0, 0, -1, 2] < .1
    before = profile.read_bytes()
    try:
        fp.fit_file(chart, profile)
    except FileExistsError:
        pass
    else:
        raise AssertionError('Refusing unrelated data loss')
    assert profile.read_bytes() == before

    # Perturb only test targets. Scores must change and output colors must stay identical.
    altered = [r if r[0] == 'train' else r[:4] + [200, 100, 0] for r in rows]
    write(chart, altered)
    second = folder / 'independent.cube'
    changed = fp.fit_file(chart, second)
    assert changed['fitted']['mean'] > report['fitted']['mean'] + 10
    np.testing.assert_array_equal(fp.fit_cube(*fp.read_patches(chart)[:2]), expected)
    def payload(path):
        return [line for line in path.read_text().splitlines()
                if line.strip() and line.strip()[0] in '0123456789+-.']
    assert payload(second) == payload(profile)

    invalid = folder / 'invalid.cube'
    for bad in (rows[:125], rows[:5] + rows[-1:], rows + [['test', *rows[0][1:]]],
                rows + [['test', 10, 20, 30, 'nan', 90, 5]],
                rows + [['test', 256, 30, 10, 70, 90, 5]],
                rows + [['guess', 10, 20, 30, 40, 50, 60]],
                [['train', *[v]*6] for v in range(15)] + rows[-1:]):
        write(chart, bad)
        try:
            fp.fit_file(chart, invalid)
        except ValueError:
            pass
        else:
            raise AssertionError('Malformed data should fail')
        assert not invalid.exists()
    write(chart, rows)
    cmd = [sys.executable, '-B', str(Path(fp.__file__)), str(chart), str(folder / 'cli.cube')]
    text = subprocess.check_output(cmd, text=True)
    assert 'Held-out' in text and 'baseline' in text and 'fitted' in text
    print(text.strip())
    print('PASS synthetic target, Lab, 33³ channel order, holdout isolation, invalid data and overwrite protection')


if __name__ == '__main__':
    with TemporaryDirectory() as tmp:
        main(Path(tmp))
