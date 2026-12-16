"""Blender adapter checks; skipped when Blender is not installed (set YD_BLENDER to choose one)."""
import os, sys, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import blender, geom, uv, mesh, bake

B = blender.find()


def volume(m):
    p = m.P[m.T]
    return np.einsum('ij,ij->i', p[:, 0], np.cross(p[:, 1], p[:, 2])).sum() / 6


@unittest.skipIf(B is None, 'Blender not found')
class Blender(unittest.TestCase):
    def test_bevel_and_cut(self):
        box = geom.box((1, 1, 1))
        hole = mesh.transform(geom.box((0.4, 0.4, 2)), mesh.matrix(at=(0, 0, 0)))
        out = B.process(box, {'bevel': 0.05, 'segments': 2}, [hole])
        _, c = mesh.edges(out.T)
        self.assertTrue((c == 2).all())                                   # closed
        self.assertLess(abs(volume(out) - (1 - 0.16)), 0.03)               # the hole is gone, bevels shave a little
        self.assertLess(np.abs(out.P).max(), 0.5 + 1e-6)

    def test_bake_flat_box(self):
        m, size, _ = uv.pack(uv.charts(geom.rounded_box((0.6, 0.4, 0.4), 0.02)), 64, 64)
        R = mesh.to_render(m, m.uv)
        out = B.bake(R, geom.subdivide(geom.rounded_box((0.6, 0.4, 0.4), 0.02)), 64, samples=8, log=lambda *a: None)
        k = bake.surface_maps(R, 64)['mask']
        self.assertGreater(out['coverage'], 0.97)
        self.assertGreater(np.median(out['normal'][k][:, 2]), 0.99)       # same shape: flat normal map
        self.assertGreater(np.median(out['ao'][k]), 0.95)                 # nothing around it: open


if __name__ == '__main__':
    unittest.main()
