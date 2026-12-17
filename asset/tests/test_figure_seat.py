"""ydb.figure seat helpers (numpy only, no Blender, no body mesh): onto_seat, reach_foot, clearance."""
import importlib.util, os, unittest
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location('ydb_figure', os.path.join(HERE, '..', 'blender', 'ydb', 'figure.py'))
F = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(F)


def box_body(lo, hi, n=9):
    """A posed 'body': the vertices of a box grid, joints at the box's middle (22 of them, as BONES)."""
    g = [np.linspace(lo[i], hi[i], n) for i in range(3)]
    P = np.stack(np.meshgrid(*g, indexing='ij'), -1).reshape(-1, 3)
    J = np.tile((np.asarray(lo) + np.asarray(hi)) / 2, (len(F.BONES), 1))
    return dict(P=P, J=J, T=np.zeros((0, 3), int), space='ship')


class Seat(unittest.TestCase):
    def test_onto_upright_seat(self):
        # upright back plane z = 0 facing -z, face 0.05 in front; pan top y = 0.1 over z (-0.5, 0); body starts inside both
        b = box_body([-0.2, 0.0, -0.3], [0.2, 0.5, 0.1])
        q, d = F.onto_seat(b, (0, 0, 0), 0.0, 0.05, 0.1, (-0.5, 0.0))
        self.assertAlmostEqual(q['P'][:, 2].max(), -0.05, places=6)      # back just on the cushion face
        self.assertAlmostEqual(d[1], 0.1, places=6)                       # lifted onto the pan
        self.assertAlmostEqual(d[2], -0.15, places=6)
        np.testing.assert_allclose(q['J'] - b['J'], np.tile(d, (len(F.BONES), 1)))   # translation only

    def test_reclined_back_moves_along_its_normal(self):
        b = box_body([-0.2, 0.2, -0.4], [0.2, 0.6, 0.0])
        q, d = F.onto_seat(b, (0, 0, 0), 20.0, 0.0, 0.0, (-0.6, 0.2))
        t = np.radians(20.0); O = np.zeros(3); up = np.array([0, np.cos(t), np.sin(t)]); n = np.array([0, np.sin(t), -np.cos(t)])
        h = q['P'] @ up; sel = (h > 0) & (h < 0.6)
        self.assertAlmostEqual(((q['P'][sel] - O) @ n).min(), 0.0, places=5)


class FootReach(unittest.TestCase):
    def test_leg_limit_and_side(self):
        b = box_body([-0.1, 0, -0.1], [0.1, 0.1, 0.1])
        J = b['J']
        for h, k, a, c, x in ((14, 15, 16, 17, -0.1), (18, 19, 20, 21, 0.1)):
            J[h] = [x, 1.0, 0]; J[k] = [x, 0.55, 0]; J[a] = [x, 0.1, 0]; J[c] = [x, 0.1, -0.15]    # 0.45 + 0.45 + 0.15
        near, far = F.reach_foot(b, [[0.1, 0.1, -0.5], [-0.1, -0.2, -1.0]])
        self.assertEqual(near['side'], 'right')
        self.assertAlmostEqual(near['limit'], 0.995 * 1.05, places=4)
        self.assertTrue(near['reachable'])
        self.assertEqual(far['side'], 'left'); self.assertFalse(far['reachable'])


class Clearance(unittest.TestCase):
    def test_room_under_a_roof(self):
        b = box_body([-0.1, 0.0, -0.1], [0.1, 1.0, 0.1], n=5)
        roof = np.array([[[-1, 1.3, -1], [1, 1.3, -1], [1, 1.3, 1]], [[-1, 1.3, -1], [1, 1.3, 1], [-1, 1.3, 1]]], float)
        gap, at = F.clearance(b, roof, above=0.8, cell=0.02)
        self.assertAlmostEqual(gap, 0.3, places=6); self.assertAlmostEqual(at[1], 1.0)
        self.assertEqual(F.clearance(b, roof + [0, 0, 5], above=0.8), (None, None))   # nothing overhead


if __name__ == '__main__':
    unittest.main()
