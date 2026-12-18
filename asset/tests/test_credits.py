"""Material credits by asset (yda.library.credits; yd-asset material credits)."""
import json, os, sys, tempfile, unittest
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda.library import credits as C, materials as L   # noqa: E402


def manifest(d, id, provider, authors=None, title='T'):
    m = dict(schema=L.SCHEMA, id=id, title=title, provider=provider, source_url='https://example.invalid/a/' + id, licence='CC0-1.0',
             authors=authors, acquired='2026-12-18', purpose='test', channels={})
    json.dump(m, open(os.path.join(d, id + '.json'), 'w'))


class Credits(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(); d = self.tmp.name
        self.lib = os.path.join(d, 'lib'); os.makedirs(self.lib)
        manifest(self.lib, 'ph_cloth', 'polyhaven', ['A. Maker', 'B. Scanner'], 'Cloth')
        manifest(self.lib, 'acg_steel', 'ambientcg', None, 'Steel 001')
        self.repo = os.path.join(d, 'repo'); os.makedirs(os.path.join(self.repo, 'asset', 'things'))
        json.dump({"id": "seat", "materials": {"fabric": {"source": "ph_cloth"}, "frame": {"source": "acg_steel"}, "paint": "painted_black"}},
                  open(os.path.join(self.repo, 'asset', 'things', 'seat.json'), 'w'))
        json.dump({"id": "crate", "materials": {"m": {"source": "mystery_material"}}}, open(os.path.join(self.repo, 'asset', 'things', 'crate.json'), 'w'))
        os.makedirs(os.path.join(self.repo, 'asset', 'workspaces', 'door'))
        json.dump({"id": "door", "pieces": {}, "materials": {"seal": {"spec": {"source": "acg_steel"}}}},
                  open(os.path.join(self.repo, 'asset', 'workspaces', 'door', 'workspace.json'), 'w'))
        self.env = os.environ.get('YD_MATERIALS'); os.environ['YD_MATERIALS'] = self.lib

    def tearDown(self):
        if self.env is None: os.environ.pop('YD_MATERIALS', None)
        else: os.environ['YD_MATERIALS'] = self.env
        self.tmp.cleanup()

    def test_named_and_unnamed_authors(self):
        ph, acg = C.credit(L.load('ph_cloth')), C.credit(L.load('acg_steel'))
        self.assertEqual(ph['authors'], ['A. Maker', 'B. Scanner']); self.assertEqual(ph['author_source'], 'provider API')
        self.assertEqual(acg['authors'], []); self.assertIn('publishes as itself', acg['author_source'])
        self.assertFalse(ph['credit_required'])
        self.assertIn('Steel 001 from ambientCG.com', acg['suggested_line'])

    def test_by_asset(self):
        r = C.by_asset(self.repo)
        self.assertEqual(sorted(u['material'] for u in r['assets']['seat']), ['acg_steel', 'ph_cloth'])
        self.assertIn('door (workspace, not built)', r['assets'])
        self.assertEqual(r['materials']['acg_steel']['used_by'], ['door (workspace, not built)', 'seat'])
        self.assertEqual([(u['asset'], u['source']) for u in r['unknown']], [('crate', 'mystery_material')])
        sheet = C.markdown(r)
        self.assertIn('## seat', sheet); self.assertIn('A. Maker, B. Scanner', sheet); self.assertIn('Unknown provenance', sheet)


if __name__ == '__main__':
    unittest.main()
