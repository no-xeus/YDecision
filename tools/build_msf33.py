#!/usr/bin/env python3
"""Generate and validate the native MSF-33 study package. All outputs live under --out."""
import argparse
import fcntl
import json
import math
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from msf33 import canopy, cockpit as pit, controls, doors, panel, systems
from msf33.gear import install
from msf33.recipes import exterior, localise, recipe
from msf33.reference import crops

ROOT = Path(__file__).resolve().parents[1]
SHIP = ROOT / "craft/ships/msf33_study.ship.json"
RECIPES = ROOT / "asset/recipes/ships"
ASSET = [sys.executable, "-B", str(ROOT / "asset/yd-asset")]


def write_json(path, value):
    path.write_text(json.dumps(value, separators=(",", ":")) + "\n")


def view_item(target, file, at, rot=(0, 0, 0)):
    return f"{target / file}@" + ",".join(map(str, at)) + "@" + ",".join(f"{v:.6g}" for v in rot)


def _rotation(axis, deg):
    x, y, z = (v / math.sqrt(sum(c * c for c in axis)) for v in axis)
    c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    t = 1 - c
    return [[t * x * x + c, t * x * y - s * z, t * x * z + s * y],
            [t * x * y + s * z, t * y * y + c, t * y * z - s * x],
            [t * x * z - s * y, t * y * z + s * x, t * z * z + c]]


def _euler(m):
    """XYZ degrees for yd-asset views (R = Rz Ry Rx)."""
    ry = math.asin(max(-1.0, min(1.0, -m[2][0])))
    rx = math.atan2(m[2][1], m[2][2])
    rz = math.atan2(m[1][0], m[0][0])
    return [math.degrees(v) for v in (rx, ry, rz)]


def _interp(table, x):
    if x <= table[0][0]:
        return table[0][1]
    for (x0, y0), (x1, y1) in zip(table, table[1:]):
        if x <= x1:
            return y0 + (y1 - y0) * (x - x0) / (x1 - x0) if x1 > x0 else y1
    return table[-1][1]


def joint_values(ship, leaders):
    """Joint values for leader values `leaders` (others at rest), with every dependent joint on its schedule."""
    values = {j["id"]: leaders.get(j["id"], j["rest"]) for j in ship["joints"]}
    for _ in ship["joints"]:
        for j in ship["joints"]:
            if "follows" in j:
                values[j["id"]] = _interp(j["follows"]["schedule"], values[j["follows"]["joint"]])
    return values


def posed(joint, value, origin):
    """(origin, euler) of an asset whose own origin is `origin`, turned by `joint` to `value`."""
    m = _rotation(joint["axis"], value - joint["rest"])
    d = [o - p for o, p in zip(origin, joint["at"])]
    at = [p + sum(m[i][k] * d[k] for k in range(3)) for i, p in enumerate(joint["at"])]
    return at, _euler(m)


POSES = {"parked": {}, "retracted": "gear_up", "canopy_open": {"canopy_hinge": 42.0}}


# Close-ups (centre, metres across, views): the gear bays and doors, and the canopy assembly.
CLOSE_UPS = {"nose_bay": ([0, -1.0, -2.5], 3.2, "front,left,bottom,under34"),
             "main_bay": ([1.75, -1.0, 1.7], 3.2, "front,left,bottom,under_rear34"),
             "canopy": ([0, 0.6, -4.3], 3.4, "front,left,top,front34"),
             "cockpit": ([0, 0.25, -4.35], 1.9, "top,left,rear34,front34")}


def render_views(target, ship, dressing, references, extra=(), close_ups=False):
    joints = {j["id"]: j for j in ship["joints"]}
    bound = {e["id"] + ".yda": e["joint"] for e in ship["assets"] if "joint" in e}
    gear_up = {j["id"]: max(j["limits"], key=lambda v: abs(v - j["rest"])) for j in ship["joints"] if j["id"].startswith("gear_")}
    for pose, leaders in POSES.items():
        values = joint_values(ship, gear_up if leaders == "gear_up" else leaders)
        items = []
        for file in dressing["whole_exterior"] + dressing["rooms"]["cockpit"]:
            at = dressing["offsets"].get(file, [0, 0, 0])
            if file in bound:
                at, rot = posed(joints[bound[file]], values[bound[file]], at)
                items.append(view_item(target, file, at, rot))
            else:
                items.append(view_item(target, file, at))
        for c in ship["components"]:
            if c["type"] != "msf_gear":
                continue
            at, rot = posed(joints[c["joint"]], values[c["joint"]], c["at"])
            items.append(view_item(target, dressing["types"][c["type"]], at, rot))
        subprocess.run(ASSET + ["views", *items, "-o", target / f"{pose}.png", *references, *extra], check=True)
        if close_ups:
            for name, (at, span, views) in CLOSE_UPS.items():
                subprocess.run(ASSET + ["views", *items, "-o", target / f"{pose}_{name}.png", "--focus",
                                        ",".join(map(str, at)) + f"@{span}", "--views", views, "--size", "512"], check=True)


def build(target, args):
    ship = json.loads(SHIP.read_text())
    recipes = target / "recipes"
    recipes.mkdir(parents=True, exist_ok=True)
    offsets, whole, jobs = {}, [], []
    ship["assets"] = []
    # The checked-in msf33_cockpit.json is the P0 geometry study; since P3 the cockpit is generated (msf33/cockpit.py)
    # and only its provenance is taken from there.
    study, gear = (json.loads((RECIPES / f"msf33_{part}.json").read_text()) for part in ("cockpit", "gear"))
    provenance = study["provenance"]
    install(ship, gear)
    hinged = []
    for rec, pivot, axis in exterior(provenance):
        name = rec["id"] + ".yda"
        whole.append(name)
        if axis:
            offsets[name] = pivot
            hinged.append((rec["id"], pivot, axis))
        jobs.append((rec, "exterior"))
    jobs.append((gear, "component"))
    # Hinged meshes follow SDK joints: the definition carries their hinges, limits and control gains.
    bound = controls.install(ship, hinged)

    # Gear doors and canopy latches: dependent joints, each with its own hinge-local mesh.
    room = []
    def local_parts(name, parts, origin, make=None):
        rec = (make or (lambda n, ps: recipe(n, ps, provenance)))("msf33_" + name, localise(parts, origin))
        file = rec["id"] + ".yda"
        (room if make else whole).append(file)
        offsets[file] = origin
        jobs.append((rec, "interior" if make else "exterior"))
        return rec["id"]
    bound.update(doors.install(ship, local_parts))
    bound.update(canopy.install(ship, local_parts))
    # The production cockpit (P3): fixed tub, glass and the moving controls, all drawn with the cockpit room.
    fixed, moving = pit.install(ship, provenance, local_parts, canopy.GLAZING)
    bound.update(moving)
    # Onboard systems (P5): power, propellant, hydraulics, cooling, cabin, attitude, lights.
    systems.install(ship)
    # The cockpit panel (P4/P5): controls, lamps, gauges, displays, procedures, and the moving pieces drawn from shared
    # recipes placed per instance (the dressing's "instances").
    instances, piece_assets = {}, []
    def piece_recipe(name, parts):
        rec = pit.cockpit_recipe(name, parts, provenance, size=256, density=512)
        jobs.append((rec, "interior"))
        return f"recipes/{name}.json"
    panel.install(ship, piece_recipe, piece_assets, instances)
    for rec in fixed:
        room.insert(0, rec["id"] + ".yda") if rec["id"] == "msf33_cockpit" else room.append(rec["id"] + ".yda")
        jobs.append((rec, "interior"))
    for rec, role in jobs:
        path = recipes / (rec["id"] + ".json")
        write_json(path, rec)
        entry = {"id": rec["id"], "role": role, "file": str(path.relative_to(target))}
        if rec["id"] in bound:
            entry.update(at=offsets[rec["id"] + ".yda"], joint=bound[rec["id"]])
        ship["assets"].append(entry)
    ship["assets"] += piece_assets
    definition = target / SHIP.name
    write_json(definition, ship)
    compiled = target / "compiled"
    compiled.mkdir(exist_ok=True)
    craft = str(args.craft.resolve())
    # The study keeps its definition free of warnings as well as errors.
    run = subprocess.run([craft, "validate", definition], capture_output=True, text=True)
    report = run.stdout
    print(report.strip())
    if run.returncode:
        sys.exit(f"{definition.name}: yd-craft validate failed\n{run.stderr.strip()}")
    result = json.loads(report)
    if result["errors"] or result["warnings"]:
        sys.exit(f"{definition.name}: {result['errors']} errors, {result['warnings']} warnings")
    subprocess.run([craft, "compile", definition, compiled], check=True)
    if not args.definition_only:
        baked = set()
        for entry in ship["assets"]:
            if entry["file"] in baked:   # a shared piece: one bake for all its instances
                continue
            baked.add(entry["file"])
            cap = max(args.texture_max, args.cockpit_texture_max) if entry["id"] == "msf33_cockpit" else args.texture_max
            subprocess.run(ASSET + ["build", entry["file"], "-o", ".", "--texture-max",
                                    str(cap), "--no-blender", "--no-preview"], cwd=target, check=True)
        subprocess.run(ASSET + ["validate"] + sorted({target / (Path(e["file"]).stem + ".yda") for e in ship["assets"]}), check=True)
    manifest = json.loads((compiled / f'{ship["id"]}.manifest.json').read_text())
    dressing = {"format": "ydship-dressing/1", "ship": ship["id"], "definition": manifest["definition"],
                "rooms": {"cockpit": room}, "types": {"msf_gear": "msf33_gear.yda"}, "cockpit": "msf33_cockpit.controls.json",
                "whole_exterior": whole, "standins": {ship["id"]: whole}, "offsets": offsets,
                "exterior": {}, "leaves": {}, "sets": len(jobs), "benchmark": True, "instances": instances}
    write_json(target / "dressing.json", dressing)
    (target / "msf33_cockpit.controls.json").write_text(json.dumps(pit.metadata(ship), indent=1) + "\n")
    if args.check_fit:
        subprocess.run(["blender", "-b", "--factory-startup", "--python-exit-code", "1", "-P",
                        ROOT / "tools/msf33/check_fit.py", "--", target], check=True)
    if args.views:
        references = [item for ref in args.reference for item in ("--reference", ref)]
        if args.reference_span is not None:
            references.extend(["--reference-span", str(args.reference_span)])
        extra = ["--size", str(args.view_size)] + (["--views", args.view_list] if args.view_list else [])
        render_views(target, ship, dressing, references, extra, args.close_ups)
        subprocess.run([craft, "render", definition, target / "collision.png", "--overlay", "collision",
                        "--side", "--width", "1024"], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--craft", type=Path, default=ROOT / "build/yd-craft")
    parser.add_argument("--out", type=Path, default=ROOT / "build/assets/craft")
    parser.add_argument("--texture-max", type=int, default=512)
    parser.add_argument("--cockpit-texture-max", type=int, default=2048, help="the fixed cockpit is seen from 0.7 m")
    parser.add_argument("--views", action="store_true", help="render parked, retracted and compiler collision views")
    parser.add_argument("--reference", action="append", default=[], metavar="VIEW=PNG", help="local ortho overlay")
    parser.add_argument("--view-size", type=int, default=512, help="pixels per view tile")
    parser.add_argument("--view-list", help="comma list of views (default: all eight)")
    parser.add_argument("--reference-sheet", type=Path, help="the local MSF-33 three-view sheet: cut and overlay it")
    parser.add_argument("--reference-span", type=float, help="width in metres across each reference crop")
    parser.add_argument("--definition-only", action="store_true",
                        help="write, validate and compile the definition and recipes; bake no assets (tests)")
    parser.add_argument("--close-ups", action="store_true", help="with --views: also bay and canopy close-up sheets")
    parser.add_argument("--check-fit", action="store_true", help="test exported meshes through the gear sweep in Blender")
    args = parser.parse_args()
    if (args.reference or args.reference_span is not None or args.reference_sheet) and not args.views:
        parser.error("reference overlays require --views")
    if args.definition_only and (args.views or args.check_fit):
        parser.error("--views and --check-fit need the baked assets")
    target = args.out.resolve() / "msf33_study"
    target.parent.mkdir(parents=True, exist_ok=True)
    if args.reference_sheet:
        args.reference += crops(args.reference_sheet, target.parent / "msf33_reference")
    # A failed compile, bake or fit check leaves the previous package usable.
    # Serialize publication when multiple authors build to the same folder.
    with TemporaryDirectory(prefix=".msf33-build-", dir=target.parent) as stage:
        stage = Path(stage)
        build(stage, args)
        with (target.parent / ".msf33.lock").open("a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            for path in sorted(stage.rglob("*"), key=lambda p: p.name == "dressing.json"):
                dest = target / path.relative_to(stage)
                if path.is_file():
                    dest.parent.mkdir(parents=True, exist_ok=True)
                    os.replace(path, dest)
            if not args.views:
                for preview in target.glob("*.png"):
                    preview.unlink(missing_ok=True)
    print(target / "dressing.json")


if __name__ == "__main__":
    main()
