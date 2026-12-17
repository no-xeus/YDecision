"""Recipe "surface": opaque by default; glazing takes an opacity 0..1 and is refused otherwise."""
import os, sys, unittest
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import spec

BASE = {"id": "pane_test", "class": "prop", "materials": {"glass": "painted_black"},
        "parts": [{"name": "p", "shape": "box", "size": [1, 1, 0.01]}]}


class Surface(unittest.TestCase):
    def test_default_opaque(self):
        self.assertEqual(spec.defaults(BASE)['surface'], {'kind': 'opaque'})

    def test_glazing_opacity(self):
        r = spec.defaults(dict(BASE, surface={'kind': 'glazing'}))
        self.assertEqual(r['surface'], {'kind': 'glazing', 'opacity': 0.08})
        self.assertEqual(spec.defaults(dict(BASE, surface={'kind': 'glazing', 'opacity': 0.3}))['surface']['opacity'], 0.3)

    def test_refused(self):
        for bad in ({'kind': 'frosted'}, {'kind': 'glazing', 'opacity': 1.5}, {'kind': 'glazing', 'opacity': 'x'}):
            with self.assertRaises(ValueError):
                spec.defaults(dict(BASE, surface=bad))


if __name__ == '__main__':
    unittest.main()
