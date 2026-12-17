"""Workspaces (PA1): review authority without Blender; with Blender (YD_BLENDER or blender on the PATH), a headless
rebuild of the fixture workspace, native builds per piece, incremental rebuilds, captures and the seated figure."""
import json, os, shutil, sys, tempfile, unittest
from unittest import mock
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import workspace as W, blender

FIXTURE = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'workspace_fixture')


class Workspace(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix='ydws-test-')
        self.ws = os.path.join(self.tmp, 'ws_fixture'); shutil.copytree(FIXTURE, self.ws)
        self.env = mock.patch.dict(os.environ, YD_WORKSPACE_BUILD=os.path.join(self.tmp, 'build'), YDA_CACHE=os.path.join(self.tmp, 'cache'))
        self.env.start()

    def tearDown(self):
        self.env.stop(); shutil.rmtree(self.tmp)

    def test_review_authority(self):
        with self.assertRaises(ValueError): W.review(self.ws, 'pod', state='production_approved', by='agent')
        with self.assertRaises(ValueError): W.review(self.ws, 'pod', state='visually_accepted', by='tool')
        with self.assertRaises(ValueError): W.review(self.ws, 'pod', state='approved')
        e = W.review(self.ws, 'pod', gate='B', state='visual_review_required', notes='silhouette checked, nose too blunt')
        self.assertEqual(W.load(self.ws)['status']['pod']['state'], 'visual_review_required')
        self.assertEqual(e['gate'], 'B')

    def test_create_refuses_bad_input(self):
        with self.assertRaises(ValueError): W.create('Bad Id', 'prop', root=self.tmp)
        with self.assertRaises(ValueError): W.create('fine_id', 'spaceship', root=self.tmp)
        ws = W.create('fine_id', 'machinery', root=self.tmp)
        self.assertTrue(os.path.exists(os.path.join(ws['_dir'], 'scripts', '010_start.py')))

    @unittest.skipIf(blender.find() is None, 'needs Blender')
    def test_build_incremental_capture_figure(self):
        r = W.build(self.ws, texture_max=128, log=None, blender=False)
        self.assertEqual(sorted(r['pieces']), ['hatch', 'pod'])
        for p in r['pieces'].values(): self.assertNotEqual(p['status'], 'fail', p)
        self.assertEqual(r['pieces']['hatch']['binds'], {'joint': {'pod.hatch': 'hatch_hinge'}})
        self.assertAlmostEqual(r['landmarks']['nose_tip'][2], -0.62, places=4)
        self.assertEqual(W.load(self.ws)['status']['pod']['state'], 'technically_validated')
        # Unchanged sources: nothing is rebuilt.
        r2 = W.build(self.ws, texture_max=128, log=None, blender=False)
        self.assertFalse(any(p['rebuilt'] or p['glb_changed'] for p in r2['pieces'].values()), r2['pieces'])
        # Only the hatch changes: only the hatch is rebuilt.
        s = os.path.join(self.ws, 'scripts', '020_details.py')
        with open(s) as f: src = f.read()
        with open(s, 'w') as f: f.write(src.replace('thickness=0.006', 'thickness=0.008'))
        r3 = W.build(self.ws, texture_max=128, log=None, blender=False)
        self.assertTrue(r3['pieces']['hatch']['rebuilt']); self.assertFalse(r3['pieces']['pod']['rebuilt'])
        # Unmapped material: refused by name.
        ws = W.load(self.ws); ws['materials'].pop('skin'); W.save(ws)
        with self.assertRaises(ValueError) as e: W.build(self.ws, texture_max=128, log=None, blender=False)
        self.assertIn('MATERIAL_UNMAPPED', str(e.exception))

    @unittest.skipIf(blender.find() is None, 'needs Blender')
    def test_capture_and_seated_figure(self):
        out = os.path.join(self.tmp, 'cap')
        rep = W.run(W.load(self.ws), [dict(do='figure', pose='seated', eye=[0, 0.93, -3.98], reach={'near': [0.2, 0.45, -4.3], 'far': [0, 0.9, -5.0]}),
                                     dict(do='capture', out=out, views=['top', 'left'], modes=['clay', 'silhouette'], size=96, objects=['pod.shell'])])
        f = rep['steps'][0]
        self.assertEqual(f['measure']['eye'], [0.0, 0.93, -3.98])
        self.assertTrue(f['reach']['near']['reachable']); self.assertFalse(f['reach']['far']['reachable'])
        cap = rep['steps'][1]['capture']
        self.assertEqual(len(cap['shots']), 4)
        self.assertTrue(all(os.path.exists(os.path.join(out, s['file'])) for s in cap['shots']))
        top = next(s for s in cap['shots'] if s['camera']['view'] == 'top')
        self.assertAlmostEqual(top['camera']['metres_per_px'] * 96, top['camera']['ortho_scale'], places=6)


if __name__ == '__main__':
    unittest.main()
