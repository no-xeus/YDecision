"""Reference tools (PA2) on synthetic numbers: calibration, landmark error in metres, silhouette IoU, hash checks."""
import json, os, shutil, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import reference as R, workspace as W, texture


class Reference(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix='ydref-test-')
        self.ws = W.create('ref_test', 'spacecraft', root=self.tmp)['_dir']
        self.pic = os.path.join(self.tmp, 'sheet.png')
        texture.png(self.pic, np.ones((400, 200, 3), np.float32))     # 200 x 400 px, 5 mm a pixel, centre (100, 200) = origin

    def tearDown(self): shutil.rmtree(self.tmp)

    def test_plane_axes(self):
        ex, ey = R.plane('top'); self.assertEqual(ex.tolist(), [1, 0, 0]); self.assertEqual(ey.tolist(), [0, 0, -1])   # nose up
        ex, ey = R.plane('left'); self.assertEqual(ex.tolist(), [0, 0, 1]); self.assertEqual(ey.tolist(), [0, 1, 0])   # nose left

    def test_calibrate_compare(self):
        e = R.add(self.ws, 'top', self.pic, 'orthographic', 'top', 'confirmed')
        self.assertEqual(e['size_px'], [200, 400])
        R.annotate(self.ws, 'top', [('nose', (100, 40), 'point', 'confirmed'), ('tail', (100, 360), 'point', 'confirmed'),
                                    ('wingtip', (180, 200), 'point', 'inferred')],
                   [('body', (40, 20, 160, 380))], [('outline', [(60, 40), (140, 40), (140, 360), (60, 360)])],
                   ['side view puts the canopy 4 cm further aft than the top view'])
        c = R.calibrate(self.ws, 'top', {'nose': [0, 0, -0.8], 'tail': [0, 0, 0.8]})
        self.assertAlmostEqual(c['s'], 0.005, places=9); self.assertLess(c['residual_max_m'], 1e-9)
        # a silhouette capture: 100 px square, 2 cm a pixel, top view, model body x +-0.2, z +-0.6
        cap = os.path.join(self.tmp, 'cap'); os.makedirs(cap)
        img = np.ones((100, 100, 3), np.float32)
        col = np.arange(100); row = np.arange(100)
        xs = (col + 0.5 - 50) * 0.02; yb = (50 - row - 0.5) * 0.02        # blender y = -ship z
        img[np.ix_((np.abs(yb) < 0.6), (np.abs(xs) < 0.2))] = 0
        texture.png(os.path.join(cap, 'top_sil.png'), img)
        cam = dict(view='top', size=[100, 100], metres_per_px=0.02, frame=[[0, 0, 0], 2.0], right=[1, 0, 0], up=[0, 1, 0], forward=[0, 0, -1])
        with open(os.path.join(cap, 'capture.json'), 'w') as f: json.dump(dict(shots=[dict(file='top_sil.png', mode='silhouette', camera=cam)]), f)
        r = R.compare(self.ws, 'top', {'nose': [0, 0, -0.8], 'wingtip': [0.41, 0, 0.0]}, os.path.join(cap, 'capture.json'), os.path.join(self.tmp, 'out'))
        lm = {x['id']: x for x in r['landmarks']}
        self.assertAlmostEqual(lm['wingtip']['error_m'], 0.01, places=6); self.assertAlmostEqual(lm['wingtip']['right_m'], 0.01, places=6)
        self.assertTrue(lm['nose']['anchor'])
        self.assertAlmostEqual(r['regions'][0]['iou'], 0.75, delta=0.03)
        self.assertGreater(r['regions'][0]['reference_only_m2'], 0.14)          # 2 x 0.2 m x 0.4 m short
        self.assertEqual(len(r['discrepancies']), 1)
        self.assertTrue(os.path.exists(os.path.join(self.tmp, 'out', 'top_body_overlap.png')))

    def test_hash_and_kinds(self):
        R.add(self.ws, 'p', self.pic, 'photo', 'three_quarter')
        with self.assertRaises(ValueError): R.calibrate(self.ws, 'p', {'a': [0, 0, 0], 'b': [1, 0, 0]})
        with self.assertRaises(ValueError): R.add(self.ws, 'q', self.pic, 'blueprint', 'top')
        self.assertEqual(R.check(self.ws, 'p'), [])
        with open(self.pic, 'ab') as f: f.write(b'x')
        self.assertTrue(R.check(self.ws, 'p')[0].startswith('REFERENCE_CHANGED'))


if __name__ == '__main__':
    unittest.main()
