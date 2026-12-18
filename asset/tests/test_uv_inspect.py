"""UV inspection (yda.uv stretch_stats, frame_errors, chart_ids, padding; validator codes; yd-asset uv)."""
import os, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import build, mesh, uv as U, validate, uvreport   # noqa: E402
from test_build import SMALL                                 # noqa: E402

QUAD_P = np.array([[0, 0, 0], [1, 0, 0], [1, 1, 0], [0, 1, 0]], float)   # facing +z
QUAD_I = np.array([[0, 1, 2], [0, 2, 3]])
N4 = np.tile([0, 0, 1.0], (4, 1))


def frame(P, I, uv):
    return mesh.tangents(P, N4[:len(P)] if len(P) == 4 else np.tile([0, 0, 1.0], (len(P), 1)), uv, I)


class Stretch(unittest.TestCase):
    def test_square_texels(self):
        s = U.stretch_stats(QUAD_P, QUAD_I, QUAD_P[:, :2].copy())
        self.assertAlmostEqual(s['p95'], 1.0, 6); self.assertEqual(s['share_over_2'], 0.0)

    def test_three_to_one(self):
        uv = QUAD_P[:, :2] * [3, 1]
        s = U.stretch_stats(QUAD_P, QUAD_I, uv)
        self.assertAlmostEqual(s['median'], 3.0, 6); self.assertEqual(s['share_over_2'], 1.0)


class Frames(unittest.TestCase):
    def test_consistent(self):
        uv = QUAD_P[:, :2].copy()
        self.assertEqual(U.frame_errors(QUAD_P, N4, frame(QUAD_P, QUAD_I, uv), uv, QUAD_I), 0.0)

    def test_inverted_handedness(self):
        uv = QUAD_P[:, :2].copy(); T = frame(QUAD_P, QUAD_I, uv); T[:, 3] *= -1
        self.assertEqual(U.frame_errors(QUAD_P, N4, T, uv, QUAD_I), 1.0)

    def test_mirror_sharing_vertices(self):
        # A strip of three quads (P on a plane) whose middle column of vertices is shared and whose right half is
        # mirrored in u: the averaged tangents at the shared vertices cannot serve both halves.
        P = np.array([[x, y, 0] for y in (0, 1) for x in (0, 1, 2)], float)
        I = np.array([[0, 1, 4], [0, 4, 3], [1, 2, 5], [1, 5, 4]])
        uv = np.array([[0, 0], [1, 0], [0, 0], [0, 1], [1, 1], [0, 1]], float)      # x 0 -> u 0, 1 -> 1, 2 -> 0 (mirror)
        N = np.tile([0, 0, 1.0], (6, 1))
        self.assertGreater(U.frame_errors(P, N, mesh.tangents(P, N, uv, I), uv, I), 0.25)
        # split at the mirror line (as an exporter should): no errors
        P2 = np.vstack([P, P[[1, 4]]]); uv2 = np.vstack([uv, uv[[1, 4]]]); N2 = np.tile([0, 0, 1.0], (8, 1))
        I2 = np.array([[0, 1, 4], [0, 4, 3], [6, 2, 5], [6, 5, 7]])
        self.assertEqual(U.frame_errors(P2, N2, mesh.tangents(P2, N2, uv2, I2), uv2, I2), 0.0)


class Charts(unittest.TestCase):
    def two_squares(self, gap_uv):
        P = np.vstack([QUAD_P, QUAD_P + [2, 0, 0]])
        I = np.vstack([QUAD_I, QUAD_I + 4])
        uv = np.vstack([QUAD_P[:, :2] * 0.25, QUAD_P[:, :2] * 0.25 + [0.25 + gap_uv, 0]])
        return P, I, uv

    def test_two_charts(self):
        P, I, uv = self.two_squares(2 / 64)
        self.assertEqual(int(U.chart_ids(P, I, uv).max()) + 1, 2)
        r = U.padding(P, I, uv, 64)
        self.assertEqual(r['gap_px'], 2.0); self.assertEqual(r['clean_mips'], 2)

    def test_touching(self):
        P, I, uv = self.two_squares(0.0)
        self.assertEqual(U.padding(P, I, uv, 64)['gap_px'], 0.0)

    def test_shared_corner_is_one_chart(self):
        self.assertEqual(int(U.chart_ids(QUAD_P, QUAD_I, QUAD_P[:, :2]).max()), 0)


class Built(unittest.TestCase):
    def test_validator_and_report(self):
        with tempfile.TemporaryDirectory() as t:
            build.build(SMALL, t, texture_max=128, preview=False, log=lambda *a: None)
            f = os.path.join(t, 'test_crate.yda')
            codes = {c['code']: c for c in validate.check(f)['checks']}
            for k in ('TANGENT_FRAME', 'UV_STRETCH', 'UV_PADDING'): self.assertIn(k, codes)
            self.assertEqual(codes['TANGENT_FRAME']['status'], 'pass')
            r = uvreport.report(f, os.path.join(t, 'uv.png'))
            self.assertEqual({m['material'] for m in r['materials']}, {'paint', 'steel'})
            self.assertTrue(os.path.getsize(r['picture']) > 0)
            self.assertAlmostEqual(sum(m['triangles'] for m in r['materials']), r['triangles'])


if __name__ == '__main__':
    unittest.main()
