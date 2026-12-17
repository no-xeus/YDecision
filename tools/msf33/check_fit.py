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


def interp(table, x):
    if x <= table[0][0]:
        return table[0][1]
    for (x0, y0), (x1, y1) in zip(table, table[1:]):
        if x <= x1:
            return y0 + (y1 - y0) * (x - x0) / (x1 - x0) if x1 > x0 else y1
    return table[-1][1]


def door_mesh(package, ship, joint):
    """The mesh bound to `joint`, in ship space at the joint's rest (authored about its origin)."""
    entry = next(a for a in ship["assets"] if a.get("joint") == joint["id"])
    points, tris = mesh(package, entry["id"] + ".yda")
    return points + np.asarray(entry["at"]), tris


def gap(a, b):
    """Nearest vertex distance between two point sets (an upper bound on the surfaces' gap)."""
    from mathutils.kdtree import KDTree
    tree = KDTree(len(b))
    for i, p in enumerate(b):
        tree.insert(p, i)
    tree.balance()
    return min(tree.find(p)[2] for p in a[::7])


def _chain(ship, joint_id, values):
    """Rotation and translation (ship space) of joint_id's frame, its parents applied, at `values` (others at rest)."""
    joints = {j["id"]: j for j in ship["joints"]}
    chain = []
    j = joints[joint_id]
    while j is not None:
        chain.append(j)
        j = joints.get(j.get("parent")) if j.get("parent") not in (None, "hull") else None
    R, t = np.eye(3), np.zeros(3)
    for j in reversed(chain):     # parent first; each child's pivot moves with its parent: x -> R (turn (x - a) + a) + t
        turn = np.asarray(Matrix.Rotation(math.radians(values.get(j["id"], j["rest"]) - j["rest"]), 3, j["axis"]))
        a = np.asarray(j["at"], float)
        R, t = R @ turn, R @ (a - turn @ a) + t
    return R, t


def controls_clear(package, ship, dressing, room, fixed_tree):
    """Each moving cockpit control, through the corners and middles of its range (both stick axes together), clear
    of the fixed cockpit; the glass clear of it too."""
    joints = {j["id"]: j for j in ship["joints"]}
    bound = {a["id"] + ".yda": a for a in ship["assets"] if "joint" in a}
    swept = [f for f in dressing["whole_exterior"] if f in bound]   # canopy, latches, doors, surfaces: as they move
    for file in room[1:] + swept:
        points, tris = mesh(package, file)
        if file not in bound:
            if BVHTree.FromPolygons(points, tris, all_triangles=True).overlap(fixed_tree):
                raise ValueError(f"{file} intersects the fixed cockpit")
            print(f"{file}: clear of the fixed cockpit.")
            continue
        entry = bound[file]
        points = points + np.asarray(entry["at"])
        axes = [joints[entry["joint"]]]
        while axes[-1].get("parent") not in (None, "hull"):
            axes.append(joints[axes[-1]["parent"]])
        grids = [np.linspace(*j["limits"], 5) for j in axes]
        poses = 0
        for combo in np.array(np.meshgrid(*grids)).reshape(len(axes), -1).T:
            values = {j["id"]: v for j, v in zip(axes, combo)}
            R, t = _chain(ship, entry["joint"], values)
            if BVHTree.FromPolygons(points @ R.T + t, tris, all_triangles=True).overlap(fixed_tree):
                raise ValueError(f"{file} hits the fixed cockpit at " + ", ".join(f"{k} {v:g}" for k, v in values.items()))
            poses += 1
        if file in room:
            print(f"{entry['id']}: clear of the fixed cockpit at {poses} poses of {', '.join(j['id'] for j in axes)}.")
    print(f"{len(swept)} moving exterior pieces (canopy, latches, doors, control surfaces) clear the fixed cockpit through their ranges.")


def check(package):
    ship = json.loads((package / "msf33_study.ship.json").read_text())
    dressing = json.loads((package / "dressing.json").read_text())

    room = dressing["rooms"]["cockpit"]
    room = [room] if isinstance(room, str) else room
    cockpit, faces = mesh(package, room[0])
    cockpit_tree = BVHTree.FromPolygons(cockpit, faces, all_triangles=True)
    controls_clear(package, ship, dressing, room, cockpit_tree)
    skin = None
    others = []
    for file in room[1:]:
        points, faces = mesh(package, file)
        others.append((file, BVHTree.FromPolygons(points + dressing["offsets"].get(file, [0, 0, 0]), faces, all_triangles=True)))
    for file in dressing["whole_exterior"]:
        points, faces = mesh(package, file)
        points += dressing["offsets"].get(file, [0, 0, 0])
        tree = BVHTree.FromPolygons(points, faces, all_triangles=True)
        if tree.overlap(cockpit_tree):
            raise ValueError(f"{file} intersects the cockpit at rest")
        for name, other in others:
            if tree.overlap(other):
                raise ValueError(f"{file} intersects {name} at rest")
        if file == "msf33_exterior.yda":
            skin = tree
    if skin is None:
        raise ValueError("fixed exterior missing")
    hinges = {j["id"]: j for j in ship["joints"]}
    wheels, faces = mesh(package, dressing["types"]["msf_gear"])
    shell = json.loads((package / "recipes/msf33_exterior.json").read_text())
    body = envelope(shell["hulls"]["body"])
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
        # This leg's doors (dependent joints), posed by their schedule at each angle of the sweep.
        own = [(j, door_mesh(package, ship, j)) for j in ship["joints"] if j.get("follows", {}).get("joint") == joint["id"]]
        least = math.inf
        for angle in np.linspace(joint["rest"], far, samples):
            rotation = Matrix.Rotation(math.radians(angle - joint["rest"]), 3, joint["axis"])
            posed = (rest - pivot) @ np.asarray(rotation).T + pivot
            leg = BVHTree.FromPolygons(posed, faces, all_triangles=True)
            if skin.overlap(leg):
                raise ValueError(f"{component['id']} intersects the fixed skin or its well at {angle:g} degrees")
            for door, (points, tris) in own:
                d = interp(door["follows"]["schedule"], angle) - door["rest"]
                turn = np.asarray(Matrix.Rotation(math.radians(d), 3, door["axis"]))
                p = (points - door["at"]) @ turn.T + door["at"]
                if BVHTree.FromPolygons(p, tris, all_triangles=True).overlap(leg):
                    raise ValueError(f"{component['id']} hits {door['id']} at leg {angle:g}, door {d:g} degrees")
                least = min(least, gap(posed, p))
        if own:
            print(f"{component['id']}: {len(own)} door(s) clear the leg at all {samples} poses; nearest {least:.3f} m.")
        # Every leg stows inside the blended body (the mains between fuselage and nacelle).
        clearance = stowed_clearance(body, posed)
        if clearance <= 0:
            raise ValueError(f"{component['id']} protrudes from the hull when stowed ({clearance:.3f} m)")
        print(f"{component['id']} clears the fixed skin at {samples} poses. Wheel bottom {ground:.3f} m. "
              f"Minimum stowed vertical clearance {clearance:.3f} m.")
    print(f"Cockpit ({len(room)} pieces) clears the fixed shell, wells, canopy, latches, doors and control surfaces at rest.")


if __name__ == "__main__":
    check(Path(sys.argv[sys.argv.index("--") + 1]))
