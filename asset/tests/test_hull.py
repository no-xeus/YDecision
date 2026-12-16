"""Layered hulls (yda.hull, Spacecraft SDK S2): closure, thickness, cutouts, reveals, seams, errors and recipe use."""
import json, os, sys, unittest
import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..'))
from yda import hull, mesh as M, spec, build, uv as uvm

HERE = os.path.dirname(__file__)
def load(p):
    with open(p) as f: return json.load(f)


TUG = os.path.join(HERE, '..', 'recipes', 'ships', 'test_tug_hull.json')


def directed(T):
    """(edges used twice in one direction, edges without their opposite)."""
    e = np.concatenate([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]])
    u, c = np.unique(e, axis=0, return_counts=True)
    s = set(map(tuple, u))
    return int((c > 1).sum()), sum(1 for a, b in u if (b, a) not in s)


def signed_volume(m):
    P = m.P[m.T]
    return np.einsum('ij,ij->i', P[:, 0], np.cross(P[:, 1], P[:, 2])).sum() / 6


def tube(R=1.5, L=6.0, t=(0.03, 0.02), **k):
    s = {"stations": [{"z": -L / 2, "section": {"width": 2 * R, "height": 2 * R, "exponent": 2}},
                      {"z": L / 2, "section": {"width": 2 * R, "height": 2 * R, "exponent": 2}}],
         "layers": [{"kind": "armour", "thickness": t[0]}, {"kind": "structure", "thickness": t[1]}], "seg": 64, "step": 0.5}
    s.update(k)
    return s


class Hulls(unittest.TestCase):
    def test_closed_oriented_solid(self):
        for s in (tube(), tube(cutouts=[{"z": [-1, 1], "theta": [60, 120]}, {"z": [-2.5, -2], "theta": [-20, 20]}], seams={"z": [0], "theta": [90]}),
                  load(TUG)['hulls']['tug']):
            m = M.weld(hull.Hull(s).emit('solid'))
            self.assertEqual(directed(m.T), (0, 0))
            self.assertGreater(signed_volume(m), 0)       # outward

    def test_thickness_and_volume(self):
        R, L, t = 1.5, 6.0, (0.03, 0.02)
        h = hull.Hull(tube(R, L, t))
        rep = h.report()
        self.assertAlmostEqual(rep['thickness']['min'], sum(t), places=6)
        self.assertAlmostEqual(rep['thickness']['max'], sum(t), places=6)
        exact = np.pi * (R - sum(t)) ** 2 * L
        self.assertLess(abs(rep['interior_volume_m3'] / exact - 1), 0.003)
        shell = signed_volume(M.weld(h.emit('solid')))
        self.assertLess(abs(shell / (np.pi * (R ** 2 - (R - sum(t)) ** 2) * L) - 1), 0.003)

    def test_cutout_exact_and_revealed(self):
        h = hull.Hull(tube(cutouts=[{"name": "door", "z": [-0.7, 0.9], "theta": [250, 290]}]))
        skin = h.surface(0)
        c = skin.P[skin.T].mean(1)
        th = np.degrees(np.arctan2(c[:, 0], c[:, 1])) % 360
        inside = (c[:, 2] > -0.7) & (c[:, 2] < 0.9) & (th > 250) & (th < 290)
        self.assertFalse(inside.any())
        near = (c[:, 2] > -0.75) & (c[:, 2] < 0.95) & (th > 248) & (th < 292) & ~((c[:, 2] > -0.7) & (c[:, 2] < 0.9) & (th > 250) & (th < 290))
        self.assertTrue(near.any())                        # the hole is no bigger than asked
        rv = h.reveals()
        self.assertGreater(len(rv.T), 0)
        _, a = M.face_normals(rv.P, rv.T)
        perimeter = 2 * (1.6 + np.radians(40) * 1.5)
        self.assertLess(abs(a.sum() / (perimeter * 0.05) - 1), 0.06)

    def test_side_and_y(self):
        h = hull.Hull(tube(cutouts=[{"name": "hatch", "side": "port", "z": [-1, 0], "y": [-0.8, 0.8]}]))
        t0, t1 = h.cutouts[0]['theta']
        self.assertTrue(180 < t0 < 270 < t1 < 360)

    def test_asymmetric_and_points(self):
        s = tube()
        s['stations'][1]['section'] = {"port": 1.2, "starboard": 1.8, "top": 1.5, "bottom": 1.0, "exponent_top": 3, "exponent_bottom": 6}
        P = hull.Hull(s).surface(0).P
        self.assertAlmostEqual(P[:, 0].max(), 1.8, places=3)
        self.assertAlmostEqual(P[:, 0].min(), -1.5, places=3)
        pts = {"points": [[-1, -1], [1.4, -1], [1.6, 0.4], [0.6, 1.3], [-1.2, 0.9]], "y": 0.1}
        s = tube(); s['stations'][0]['section'] = pts; s['stations'][1]['section'] = pts
        m = M.weld(hull.Hull(s).emit('solid'))
        self.assertEqual(directed(m.T), (0, 0))

    def test_seams_are_grooves(self):
        h = hull.Hull(tube(seams={"z": [0.0], "width": 0.02, "depth": 0.005}))
        row = int(np.argmin(np.abs(h.zs)))
        r = np.linalg.norm(h.skin2[row], axis=1)
        self.assertAlmostEqual(float(r.mean()), 1.5 - 0.005, places=3)
        self.assertTrue(np.isclose(h.zs, 0.01).any() and np.isclose(h.zs, -0.01).any())

    def test_frames_closed(self):
        f = M.weld(hull.Hull(tube(frame_step=1.5)).frames())
        self.assertEqual(directed(f.T), (0, 0))
        self.assertGreater(signed_volume(f), 0)

    def test_panels_fit_trim_strips(self):
        m = hull.Hull(tube(panel=1.2)).surface(0)
        _, _, ext = uvm._norm_charts(uvm.charts(m))
        self.assertLessEqual(max(e[1] for e in ext), 1.2 + 1e-6)

    def test_errors_name_the_key(self):
        bad = [(dict(tube(), seg=30), 'seg'), (dict(tube(), layers=[{"kind": "paint", "thickness": 0.1}]), 'layers[0].kind'),
               (dict(tube(), layers=[{"kind": "armour", "thickness": 0.8}]), 'layers'), (dict(tube(), stations=[tube()['stations'][0]]), 'stations'),
               (dict(tube(), cutouts=[{"z": [1, 0], "theta": [0, 10]}]), 'cutouts[0].z')]
        for s, key in bad:
            with self.assertRaises(ValueError) as e: hull.Hull(s)
            self.assertIn(key, str(e.exception))
        s = tube(); s['stations'][0]['section'] = {"points": [[0, 0], [1, 0], [1, 1], [0.5, 0.2], [0, 1]], "x": 0.5, "y": -0.5}
        with self.assertRaises(ValueError): hull.Hull(s)
        with self.assertRaises(ValueError): hull.Hull(tube()).emit('paint')

    def test_deterministic(self):
        a, b = hull.Hull(load(TUG)['hulls']['tug']).emit('solid'), hull.Hull(load(TUG)['hulls']['tug']).emit('solid')
        self.assertTrue(np.array_equal(a.P, b.P) and np.array_equal(a.T, b.T))

    def test_recipe_parts_share_one_hull(self):
        r = spec.defaults(load(TUG))
        self.assertTrue(all('stations' in p for p in r['parts']))
        with self.assertRaises(ValueError) as e: spec.defaults(dict(load(TUG), hulls={}))
        self.assertIn('tug', str(e.exception))
        skin = build.part_mesh(r['parts'][0], 0)
        self.assertEqual(len(skin.T), len(hull.Hull(load(TUG)['hulls']['tug']).surface(0).T))
        cut = hull.Hull(load(TUG)['hulls']['tug']).emit('cutaway')
        self.assertLessEqual(cut.P[cut.T].mean(1)[:, 0].max(), 0)

    def test_cache_follows_hull_module(self):
        from yda import cache
        self.assertIn('hull.py', cache.MODULES['geometry'] if hasattr(cache, 'MODULES') else open(cache.__file__).read())


if __name__ == '__main__':
    unittest.main()
