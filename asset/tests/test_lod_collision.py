import os, sys, time, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import geom, uv, mesh, lod, collision


class Lod(unittest.TestCase):
    def rock(self):
        m = geom.displace(geom.icosphere(0.5, 4), 0.08, 0.4, seed=2)
        return uv.charts(uv.cluster_uv(m))

    def test_decimate_keeps_closed_and_seams(self):
        m = self.rock()
        t = time.time()
        d = lod.decimate(m, len(m.T) // 4)
        self.assertLess(time.time() - t, 20)
        self.assertLessEqual(len(d.T), len(m.T) // 4 + 2)
        _, c = mesh.edges(d.T)
        self.assertTrue((c == 2).all())                         # still closed and manifold
        # Every corner UV still exists in the original (half-edge collapses never invent UVs).
        orig = {tuple(np.round(x, 9)) for x in m.uv.reshape(-1, 2)}
        self.assertTrue(all(tuple(np.round(x, 9)) in orig for x in d.uv.reshape(-1, 2)))
        err = lod.surface_distance(m.P, d.P, d.T)
        self.assertLess(np.percentile(err, 99), 0.02)

    def test_box_corners_stay(self):
        m = uv.charts(geom.box((1, 1, 1), div=6))
        d = lod.decimate(m, 12)
        self.assertEqual(len(d.T), 12)
        self.assertAlmostEqual(np.abs(d.P).max(), 0.5)
        self.assertLess(lod.surface_distance(m.P, d.P, d.T).max(), 1e-9)

    def test_chain(self):
        c = lod.chain(self.rock(), (1, 0.5, 0.25))
        self.assertEqual([x['faces'] for x in c][0], 5120)
        self.assertTrue(c[1]['faces'] < c[0]['faces'] and c[2]['faces'] < c[1]['faces'])
        self.assertTrue(c[0]['distance_m'] < c[1]['distance_m'] < c[2]['distance_m'])

    def test_distance_point_triangle(self):
        P = np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0.0]]); T = np.array([[0, 1, 2]])
        d = lod.surface_distance(np.array([[0.2, 0.2, 0.5], [2, 0, 0], [-1, -1, 0]]), P, T)
        np.testing.assert_allclose(d, [0.5, 1, 2 ** 0.5], atol=1e-9)


class Collision(unittest.TestCase):
    def test_hull_contains(self):
        P = np.random.default_rng(0).normal(size=(400, 3))
        pts, tris = collision.convex_hull(P)
        s = dict(type='hull', points=pts.tolist(), tris=tris.tolist())
        self.assertEqual(collision.coverage([s], P, 1e-7), 1.0)
        self.assertGreater(collision.volume(s), 0)
        self.assertLessEqual(len(collision.hull(P, 24)['points']), 24)

    def test_reduced_hull_stays_tight(self):
        # A drum-like cylinder standing on y = 0, with a hoop: the reduced hull keeps its bottom on the ground and hugs it.
        a = np.linspace(0, 2 * np.pi, 64, endpoint=False)
        ring = np.column_stack([0.3 * np.cos(a), np.zeros_like(a), 0.3 * np.sin(a)])
        P = np.vstack([ring, ring + [0, 0.88, 0], ring * [1.06, 0, 1.06] + [0, 0.3, 0]])
        old_bottom = -0.086   # where farthest-point sampling and growing about the middle put it, for a real drum
        for m in (32, 48):
            h = collision.hull(P, m)
            Q = np.asarray(h['points'])
            self.assertLessEqual(len(Q), m)
            self.assertGreater(collision.coverage([h], P, 0.015), 0.98)    # within a centimetre or so either way
            self.assertGreater(Q[:, 1].min(), -0.012)
            self.assertGreater(Q[:, 1].min(), old_bottom / 4)
            self.assertLess(Q[:, 1].max(), 0.88 + 0.012)
            self.assertLess(np.linalg.norm(Q[:, [0, 2]], axis=1).max(), 0.318 + 0.03)

    def test_obb(self):
        m = mesh.transform(geom.box((2, 0.5, 0.25)), mesh.matrix(rot=(0, 30, 0)))
        b = collision.obb(m.P)
        self.assertAlmostEqual(collision.volume(b), 0.25, 3)
        self.assertEqual(collision.coverage([b], m.P, 1e-6), 1.0)

    def test_decompose_l_shape(self):
        L = mesh.merge([geom.box((1, 0.2, 0.2)), mesh.transform(geom.box((0.2, 1, 0.2)), mesh.matrix(at=(0.4, 0.5, 0)))])
        R = mesh.to_render(L, np.zeros((len(L.T), 3, 2)))
        hulls = collision.decompose(R, max_hulls=4)
        self.assertGreaterEqual(len(hulls), 2)
        tot = sum(collision.volume(h) for h in hulls)
        one = collision.volume(collision.hull(R['P']))
        self.assertLess(tot, one * 0.75)                         # tighter than one hull
        self.assertGreater(collision.coverage(hulls, R['P'], 0.03), 0.97)


if __name__ == '__main__':
    unittest.main()
