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
        recorded=frame | dict(stones=25,stone_calls=2,dispatches=5,admitted_ms=3,latency_ms=1,draw_calls=346)
        validate_frames([recorded])
        for bad in (dict(dispatches=227), dict(admitted_ms=0), dict(stone_calls=0)):
            with self.assertRaises(ValueError):
                validate_frames([recorded | bad])
        for bad in (dict(frame=1), dict(patches=4097), dict(uploads_unused=float("nan")),
                    dict(stones=16385), dict(stone_calls=3), dict(uploaded=65), dict(plants=10), dict(grass_detail=513), dict(pending=385)):
            with self.assertRaises(ValueError):
                validate_frames([frame | bad, frame | dict(frame=1)])

    def test_flight_only(self):
        with tempfile.TemporaryDirectory() as folder:
            p = Path(folder)
            for name, count in (("descent",1320), ("turns",240)):
                with (p / (name+".jsonl")).open("w") as file:
                    for i in range(count):
                        print(json.dumps(dict(frame=i, patches=5, resident=6, cpu_ms=2, wall_ms=3,
                                              gpu_ms=4, vram_bytes=5, eye=[0,0,0], uploaded=0, missing=0)), file=file)
            data = report(p, flight_only=True)
            self.assertEqual(data["turns"]["gpu_ms"], [4,4,4])
            with self.assertRaises(ValueError):
                report(p)
            (p / "descent.jsonl").write_text("")
            with self.assertRaises(ValueError):
                report(p, flight_only=True)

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
