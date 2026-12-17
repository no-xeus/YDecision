"""Material library (PA4/PA5): acquisition from a local fixture provider, manifests and provenance, the store, colour
spaces, normal-map conventions and orientation, projection at physical scale, provider failures, and a recipe built with
a library source. Nothing here touches the network: YD_OFFLINE is set and the fixture provider reads a temp folder."""
import json, os, shutil, sys, tempfile, unittest
from unittest import mock
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import texture
from yda.library import materials as L, net, providers, store, texset

S = 32


def _fixture(root, id, normal='gl', tag='metal'):
    """A 32 px set: albedo sRGB 128 grey with a red block top-left; height rising to the right; matching normal map."""
    d = os.path.join(root, id); os.makedirs(d)
    alb = np.full((S, S, 3), 128, np.uint8); alb[:4, :4] = [255, 0, 0]
    texture.png(os.path.join(d, 'albedo.png'), alb)
    # Height rises with s (to the right): an OpenGL normal leans toward -x, i.e. away from the rise.
    n = np.array([-0.5, 0, 1.0]); n /= np.linalg.norm(n)
    nm = np.tile(n, (S, S, 1)).copy()
    nm[S // 2:, :, :] = [0, 0.5 / np.hypot(0.5, 1), 1 / np.hypot(0.5, 1)]   # bottom half of the picture leans toward +y (up the picture)
    if normal == 'dx': nm[..., 1] *= -1
    texture.png(os.path.join(d, 'normal_%s.png' % normal), np.round((nm * 0.5 + 0.5) * 255).astype(np.uint8))
    texture.png(os.path.join(d, 'rough.png'), np.full((S, S, 1), 102, np.uint8))
    with open(os.path.join(d, 'candidate.json'), 'w') as f: json.dump(dict(title='Fixture %s' % id, tags=[tag, 'painted'], coverage_m=[0.5, 0.5]), f)


class Library(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix='ydlib-test-')
        self.env = mock.patch.dict(os.environ, YD_LIBRARY=os.path.join(self.tmp, 'store'), YD_OFFLINE='1',
                                   YD_FIXTURE_LIBRARY=os.path.join(self.tmp, 'fixtures'), YD_MATERIALS=os.path.join(self.tmp, 'manifests'))
        self.env.start()
        _fixture(os.path.join(self.tmp, 'fixtures'), 'panel', 'gl')
        _fixture(os.path.join(self.tmp, 'fixtures'), 'panel_dx', 'dx')
        _fixture(os.path.join(self.tmp, 'fixtures'), 'fabric', 'gl', tag='fabric')

    def tearDown(self):
        self.env.stop(); shutil.rmtree(self.tmp)

    def acquire(self, id='panel'):
        return L.acquire('fixture', id, purpose='test', out_dir=os.path.join(self.tmp, 'manifests'), log=lambda *a: None)

    def test_search_is_deterministic_and_marks_cache(self):
        r = L.search('worn painted metal', provider='fixture')
        self.assertEqual([c['id'] for c in r['results']][:2], ['panel', 'panel_dx'])
        self.assertFalse(r['results'][0]['cached'])
        self.acquire()
        self.assertTrue(L.search('worn painted metal', provider='fixture')['results'][0]['cached'])

    def test_manifest_provenance_and_store(self):
        m = self.acquire()
        self.assertEqual(m['schema'], 'ydmat/1'); self.assertEqual(m['id'], 'fx_panel')
        self.assertEqual(m['coverage_origin'], 'provider'); self.assertEqual(m['normal'], 'gl')
        self.assertEqual(sorted(m['channels']), ['albedo', 'normal_gl', 'rough'])
        self.assertEqual(m['channels']['albedo']['colour'], 'srgb'); self.assertEqual(m['channels']['rough']['colour'], 'linear')
        self.assertIn('metal', m['defaults']); self.assertIn('ao', m['defaults'])
        self.assertEqual(L.verify(m), [])
        blobs = store.usage()['blobs']['files']
        self.acquire()
        self.assertEqual(store.usage()['blobs']['files'], blobs, 'a second acquisition stores nothing new')
        self.assertTrue(L.inspect(L.load('fx_panel'))['distribution_ready'])

    def test_unknown_provenance_blocks_distribution(self):
        m = self.acquire()
        m2 = dict(m, licence=None)
        self.assertTrue(any(p.startswith('LICENCE') for p in L.verify(m2)))
        m3 = json.loads(json.dumps({k: v for k, v in m.items() if k != '_path'}))
        m3['channels']['rough']['sha256'] = '0' * 64
        self.assertTrue(any(p.startswith('MISSING') for p in L.verify(m3)))
        with self.assertRaises(net.NetError):        # offline, a missing blob cannot be fetched again
            L.fetch(dict(m3, channels={'rough': dict(m3['channels']['rough'], url='https://example.invalid/r.png')}))

    def test_colour_space_and_defaults(self):
        t = L.texels(self.acquire())
        self.assertAlmostEqual(float(t['albedo'][S - 1, S - 1, 0]), texture.linear(128 / 255.0), places=4)   # sRGB decoded
        self.assertAlmostEqual(float(t['rough'][0, 0]), 102 / 255.0, places=4)                             # data read as stored
        self.assertTrue(np.all(t['metal'] == 0)); self.assertTrue(any(s.startswith('metal') for s in t['made']))

    def test_dx_and_gl_agree(self):
        a = L.texels(self.acquire('panel')); b = L.texels(self.acquire('panel_dx'))
        self.assertLess(float(np.abs(a['normal'] - b['normal']).max()), 0.02)

    def project(self, P, N, T, B, **kw):
        return texset.project(dict(dict(source='fx_panel'), **kw), np.asarray(P, float), np.asarray(N, float),
                              np.asarray(T, float), np.asarray(B, float), texel=0.5 / S)

    def test_orientation_top_left(self):
        self.acquire()
        # On a +z face, s = x / 0.5 and t = y / 0.5: the red block is top-left of the picture, at small x and y just under a tile.
        g = self.project([[0.02, 0.49, 0], [0.4, 0.1, 0]], [[0, 0, 1]] * 2, [[1, 0, 0]] * 2, [[0, 1, 0]] * 2, projection='z')
        self.assertGreater(g['albedo'][0, 0], 0.9); self.assertLess(g['albedo'][1, 0], 0.3)

    def test_normal_leans_away_from_the_rise_on_every_face(self):
        self.acquire()
        pts = [[0.1, 0.4, 0]]          # top half of the picture: leans toward -s
        for N, T, B in (([0, 0, 1], [1, 0, 0], [0, 1, 0]), ([0, 0, -1], [-1, 0, 0], [0, 1, 0])):
            g = self.project(pts, [N], [T], [B], projection='z')
            # Tangent space follows the texel's own frame; along +s in world (u reversed on the far side) the normal leans back.
            s_dir = np.array([1, 0, 0]) * (1 if N[2] > 0 else -1)
            world = g['normal'][0, 0] * np.array(T) + g['normal'][0, 1] * np.array(B) + g['normal'][0, 2] * np.array(N)
            self.assertLess(float(world @ s_dir), -0.3, 'leans away from the rise (N %s)' % N)
            self.assertGreater(float(world @ np.array(N)), 0.8)

    def test_rotation_turns_the_lean(self):
        self.acquire()
        # Turned +90 degrees, (s, t) = (-y, x) / tile: the picture's +x points along world -y. At (0.4, 0.1) t = 0.8, in the
        # picture's top half, which leans toward its -x: world +y.
        g = self.project([[0.4, 0.1, 0]], [[0, 0, 1]], [[1, 0, 0]], [[0, 1, 0]], projection='z', rotate=90)
        self.assertGreater(float(g['normal'][0, 1]), 0.3); self.assertLess(abs(float(g['normal'][0, 0])), 0.1)

    def test_physical_scale_and_trim_period(self):
        m = self.acquire()
        self.assertEqual(texset.tile_size({}, m).tolist(), [0.5, 0.5])
        self.assertEqual(texset.tile_size({'tile_m': 0.3}, m, period=1.0).tolist()[0], 1 / 3)
        with self.assertRaises(ValueError): texset.tile_size({}, dict(m, coverage_m=None))
        with self.assertRaises(ValueError): self.project([[0, 0, 0]], [[0, 0, 1]], [[1, 0, 0]], [[0, 1, 0]], tile=1)

    def test_provider_outage_is_reported_not_raised(self):
        def down(*a, **k): raise net.NetError('UNREACHABLE', 'test outage')
        with mock.patch.object(net, 'get_json', down), mock.patch.dict(os.environ, YD_OFFLINE=''):
            r = L.search('brushed titanium')
        self.assertEqual(r['results'], []); self.assertEqual(sorted(r['errors']), ['ambientcg', 'polyhaven'])

    def test_incomplete_download_leaves_nothing(self):
        src = os.path.join(self.tmp, 'fixtures', 'panel', 'rough.png')
        dst = os.path.join(self.tmp, 'out.png')
        with self.assertRaises(net.NetError) as e:
            net.download('file://' + src, dst, size=os.path.getsize(src) + 1)
        self.assertEqual(e.exception.code, 'INCOMPLETE'); self.assertFalse(os.path.exists(dst)); self.assertFalse(os.path.exists(dst + '.part'))

    def test_ambientcg_zip_member_names(self):
        self.assertEqual(providers.AmbientCG.channel_of('Fabric030_1K-PNG_NormalGL.png'), 'normal_gl')
        self.assertEqual(providers.AmbientCG.channel_of('Fabric030_1K-PNG_Color.png'), 'albedo')
        self.assertIsNone(providers.AmbientCG.channel_of('Fabric030.usdc'))

    def test_recipe_with_a_library_source_builds_and_caches(self):
        from yda import build, cache
        self.acquire()
        r = dict(id='libtest_panel', **{'class': 'prop'}, materials={'paint': {'source': 'fx_panel', 'layers': [{'type': 'grime', 'amount': 0.3}]}},
                 parts=[dict(name='box', shape='box', size=[0.4, 0.3, 0.2])], texture=dict(max_size=64))
        out = os.path.join(self.tmp, 'assets'); c = cache.Cache(os.path.join(self.tmp, 'cache'))
        logs = []
        rep = build.build(r, out, texture_max=64, preview=False, log=logs.append, cache=c, blender=None)
        self.assertNotEqual(rep['status'], 'fail', [x for x in rep['checks'] if x['status'] == 'fail'])
        self.assertTrue(any('from fx_panel' in s for s in logs), logs)
        c.stats.clear()
        build.build(r, out, texture_max=64, preview=False, log=logs.append, cache=c, blender=None, force=True)
        self.assertGreaterEqual(c.stats['textures']['hit'], 1, c.stats)
        # New bytes under the same id are a different source: the textures are made again.
        m = L.load('fx_panel'); m['channels']['rough']['sha256'] = store.put_bytes(open(os.path.join(self.tmp, 'fixtures', 'fabric', 'albedo.png'), 'rb').read())
        m.pop('_path'); json.dump(m, open(os.path.join(self.tmp, 'manifests', 'fx_panel.json'), 'w'))
        c.stats.clear()
        build.build(r, out, texture_max=64, preview=False, log=logs.append, cache=c, blender=None, force=True)
        self.assertEqual(c.stats['textures']['hit'], 0, c.stats)


if __name__ == '__main__':
    unittest.main()
