"""Component catalogue (PA6): validation, deterministic search and filters, stale and unbuilt detection."""
import json, os, shutil, sys, tempfile, unittest
from unittest import mock
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda.library import catalog as C


def comp(id, cat, tags, size, kinds, yda=None, licence='project'):
    return dict(schema=C.SCHEMA, id=id, title=id.replace('_', ' '), category=cat, tags=tags, size_m=size,
                asset=dict(recipe='x.json', yda=yda), interfaces=[dict(kind=k, name=k) for k in kinds], provenance=dict(source='test', licence=licence))


class Catalog(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix='ydcomp-test-')
        for c in (comp('test_toggle', 'switch', ['toggle', 'lever'], [0.01, 0.01, 0.02], ['hinge']),
                  comp('test_knob', 'knob', ['rotary'], [0.03, 0.03, 0.02], ['rotary'], yda='/nonexistent/test_knob.yda'),
                  comp('test_big_knob', 'knob', ['rotary', 'large'], [0.08, 0.08, 0.04], ['rotary', 'grip'], licence=''),
                  comp('test_crate', 'container', ['crate', 'cargo'], [1.0, 0.5, 0.6], ['socket'])):
            with open(os.path.join(self.tmp, c['id'] + '.json'), 'w') as f: json.dump(c, f)
        self.env = mock.patch.dict(os.environ, YD_COMPONENTS=self.tmp); self.env.start()

    def tearDown(self): self.env.stop(); shutil.rmtree(self.tmp)

    def ids(self, rows): return [r['id'] for r in rows if r['id'].startswith('test_')]

    def test_search(self):
        a = C.search('rotary knob'); self.assertEqual(self.ids(a)[:2], ['test_big_knob', 'test_knob'])
        self.assertEqual(a, C.search('rotary knob'))                                   # deterministic
        self.assertEqual(self.ids(C.search('knob', max_size=0.05)), ['test_knob'])
        self.assertEqual(self.ids(C.search('', interface='socket', limit=100)), ['test_crate'])
        self.assertEqual(self.ids(C.search('', category='switch', limit=100)), ['test_toggle'])
        self.assertEqual(self.ids(C.search('submarine')), [])

    def test_inspect_problems(self):
        self.assertTrue(any(p.startswith('NOT_BUILT') for p in C.inspect('test_knob')['problems']))
        self.assertTrue(any(p.startswith('PROVENANCE') for p in C.inspect('test_big_knob')['problems']))
        bad = comp('test_bad', 'spaceship', [], [1, 1, 1], ['teleport'])
        p = os.path.join(self.tmp, 'bad.json')
        with open(p, 'w') as f: json.dump(bad, f)
        with self.assertRaises(ValueError) as e: C.register(p)
        self.assertIn('CATEGORY', str(e.exception)); self.assertIn('INTERFACE', str(e.exception))


if __name__ == '__main__':
    unittest.main()
