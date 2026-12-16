import os, sys, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import geom, mesh, uv


def volume(m):
    p = m.P[m.T]
    return np.einsum('ij,ij->i', p[:, 0], np.cross(p[:, 1], p[:, 2])).sum() / 6


def closed(m):
    _, c = mesh.edges(m.T)
    return bool((c == 2).all())


class Geom(unittest.TestCase):
    def test_box(self):
        m = geom.box((2, 1, 0.5))
        self.assertTrue(closed(m)); self.assertAlmostEqual(volume(m), 1.0, 6)

    def test_rounded_box(self):
        r = 0.1
        m = geom.rounded_box((1, 1, 1), r, seg=8)
        self.assertTrue(closed(m))
        exact = 1 - (8 - 4 * np.pi / 3) * r ** 3 - 3 * (4 - np.pi) * r * r * (1 - 2 * r)   # rounded cube
        self.assertLess(abs(volume(m) - exact) / exact, 0.01)
        self.assertLess(np.abs(m.P).max(), 0.5 + 1e-9)
        n = mesh.corner_normals(m)
        c = m.P[m.T].mean(1)
        self.assertTrue(((n.mean(1) * c).sum(1) > 0).all())   # normals point out

    def test_cylinder_and_lathe(self):
        m = geom.cylinder(0.3, 0.9, seg=64)
        self.assertTrue(closed(m))
        self.assertLess(abs(volume(m) - np.pi * 0.09 * 0.9) / (np.pi * 0.081), 0.01)
        self.assertGreater(volume(geom.lathe([(0, 0), (0.2, 0), (0.25, 0.5), (0, 0.6)], 32)), 0)

    def test_icosphere(self):
        m = geom.icosphere(1.0, 4)
        self.assertTrue(closed(m)); self.assertEqual(len(m.T), 20 * 4 ** 4)
        self.assertLess(abs(volume(m) - 4 / 3 * np.pi) / (4 / 3 * np.pi), 0.01)

    def test_tube_loft_sweep(self):
        t = geom.tube(geom.bezier([(0, 0, 0), (0, 0.2, 0), (0.3, 0.2, 0), (0.3, 0, 0)]), 0.02)
        self.assertTrue(closed(t)); self.assertGreater(volume(t), 0)
        l = geom.loft([[(x, y, z) for x, z in ((-1, -1), (1, -1), (1, 1), (-1, 1))] for y in (0, 1)])
        self.assertTrue(closed(l)); self.assertAlmostEqual(volume(l), 4.0, 6)

    def test_mirror_keeps_outside(self):
        m = mesh.mirror(geom.box((1, 1, 1)), 'x')
        self.assertAlmostEqual(volume(m), 1.0, 6)

    def test_ops(self):
        m = geom.icosphere(1.0, 3)
        d = geom.displace(m, 0.1, 0.5, 'ridged', seed=3)
        self.assertTrue(closed(d)); self.assertGreater(np.abs(d.P - m.P).max(), 0.01)
        self.assertEqual(len(geom.subdivide(geom.box((1, 1, 1))).T), 48)
        self.assertGreaterEqual(geom.flatten(m, below=-0.5).P[:, 1].min(), -0.5)
        self.assertEqual(len(geom.radial(geom.box((0.1, 0.1, 0.1)), 6).T), 72)

    def test_charts_and_pack(self):
        m = uv.charts(geom.rounded_box((1, 0.6, 0.4), 0.05, seg=4))
        self.assertEqual(len(np.unique(m.chart)), 6)
        p, size, d = uv.pack(m, 256, 1024, padding=4)
        self.assertTrue(((p.uv >= 0) & (p.uv <= 1)).all())
        st = uv.density_stats(p.P, p.T, p.uv, size)
        self.assertGreater(st['median'], 0.8 * d); self.assertLess(st['median'], 1.5 * d)
        from yda.raster import coverage
        cov = coverage(p.uv * 256, 256, 256)
        self.assertLessEqual(cov.max(), 1)   # no overlap


    def test_raster_depth_perspective(self):
        # A long floor running away from the eye, and a small piece 2 cm under it. In screen space depth is linear in
        # 1/z; interpolated in z the floor comes out too far away and the piece under it shows through.
        from yda.raster import raster
        W = H = 64
        def screen(p):   # camera at the origin looking down +z, 60 degrees
            t = np.tan(np.radians(30))
            return np.array([(p[0] / (p[2] * t) * 0.5 + 0.5) * W, (0.5 - p[1] / (p[2] * t) * 0.5) * H]), p[2]
        floor = [(-3, -1, 1), (3, -1, 1), (0, -1, 60)]
        under = [(-0.3, -1.02, 4), (0.3, -1.02, 4), (0, -1.02, 6)]
        tri, z = [], []
        for t3 in (floor, under):
            s2 = [screen(np.array(p, float)) for p in t3]
            tri.append([s[0] for s in s2]); z.append([s[1] for s in s2])
        fid, _ = raster(np.array(tri), W, H, np.array(z))
        x, y = screen(np.array([0.0, -1.0, 4.8]))[0].astype(int)
        self.assertEqual(fid[y, x], 0)   # the floor, which hides what lies under it

if __name__ == '__main__':
    unittest.main()
