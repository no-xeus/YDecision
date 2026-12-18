"""Generate an original rough rock vault along -Z. Origin on the path centreline."""
import argparse
import json
import math
from pathlib import Path
import subprocess
import sys


def vault(length, clearance, seed):
    if not (1 <= length <= 80 and 2.4 <= clearance <= 10):
        raise ValueError("length or clearance outside trial range")
    rings, sides = math.ceil(length * 2), 32
    vertices, faces = [], []
    for layer in range(2):
        for i in range(rings + 1):
            t = i / rings
            for j in range(sides):
                a = 2 * math.pi * j / sides
                bend = .24 * math.sin(9*t + seed)
                r = clearance + 2.35*layer + .23*math.sin(5*a+7*t) + .11*math.cos(11*a-17*t+seed)
                r += (.12+.15*layer)*math.sin(13*a + 3*i + seed)
                x = r * math.cos(a) + bend
                y = .4 + r * math.sin(a)
                z = length*(.5-t) + .14*math.sin(3*a+seed)
                vertices.append((x, y, z))

    def quad(a, b, c, d, flip):
        faces.extend([(a, c, b), (a, d, c)] if flip else [(a, b, c), (a, c, d)])

    size = sides*(rings+1)
    for i in range(rings+1):
        for j in range(sides):
            a = 1 + i*sides+j
            b = 1 + i*sides+(j+1) % sides
            if i < rings:
                quad(a, b, b+sides, a+sides, False)
                quad(a+size, b+size, b+size+sides, a+size+sides, True)
            if i in (0, rings):
                quad(a, a+size, b+size, b, i == rings)
    return vertices, faces


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("out", type=Path)
    parser.add_argument("--length", type=float, default=22)
    parser.add_argument("--clearance", type=float, default=2.65)
    parser.add_argument("--seed", type=int, default=4)
    args = parser.parse_args()
    args.out.mkdir(exist_ok=True, parents=True)
    for name, length in (("tunnel", args.length), ("arch", 4)):
        verts, tris = vault(length, args.clearance, args.seed)
        with (args.out / (name+".obj")).open("w") as f:
            for v in verts:
                print("v", *v, file=f)
            for face in tris:
                print("f", *face, file=f)
        recipe = dict(id=name, **{"class": "kit"}, description="Original procedural weathered rock passage",
                      provenance=dict(source="procedural", author="YD", licence="project"),
                      materials=dict(rock=dict(preset="rock_granite", variation=.3, scale=.8,
                                     layers=[dict(type="height", kind="ridged", amp=.018, scale=.25, octaves=4)])),
                      parts=[dict(name="vault", shape="import", file=name+".obj", material="rock")],
                      lod=dict(ratios=[1]), collision=dict(mode="mesh"), bake=dict(ao=False))
        path = args.out / (name+".json")
        path.write_text(json.dumps(recipe))
        tool = Path(__file__).resolve().parents[1] / "asset/yd-asset"
        subprocess.run([sys.executable, "-B", tool, "build", path, "-o", args.out,
                        "--no-blender", "--texture-max", "512"], check=True)
