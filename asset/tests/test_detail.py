"""The detail slot (yda.detail): tiles seamlessly, carries only what the unique maps cannot, and the file says so."""
import os, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
from yda import detail, spec

PROC = {"procedural": {"preset": "bare_steel", "layers": [{"type": "scratches"}]}, "tile_m": 0.25, "size": 64}


class Detail(unittest.TestCase):
    def test_tiles_and_is_neutral_on_average(self):
        img, meta = detail.make(dict(PROC, procedural={"preset": "bare_steel", "variation": 0.3}), 64.0)
        self.assertEqual(img.shape, (64, 64, 4))
        self.assertEqual(meta['tile_m'], 0.25)
        self.assertAlmostEqual(meta['density'], 256.0)
        # high-passed: the mean of each channel is the neutral 0.5 (no tilt, ratios of 1)
        np.testing.assert_allclose(img.reshape(-1, 4).mean(0), 0.5, atol=0.02)
        # the tile wraps: the step across its edges is no larger than steps inside it
        for ax in (0, 1):
            inside = np.abs(np.diff(img, axis=ax)).mean()
            across = np.abs(np.take(img, 0, ax) - np.take(img, -1, ax)).mean()
            self.assertLess(across, 3 * inside + 1e-3)

    def test_highpass_drops_what_the_unique_maps_hold(self):
        # unique maps as fine as the detail: nothing left for the detail to add
        img, meta = detail.make(dict(PROC, procedural={"preset": "bare_steel", "variation": 0.3}), 256.0 * 4)
        self.assertLess(meta['highpass_texels'], 0.3)
        coarse, _ = detail.make(dict(PROC, procedural={"preset": "bare_steel", "variation": 0.3}), 16.0)
        self.assertGreater(coarse.std(), img.std() * 0.5)

    def test_recipe_checks(self):
        base = {'id': 'det_x', 'class': 'prop', 'materials': {'paint': 'painted_steel_green'}, 'parts': [{'shape': 'box', 'size': [1, 1, 1]}]}
        spec.defaults(dict(base, detail=PROC))
        for bad in ({'tile_m': 1}, dict(PROC, size=100), dict(PROC, materials=['nope']), dict(PROC, colour=1),
                    dict(PROC, source='acg_metal027')):
            with self.assertRaises(ValueError, msg=bad): spec.defaults(dict(base, detail=bad))

    def test_weights_follow_materials(self):
        fm = np.array([[0, 1], [-1, 0]])
        w = detail.weights(dict(PROC, materials=['a'], strength=0.6), ['a', 'b'], fm)
        np.testing.assert_allclose(w, [[0.6, 0], [0, 0.6]])
        np.testing.assert_allclose(detail.weights({}, ['a', 'b'], fm, glazing=True), 0)

    def test_built_file_carries_the_slot(self):
        from yda import build, export, texture
        r = {'id': 'det_build', 'class': 'prop', 'materials': {'paint': 'painted_steel_green', 'steel': 'bare_steel'},
             'parts': [{'name': 'b', 'shape': 'rounded_box', 'size': [0.6, 0.4, 0.4], 'radius': 0.02, 'seg': 2},
                       {'name': 's', 'shape': 'box', 'size': [0.1, 0.1, 0.1], 'at': [0, 0.25, 0], 'material': 'steel'}],
             'detail': dict(PROC, materials=['paint'])}
        with tempfile.TemporaryDirectory() as d:
            rep = build.build(r, d, preview=False, log=lambda *a: None, blender=None, texture_max=128)
            codes = {c['code']: c for c in rep['checks']}
            self.assertEqual(codes['DETAIL']['status'], 'pass')
            a = export.read(rep['file'])
            self.assertIn('detail', a['textures'])
            self.assertEqual(a['meta']['texture']['detail_tile_m'], 0.25)
            self.assertEqual(a['meta']['texture']['slots'], ['albedo', 'normal', 'orm', 'detail'])
            n = a['meta']['texture']['size']
            alpha = texture.decode(texture.BC7_SRGB, a['textures']['albedo'][0][2], n)[..., 3]
            self.assertGreater((alpha > 250).mean(), 0.3)    # the paint takes it
            self.assertGreater((alpha < 5).mean(), 0.005)    # the steel does not


if __name__ == '__main__':
    unittest.main()
