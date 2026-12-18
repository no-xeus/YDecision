"""Check replay identity and prevent partial runs from entering a comparison."""
import hashlib
import json
from pathlib import Path
import struct
import sys

from geometry_report import LOCAL, report

SITES = ("forest", "alpine", "canyon", "arch", "dunes", "snow", "cave", "recovery", "damage")
STILLS = {f"geometry-{s}-{n}" for s in SITES for n in range(5)}
IMAGES = STILLS | {f"descent_{i:02d}" for i in range(11)}


def pose_hash(path):
    digest = hashlib.sha256()
    for i, line in enumerate(path.read_text().splitlines()):
        row = json.loads(line)
        if row["frame"] != i:
            raise ValueError(f"{path} frame sequence")
        pose = struct.pack("<8d", *row["eye"], *row["rotation"], row["fov"])
        if path.stem in STILLS or path.stem in LOCAL:
            if i == 0:
                first = pose
            if pose != first:
                raise ValueError(f"{path} camera drift")
            if i:
                continue
        digest.update(pose)
    return digest.hexdigest()


def check(folder):
    data = report(folder)
    if set(data) == LOCAL:
        images = LOCAL
    elif set(data) == STILLS | {"turns", "descent"}:
        images = IMAGES
    else:
        raise ValueError("unexpected scene list")
    for image in images:
        file = folder / (image + ".png")
        with file.open("rb") as f:
            header = f.read(24)
        if header[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack(">2I", header[16:]) != (2560, 1440):
            raise ValueError(f"{file} size")
    return data


def compare(before, after):
    ref, trial = check(before), check(after)
    if ref.keys() != trial.keys():
        raise ValueError("different surveys")
    result = {}
    for key, sample in trial.items():
        name = key+".jsonl"
        pose = pose_hash(before/name)
        if pose != pose_hash(after/name):
            raise ValueError(f"{key} unmatched cameras")
        if sample["pending_high"] > 384 or sample["peak_resident"] > 4096 or sample["peak_plants"] > 216000:
            raise ValueError(f"{key} capacity exceeded")
        result[key] = dict(pose_sha256=pose, delta_draws=sample["terrain_draws"]-ref[key]["terrain_draws"],
                           gpu_p95_delta_ms=round(sample["gpu_ms"][1]-ref[key]["gpu_ms"][1], 4),
                           over_budget_p95=sample["gpu_ms"][1] > 16.67)
    return result


if __name__ == "__main__":
    print(json.dumps(compare(*map(Path, sys.argv[1:])), indent=2))
