import json, os, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import build, export, validate, geom, mesh, uv

SMALL = {
    "id": "test_crate", "class": "prop",
    "materials": {"paint": {"preset": "painted_steel_green", "layers": [{"type": "edge_wear", "to": "bare_steel"}, {"type": "grime"}]},
                  "steel": "bare_steel"},
    "parts": [{"name": "body", "shape": "rounded_box", "size": [0.6, 0.4, 0.4], "radius": 0.02, "material": "paint", "at": [0, 0.2, 0]},
              {"name": "handle", "shape": "tube", "bezier": [[-0.1, 0.4, 0], [-0.1, 0.48, 0], [0.1, 0.48, 0], [0.1, 0.4, 0]],
               "radius": 0.012, "material": "steel", "collide": "none"}],
    "collision": {"mode": "parts"}}


class Build(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.rep = build.build(SMALL, cls.tmp.name, texture_max=128, log=lambda *a: None)
        cls.path = cls.rep['file']

    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()

    def test_report(self):
        self.assertNotEqual(self.rep['status'], 'fail', json.dumps([c for c in self.rep['checks'] if c['status'] != 'pass']))
        for ext in ('.yda', '.preview.png', '.report.json'):
            self.assertTrue(os.path.exists(os.path.join(self.tmp.name, 'test_crate' + ext)))

    def test_content_digests(self):
        # Every payload has a digest; the identity files are told apart by them (A6.1).
        from yda import identity
        meta = export.read(self.path)['meta']
        self.assertEqual(len(meta['content']['meshes']), 4)
        self.assertEqual(len(meta['content']['textures']['albedo']), len(export.read(self.path)['textures']['albedo']))
        self.assertEqual(validate.content_check(self.path, meta)[1], True)
        files = identity.make(self.path, os.path.join(self.tmp.name, 'identity'))
        for name, ok in (('same', True), ('finer', True), ('damaged', False)):
            m = export.read(files[name])['meta']
            self.assertEqual(validate.content_check(files[name], m)[1], ok, name)
        finer = export.read(files['finer'])['meta']['content']
        self.assertNotEqual(finer['textures']['albedo'][0], meta['content']['textures']['albedo'][0])
        self.assertEqual(finer['textures']['albedo'][1:], meta['content']['textures']['albedo'][1:])
        self.assertNotEqual(finer['asset'], meta['content']['asset'])

    def test_round_trip(self):
        a = export.read(self.path)
        self.assertEqual(sorted(a['lods']), [0, 1, 2, 3])
        self.assertEqual(set(a['textures']), {'albedo', 'normal', 'orm'})
        self.assertEqual(a['meta']['id'], 'test_crate')
        L0 = a['lods'][0]
        self.assertLess(np.abs(np.linalg.norm(L0['N'], axis=1) - 1).max(), 1e-3)
        self.assertEqual(L0['I'].max() + 1, len(L0['P']))
        self.assertGreaterEqual(L0['P'][:, 1].min(), -1e-6)      # bottom_center pivot
        self.assertEqual(len(a['shapes']), 1)                    # the handle does not collide

    def test_deterministic(self):
        with tempfile.TemporaryDirectory() as t:
            again = build.build(SMALL, t, texture_max=128, preview=False, log=lambda *a: None)
            self.assertEqual(open(again['file'], 'rb').read(), open(self.path, 'rb').read())

    def test_group0_is_drawable(self):
        b = open(self.path, 'rb').read()
        g0 = export.read(self.path)['meta']['groups'][0]
        part = export.read(b[:g0['size']])
        coarsest = max(export.read(self.path)['lods'])
        self.assertEqual(list(part['lods']), [coarsest])
        self.assertEqual(set(part['textures']), {'albedo', 'normal', 'orm'})
        self.assertTrue(part['shapes'])
        for c in export.read(self.path)['chunks']:
            if c['group'] > 0: self.assertGreaterEqual(c['offset'], g0['size'])

    def test_validate_catches_defects(self):
        a = export.read(self.path)
        meta = a['meta']
        L0 = a['lods'][0]
        def write(R, name):
            p = os.path.join(self.tmp.name, name + '.yda')
            R = dict(R); R.setdefault('ranges', [(0, 0, R['I'].size)])
            col = np.full((len(R['P']), 4), 255, np.uint8)
            lods = [dict(R=R, colour=col, error_m=0.0, distance_m=0.0)]
            tex = {s: (fmt, w, [lv[k][2] for k in sorted(lv)]) for s, lv in a['textures'].items() for fmt, w in [lv[0][:2]]}
            m = dict(meta); m['lods'] = m['lods'][:1]
            export.write(p, m, lods, tex, a['shapes'])
            return {c['code']: c['status'] for c in validate.check(p)['checks']}
        R = dict(P=L0['P'], N=-L0['N'], Tn=L0['Tn'], UV0=L0['UV0'], UV1=L0['UV1'], I=L0['I'])
        self.assertEqual(write(R, 'flipped')['NORMALS'], 'fail')
        R = dict(R, N=L0['N'], UV0=(L0['UV0'] % 0.5) * 2)   # four quadrants folded onto one: charts on top of each other
        self.assertEqual(write(R, 'overlap')['UV_OVERLAP'], 'fail')
        P = L0['P'].copy(); P[0] = np.nan
        self.assertEqual(write(dict(R, P=P, UV0=L0['UV0']), 'nan')['NAN'], 'fail')

    def test_trim_mode(self):
        r = {"id": "test_trim", "class": "kit", "materials": {"concrete": "concrete", "steel": "galvanized"},
             "texture": {"mode": "trim", "size": 128, "density": 128, "strips": {"concrete": [0, 0.7], "steel": [0.7, 1.0]}},
             "parts": [{"shape": "box", "size": [2, 1, 0.2], "material": "concrete", "at": [0, 0.5, 0]},
                       {"shape": "box", "size": [2, 0.1, 0.24], "material": "steel", "at": [0, 1.05, 0]}],
             "collision": {"mode": "mesh"}}
        with tempfile.TemporaryDirectory() as t:
            rep = build.build(r, t, preview=False, log=lambda *a: None)
            self.assertNotEqual(rep['status'], 'fail', [c for c in rep['checks'] if c['status'] != 'pass'])
            a = export.read(rep['file'])
            v = a['lods'][0]['UV0'][:, 1]
            self.assertTrue(((v >= 0) & (v <= 1)).all())

    def test_collision_proxies(self):
        # a U-shaped frame: authored boxes keep the opening open, a hull proxy is kept as a hull
        r = {"id": "test_proxies", "class": "kit", "materials": {"steel": "galvanized"},
             "parts": [{"shape": "box", "size": [0.2, 1.9, 0.2], "material": "steel", "at": [-0.6, 0.95, 0]},   # apart from the head
                       {"shape": "box", "size": [0.2, 1.9, 0.2], "material": "steel", "at": [0.6, 0.95, 0]},
                       {"shape": "box", "size": [1.4, 0.2, 0.2], "material": "steel", "at": [0, 2.1, 0]}],
             "collision": {"mode": "proxies", "proxies": [
                 {"min": [-0.7, 0, -0.1], "max": [-0.5, 2, 0.1]}, {"min": [0.5, 0, -0.1], "max": [0.7, 2, 0.1]},
                 {"points": [[-0.7, 2, -0.1], [0.7, 2, -0.1], [0.7, 2.2, -0.1], [-0.7, 2.2, -0.1],
                             [-0.7, 2, 0.1], [0.7, 2, 0.1], [0.7, 2.2, 0.1], [-0.7, 2.2, 0.1]]}]}}
        with tempfile.TemporaryDirectory() as t:
            rep = build.build(r, t, preview=False, log=lambda *a: None)
            self.assertNotEqual(rep['status'], 'fail', [c for c in rep['checks'] if c['status'] != 'pass'])
            sh = export.read(rep['file'])['shapes']
            self.assertEqual([s['type'] for s in sh], ['box', 'box', 'hull'])
            for got, want in zip(sh[0]['center'], [-0.6, 1.0, 0.0]): self.assertAlmostEqual(got, want, places=6)   # as authored (float32)
            for s in sh[:2]: self.assertGreaterEqual(abs(s['center'][0]) - s['half'][0], 0.5 - 1e-9)   # the opening is free
            with self.assertRaises(ValueError):
                build.build(dict(r, id='test_proxies_pivot', pivot='bottom_center'), t, preview=False, log=lambda *a: None)

    def test_bad_recipes(self):
        from yda import spec
        for bad in ({}, dict(SMALL, id='Bad Id'), dict(SMALL, **{'class': 'giant'}),
                    dict(SMALL, parts=[{"shape": "box", "size": [1, 1, 1], "material": "nope"}])):
            with self.assertRaises(ValueError): spec.defaults(bad)



class CacheKeys(unittest.TestCase):
    def test_textures_keyed_on_material_code(self):
        # a change to material synthesis alone (material.py) once left built files "up to date" with old texels
        from yda import cache
        missing = set(cache.CODE['material']) - set(cache.CODE['textures'])
        self.assertFalse(missing, missing)
        self.assertIn('bake.py', cache.CODE['textures'])


if __name__ == '__main__':
    unittest.main()
