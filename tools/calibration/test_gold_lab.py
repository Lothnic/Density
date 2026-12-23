"""Synthetic checks only. Run python tools/calibration/test_gold_lab.py from the source tree."""
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np
from PIL import Image

import gold_lab as lab


class Lab(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)

    def chart(self, roll, stage, ev, correction, seed):
        rng = np.random.default_rng(seed)
        camera = rng.integers(30, 181, (4, 6, 3), dtype=np.uint8)
        scan = lab.gold.colour(lab.gold.decode(camera / 255), ev=ev+correction)
        Image.fromarray(camera.repeat(12, 0).repeat(12, 1)).save(self.folder / (roll+'.png'))
        positive = np.rint(scan*65535).astype('uint16').repeat(16, 0).repeat(16, 1)
        np.save(self.folder / (roll+'.npy'), positive)
        frame = dict(roll=roll, id='chart', input=roll+'.png', scan=roll+'.npy',
                     ev=ev, kelvin=6500, kind='chart', input_box=[0, 0, 72, 48])
        spec = dict(stage=stage, protocol='synthetic', frames=[frame])
        p = self.folder / (roll+'.json')
        p.write_text(json.dumps(spec))
        return p

    def freeze(self):
        train = self.chart('A', 'fit', .4, -.3, 10)
        report = lab.measure(train)
        self.assertAlmostEqual(report['offset_ev'], -.3)
        self.assertLess(report['mean_delta_e76']['calibrated'], .01)
        output = self.folder / 'fit.json'
        output.write_text(json.dumps(report, allow_nan=False))
        return output

    def test_holdout_does_not_refit(self):
        fit = self.freeze()
        test = self.chart('B', 'holdout', -.2, .8, 11)
        report = lab.measure(test, fit)
        self.assertAlmostEqual(report['offset_ev'], -.3)
        self.assertGreater(report['mean_delta_e76']['calibrated'], report['mean_delta_e76']['nominal'])
        self.assertEqual(len(report['frames'][0]['patch_delta_e76']['nominal']), 24)
        self.assertEqual(report['calibration_sha256'], lab.digest(fit))
        with self.assertRaisesRegex(ValueError, 'holdout'):
            lab.measure(test)

    def test_exclusion(self):
        fit = self.freeze()
        test = self.chart('B', 'holdout', .4, -.3, 10)
        with self.assertRaisesRegex(ValueError, 'already present'):
            lab.measure(test, fit)
        spec = json.loads(self.chart('B', 'holdout', .4, -.3, 12).read_text())
        spec['frames'][0]['roll'] = ' a '
        test.write_text(json.dumps(spec))
        with self.assertRaisesRegex(ValueError, 'reused calibration roll'):
            lab.measure(test, fit)
        spec['protocol'] = 'changed'
        test.write_text(json.dumps(spec))
        with self.assertRaisesRegex(ValueError, 'same protocol'):
            lab.measure(test, fit)

    def test_hierarchical_mean(self):
        charts = [{'roll': name} for name in 'aab']
        self.assertEqual(lab.average(charts, [1, 3, 10]), 6.)

    def test_density(self):
        patch = self.folder / 'light.npy'
        np.save(patch, np.full((128, 128), 6554, np.uint16))
        result = lab.density(patch, 4)['Y']
        self.assertAlmostEqual(result['mean_density'], 1., places=4)
        self.assertLess(result['rms48_x1000'], 1e-7)
        with self.assertRaisesRegex(ValueError, 'per pixel'):
            lab.density(patch, 10)
        rng = np.random.default_rng(42)
        np.save(patch, rng.normal(6500, 300, (128, 128)).astype('uint16'))
        self.assertGreater(lab.density(patch, 4)['Y']['rms48_x1000'], .5)

    def test_spatial(self):
        train = self.chart('A', 'fit', 0, -.1, 12)
        spec = json.loads(train.read_text())
        rng = np.random.default_rng(5)
        for name, sigma in [('scan', 2), ('render', 4)]:
            edge = np.full((96, 128, 3), 40, np.uint8)
            edge[:, :40] = 192
            edge[:, 40:40+sigma, 0] = 192
            Image.fromarray(edge).save(self.folder / (name+'-edge.png'))
            flat = rng.normal(126, sigma, (96, 128, 3)).round().astype(np.uint8)
            Image.fromarray(flat).save(self.folder / (name+'-grain.png'))
        for kind in ('edge', 'grain'):
            f = dict(roll='A', id=kind, kind=kind, pitch_um=5, ev=0,
                     scan='scan-'+kind+'.png', render='render-'+kind+'.png')
            if kind == 'edge':
                f['edge_x'] = 40
            spec['frames'].append(f)
        train.write_text(json.dumps(spec))
        report = lab.measure(train)
        json.dumps(report, allow_nan=False)
        _, edge, grain = report['frames']
        np.testing.assert_allclose(edge['measurement']['scan']['signed_area_um'], [10, 0, 0])
        np.testing.assert_allclose(edge['measurement']['render']['signed_area_um'], [20, 0, 0])
        self.assertAlmostEqual(grain['measurement']['simulated_vs_reference']['G']['rms_ratio'], 2, delta=.1)

    @unittest.skipUnless(importlib.util.find_spec('rawpy'), 'rawpy unavailable')
    def test_raw_orientation(self):
        for file, box in [('a.dng', [0, 0, 64, 48]), ('r.dng', [0, 0, 48, 64])]:
            patches, _ = lab.swatches(lab.HERE.parents[1] / 'tests/ref/media' / file, {'input_box': box}, 'input')
            self.assertEqual(patches.shape, (24, 3))
            self.assertTrue(np.isfinite(patches).all())


if __name__ == '__main__':
    unittest.main()
