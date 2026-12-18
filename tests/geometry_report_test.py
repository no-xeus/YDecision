import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from geometry_compare import pose_hash
from geometry_report import report


class ReplayTest(unittest.TestCase):
    def test_pose(self):
        with tempfile.TemporaryDirectory() as folder:
            p = Path(folder) / "geometry-snow-0.jsonl"
            def frame(index, x):
                return json.dumps(dict(frame=index, eye=[x,0,0], rotation=[1,0,0,0], fov=1))+"\n"
            p.write_text(frame(0, 1))
            original = pose_hash(p)
            p.write_text(frame(0, 1) + frame(1, 1))
            self.assertEqual(pose_hash(p), original)
            p.write_text(frame(0, 1) + frame(1, 1.00001))
            with self.assertRaises(ValueError):
                pose_hash(p)
            with self.assertRaises(ValueError):
                report(Path(folder))
            p = p.rename(p.with_name("geometry-local-0.jsonl"))
            with self.assertRaises(ValueError):
                pose_hash(p)
            p.rename(p.with_name("turns.jsonl"))
            self.assertNotEqual(pose_hash(p.with_name("turns.jsonl")), original)


if __name__ == "__main__":
    unittest.main()
