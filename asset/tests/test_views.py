"""yda.views reference overlays: a span per picture (VIEW=PNG@METRES) and the reference silhouette outlined in cyan."""
import os, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import png, texture, views


def cube(half):
    P = np.array([[x, y, z] for x in (-half, half) for y in (-half, half) for z in (-half, half)], float)
    I = np.array([[0, 1, 3], [0, 3, 2], [4, 6, 7], [4, 7, 5], [0, 4, 5], [0, 5, 1],
                  [2, 3, 7], [2, 7, 6], [0, 2, 6], [0, 6, 4], [1, 5, 7], [1, 7, 3]])
    N = P / np.linalg.norm(P, axis=1, keepdims=True)
    return dict(P=P, N=N, I=I, UV=np.zeros((8, 2)), ao=np.ones(8), maps=None, tris=len(I))


class Views(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); self.d = self.tmp.name
        self._load = views._load
        views._load = lambda items, flat: [cube(1.0)]       # a 2 m cube, no file needed

    def tearDown(self):
        views._load = self._load; self.tmp.cleanup()

    def cyan(self, span):
        ref = np.full((100, 100, 3), 255, np.uint8)
        ref[25:75, 25:75] = 40                              # a square half the picture across
        path = os.path.join(self.d, 'front.png'); texture.png(path, ref)
        out = os.path.join(self.d, 'sheet.png')
        r = views.sheet([('x', [0, 0, 0], [0, 0, 0])], out, 128, ['front'], True, {'front': '%s@%g' % (path, span)})
        img = png.read(out)[..., :3].astype(int)
        mask = (img[..., 0] < 90) & (img[..., 1] > 200) & (img[..., 2] > 220)
        return mask, r['metres_per_pixel']

    def test_own_span_scales_the_reference(self):
        # The square is half the picture across, so a 2 m picture shows it 1 m wide and a 3 m one 1.5 m wide, over
        # the cube (its outline is drawn over the model too, so a model larger than the reference still shows it).
        for span in (2.0, 3.0):
            mask, mpp = self.cyan(span)
            cols = np.nonzero(mask.any(0))[0]
            self.assertTrue(mask.any())
            self.assertAlmostEqual((cols.max() - cols.min() + 1) * mpp, span / 2, delta=3 * mpp)


    def test_glazing_shows_what_is_behind(self):
        # A small grey cube behind a large glazed one, seen from the front: the far cube shows through the glass, dimmed
        # only a little, and the glass adds the large cube to the silhouette without hiding it.
        far = cube(0.5); far['P'] = far['P'] + [0, 0, 3.0]
        glass = dict(cube(1.0), glazed=True, opacity=0.1)
        views._load = lambda items, flat: [far, glass]
        out = os.path.join(self.d, 'glass.png')
        views.sheet([('x', [0, 0, 0], [0, 0, 0])], out, 128, ['front'], True, focus=([0, 0, 0], 3.0))
        img = png.read(out)[..., :3].astype(float)
        views._load = lambda items, flat: [far]
        bare = os.path.join(self.d, 'bare.png')
        views.sheet([('x', [0, 0, 0], [0, 0, 0])], bare, 128, ['front'], True, focus=([0, 0, 0], 3.0))
        ref = png.read(bare)[..., :3].astype(float)
        mid = img[60:68, 60:68].mean(), ref[60:68, 60:68].mean()
        self.assertGreater(mid[1], 60)                       # the far cube is lit grey
        self.assertGreater(mid[0], 0.6 * mid[1])             # and still seen through the glass


if __name__ == '__main__':
    unittest.main()
