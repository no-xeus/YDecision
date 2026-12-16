"""A6.3: the picture checks (yda.inspect) and the comparison measures (yda.compare)."""
import os, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import compare, inspect, texture


def scene(seed=0, h=96, w=128, box=40):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[:h, :w]
    img = np.dstack([60 + 80 * (x / w), 90 + 60 * (y / h), 70 + 30 * np.sin(x / 7.0)])
    img[30:60, box:box + 50] = (170, 120, 80)                            # a box
    img += rng.normal(0, 4, img.shape)
    return np.clip(img, 0, 255).astype(np.uint8)


class Inspect(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.d = self.tmp.name

    def tearDown(self): self.tmp.cleanup()

    def put(self, name, img):
        p = os.path.join(self.d, name); texture.png(p, img); return p

    def codes(self, img):
        return {c['code'] for c in inspect.check(self.put('x.png', img))['checks'] if c['status'] == 'fail'}

    def test_good_and_bad_frames(self):
        self.assertEqual(self.codes(scene()), set())
        self.assertIn('BLANK', self.codes(np.full((64, 64, 3), 120, np.uint8)))
        self.assertIn('EXPOSURE', self.codes((scene() * 0.02).astype(np.uint8)))
        burnt = scene(); burnt[:40] = 255
        self.assertIn('CLIPPED', self.codes(burnt))
        mag = scene(); mag[10:20, 10:20] = (255, 0, 255)
        self.assertIn('MAGENTA', self.codes(mag))
        holes = scene()
        for k in range(6): holes[8 * k:8 * k + 8, 16 * k:16 * k + 8] = (0, 0, 0)
        self.assertIn('NAN_BLOCKS', self.codes(holes))

    def test_measures(self):
        a = scene(0)
        self.assertGreater(compare.ssim(a, a), 0.999)
        self.assertEqual(compare.edge_f1(a, a), 1.0)
        b = scene(1)   # other noise: still the same structure
        self.assertGreater(compare.ssim(a, b), 0.5)   # SSIM counts noise as structure lost
        moved = scene(0, box=46)   # the box 6 px on
        self.assertLess(compare.edge_f1(a, moved), 0.99)   # the box edges moved; the rest stays
        self.assertLess(compare.ssim(a, moved), 0.99)
        y, x = np.mgrid[:96, :128]
        checks = np.repeat((((x // 4 + y // 4) % 2) * 255).astype(np.uint8)[..., None], 3, -1)
        self.assertLess(compare.ssim(checks, np.full_like(checks, 128)), 0.1)   # all structure gone
        r = inspect.against(self.put('a.png', a), self.put('b.png', moved))
        self.assertGreater(r['changed'], 0.02)   # two 6 x 30 px strips of 128 x 96


if __name__ == '__main__':
    unittest.main()
