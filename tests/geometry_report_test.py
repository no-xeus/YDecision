import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from geometry_compare import pose_hash
from geometry_report import report, validate_frames


class ReplayTest(unittest.TestCase):
    def test_transient_overflow(self):
        frame = dict(frame=0, resident=4096, patches=340, plants=810, grass_detail=512, pending=384)
        validate_frames([frame])
        for bad in (dict(frame=1), dict(patches=4097), dict(uploads_unused=float("nan")),
                    dict(uploaded=65), dict(plants=10), dict(grass_detail=513), dict(pending=385)):
            with self.assertRaises(ValueError):
                validate_frames([frame | bad, frame | dict(frame=1)])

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
