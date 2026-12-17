"""Run with blender -b --factory-startup --python-exit-code 1 -P THIS_FILE -- PACKAGE."""
import json
import math
from pathlib import Path
import sys

import numpy as np
from mathutils import Matrix
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "asset"))
from yda import export
from yda.hull import Hull


def mesh(package, file):
    lod = export.read(package / file)["lods"][0]
    return lod["P"], lod["I"].tolist()


def envelope(spec):
    hull = Hull(spec)
    # Span the openings on the original sample grid for the stowed fit check.
    skin = hull.surface(keep=np.ones_like(hull.cell_mask()))
    return BVHTree.FromPolygons(skin.P, skin.T.tolist(), all_triangles=True)


def stowed_clearance(tree, points):
    clearance = math.inf
    for x, y, z in points:
        bottom = tree.ray_cast((x, -10, z), (0, 1, 0))[0]
        top = tree.ray_cast((x, 10, z), (0, -1, 0))[0]
        if bottom is None or top is None:
            raise ValueError("stowed wheelset outside the hull planform")
        clearance = min(clearance, y - bottom.y, top.y - y)
    return clearance


def check(package):
    ship = json.loads((package / "msf33_study.ship.json").read_text())
    dressing = json.loads((package / "dressing.json").read_text())

    cockpit, faces = mesh(package, dressing["rooms"]["cockpit"])
    cockpit_tree = BVHTree.FromPolygons(cockpit, faces, all_triangles=True)
    skin = None
    for file in dressing["whole_exterior"]:
        points, faces = mesh(package, file)
        points += dressing["offsets"].get(file, [0, 0, 0])
        tree = BVHTree.FromPolygons(points, faces, all_triangles=True)
        if tree.overlap(cockpit_tree):
            raise ValueError(f"{file} intersects the cockpit at rest")
        if file == "msf33_exterior.yda":
            skin = tree
    if skin is None:
        raise ValueError("fixed exterior missing")
    hinges = {j["id"]: j for j in ship["joints"]}
    wheels, faces = mesh(package, dressing["types"]["msf_gear"])
    shell = json.loads((package / "recipes/msf33_exterior.json").read_text())
    body = envelope(shell["hulls"]["body"])
    nacelle = envelope(next(part for part in shell["parts"] if part["name"] == "nacelle"))
    for component in ship["components"]:
        if component["type"] != "msf_gear":
            continue
        joint = hinges[component["joint"]]
        pivot = np.array(joint["at"])
        rest = wheels + component["at"]
        ground = rest[:, 1].min()
        if abs(ground + 1.78) > 0.001:
            raise ValueError(f"{component['id']} wheel bottom at {ground:.4f} m")
        lo, hi = joint["limits"]
        samples = math.ceil(hi - lo) + 1
        far = max((lo, hi), key=lambda value: abs(value - joint["rest"]))
        for angle in np.linspace(joint["rest"], far, samples):
            rotation = Matrix.Rotation(math.radians(angle - joint["rest"]), 3, joint["axis"])
            posed = (rest - pivot) @ np.asarray(rotation).T + pivot
            leg = BVHTree.FromPolygons(posed, faces, all_triangles=True)
            if skin.overlap(leg):
                raise ValueError(f"{component['id']} intersects the fixed skin at {angle:g} degrees")
        nose = component["id"] == "gear_nose"
        # Both nacelles come from the same starboard hull recipe.
        posed[:, 0] = np.abs(posed[:, 0]) if not nose else posed[:, 0]
        clearance = stowed_clearance(body if nose else nacelle, posed)
        if clearance <= 0:
            raise ValueError(f"{component['id']} protrudes from the hull when stowed ({clearance:.3f} m)")
        print(f"{component['id']} clears the fixed skin at {samples} poses. Wheel bottom {ground:.3f} m. "
              f"Minimum stowed vertical clearance {clearance:.3f} m.")
    print("Cockpit clears the fixed shell, canopy and control surfaces at rest.")


if __name__ == "__main__":
    check(Path(sys.argv[sys.argv.index("--") + 1]))
