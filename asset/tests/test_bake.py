import os, sys, unittest
import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
from yda import bake, material


def open_box(L):
    """A floor with two side walls, L across: the shape of a long room or hull plating."""
    s, P, I = L / 2, [], []
    def quad(a, b, c, d):
        n = len(P); P.extend([a, b, c, d]); I.extend([[n, n + 1, n + 2], [n, n + 2, n + 3]])
    quad([-s, 0, -s], [s, 0, -s], [s, 0, s], [-s, 0, s])
    quad([-s, 0, -s], [-s, L / 4, -s], [-s, L / 4, s], [-s, 0, s])
    quad([s, 0, -s], [s, L / 4, -s], [s, L / 4, s], [s, 0, s])
    return {'P': np.array(P, float), 'I': np.array(I)}


class Occlusion(unittest.TestCase):
    def test_large_surfaces_stay_in_range(self):
        # A voxel coarser than the reach used to march backwards: ao above 1 and NaN grime (1 - ao) ** power.
        for L in (60, 120, 400):
            R = open_box(L)
            v = bake.Voxels(R)
            s = L / 2
            pts = np.array([[-s + 0.2, 0, 0], [-s + L * 0.05, 0, 0], [0, 0, 0], [s - 0.2, 0, s - 0.2]])
            n = np.tile([0.0, 1.0, 0.0], (len(pts), 1))
            ao = v.ao(pts, n, bake.default_reach(R))
            self.assertTrue(np.isfinite(ao).all() and (ao >= 0).all() and (ao <= 1).all(), (L, ao))
            self.assertLess(ao[0], ao[2], 'the corner is more enclosed than the middle (L=%g)' % L)
            ctx = material.Ctx(pts, n, ao, np.zeros(len(pts)))
            mask, _ = material._layer(ctx, {'type': 'grime', 'power': 1.4, 'scale': 0.5}, len(pts))
            self.assertTrue(np.isfinite(mask).all(), (L, mask))

    def test_small_meshes_unchanged(self):
        # Up to ~44 m the reach is resolved and nothing changes (asset digests stay the same).
        R = open_box(20)
        ao = bake.Voxels(R).ao(np.array([[-9.8, 0, 0]]), np.array([[0.0, 1.0, 0.0]]), bake.default_reach(R))
        self.assertAlmostEqual(float(ao[0]), 0.76192938, places=6)

    def test_context_clamps(self):
        ctx = material.Ctx(np.zeros((3, 3)), np.tile([0.0, 1.0, 0.0], (3, 1)), np.array([np.nan, 1.2, -0.1]), np.zeros(3))
        self.assertEqual(list(ctx.ao), [1.0, 1.0, 0.0])


if __name__ == '__main__':
    unittest.main()
