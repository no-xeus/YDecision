"""Audit --landing evidence. The first 900 poses are scripted."""
import csv
import json
from pathlib import Path
import sys

from geometry_report import validate_frames


def report(folder):
    samples = [json.loads(row) for row in (folder / "landing.jsonl").read_text().splitlines()]
    validate_frames(samples)
    with (folder / "flight.csv").open() as f:
        flight = list(csv.DictReader(f))
    if len(samples) != 1620 or len(flight) != len(samples):
        raise ValueError("incomplete landing")
    for i, (row, pose) in enumerate(zip(flight, samples)):
        if int(row["frame"]) != i or int(row["scripted"]) != int(i < 900):
            raise ValueError("incorrect landing phase")
        if int(row["rescues"]) or int(row["terrain_pending"]) != pose["missing"]:
            raise ValueError("rescue or inconsistent capture")
    if int(flight[-1]["legs"]) < 3 or float(flight[-1]["speed_m_s"]) >= .1:
        raise ValueError("landing did not settle")

    def interval(frames):
        def stats(name):
            values = sorted(x[name] for x in frames)
            return [round(values[round(q * (len(values)-1))], 4) for q in (.5, .95, .99)]
        return dict(frames=len(frames), cpu_ms=stats("cpu_ms"), gpu_ms=stats("gpu_ms"),
                    wall_ms=stats("wall_ms"), pending_frames=sum(bool(x["missing"]) for x in frames),
                    peak_wait_ms=max(x["admitted_ms"] for x in frames),
                    peak_resident=max(x["resident"] for x in frames),
                    peak_queue=max(x["pending"] for x in frames),
                    peak_vram=max(x["vram_bytes"] for x in frames),
                    peak_assets_pending=max(x["asset_pending"] for x in frames),
                    peak_draw_calls=max(x["draw_calls"] for x in frames),
                    peak_dispatches=max(x["dispatches"] for x in frames))
    return dict(approach=interval(samples[:900]), terminal=interval(samples[900:]),
                contact_frame=next(i for i, r in enumerate(flight) if int(r["legs"])),
                end=flight[-1])


if __name__ == "__main__":
    print(json.dumps(report(Path(sys.argv[1])), indent=2))
