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

from msf33 import controls
from msf33.gear import install
from msf33.recipes import exterior
from msf33.reference import crops

ROOT = Path(__file__).resolve().parents[1]
SHIP = ROOT / "craft/ships/msf33_study.ship.json"
RECIPES = ROOT / "asset/recipes/ships"
ASSET = [sys.executable, "-B", str(ROOT / "asset/yd-asset")]


def write_json(path, value):
    path.write_text(json.dumps(value, separators=(",", ":")) + "\n")


def view_item(target, file, at, angle=0):
    return f"{target / file}@" + ",".join(map(str, at)) + f"@{angle},0,0"


def render_views(target, ship, dressing, references, extra=()):
    fixed = [view_item(target, file, dressing["offsets"].get(file, [0, 0, 0]))
             for file in dressing["whole_exterior"]]
    fixed.append(view_item(target, dressing["rooms"]["cockpit"], [0, 0, 0]))
    hinges = {j["id"]: j for j in ship["joints"]}
    for pose in ("parked", "retracted"):
        items = fixed.copy()
        for c in ship["components"]:
            if c["type"] != "msf_gear":
                continue
            j = hinges[c["joint"]]
            # views rotates an asset about its own origin. Carry that origin
            # around the SDK's ship-space hinge as well.
            angle = 0 if pose == "parked" else max(j["limits"], key=abs) - j["rest"]
            x, y, z = [v - p for v, p in zip(c["at"], j["at"])]
            co, si = math.cos(math.radians(angle)), math.sin(math.radians(angle))
            at = [p + v for p, v in zip(j["at"], [x, co * y - si * z, si * y + co * z])]
            items.append(view_item(target, dressing["types"][c["type"]], at, angle))
        subprocess.run(ASSET + ["views", *items, "-o", target / f"{pose}.png", *references, *extra], check=True)


def build(target, args):
    ship = json.loads(SHIP.read_text())
    recipes = target / "recipes"
    recipes.mkdir(parents=True, exist_ok=True)
    offsets, whole, jobs = {}, [], []
    ship["assets"] = []
    cockpit, gear = (json.loads((RECIPES / f"msf33_{part}.json").read_text()) for part in ("cockpit", "gear"))
    install(ship, gear)
    hinged = []
    for rec, pivot, axis in exterior(cockpit["provenance"]):
        name = rec["id"] + ".yda"
        whole.append(name)
        if axis:
            offsets[name] = pivot
            hinged.append((rec["id"], pivot, axis))
        jobs.append((rec, "exterior"))
    jobs.extend(((cockpit, "interior"), (gear, "component")))
    # Hinged meshes follow SDK joints: the definition carries their hinges, limits and control gains.
    bound = controls.install(ship, hinged)
    for rec, role in jobs:
        path = recipes / (rec["id"] + ".json")
        write_json(path, rec)
        entry = {"id": rec["id"], "role": role, "file": str(path.relative_to(target))}
        if rec["id"] in bound:
            entry.update(at=offsets[rec["id"] + ".yda"], joint=bound[rec["id"]])
        ship["assets"].append(entry)
    definition = target / SHIP.name
    write_json(definition, ship)
    compiled = target / "compiled"
    compiled.mkdir(exist_ok=True)
    craft = str(args.craft.resolve())
    # The study keeps its definition free of warnings as well as errors.
    report = subprocess.run([craft, "validate", definition], check=True, capture_output=True, text=True).stdout
    print(report.strip())
    result = json.loads(report)
    if result["errors"] or result["warnings"]:
        sys.exit(f"{definition.name}: {result['errors']} errors, {result['warnings']} warnings")
    subprocess.run([craft, "compile", definition, compiled], check=True)
    if not args.definition_only:
        for entry in ship["assets"]:
            subprocess.run(ASSET + ["build", entry["file"], "-o", ".", "--texture-max",
                                    str(args.texture_max), "--no-blender", "--no-preview"], cwd=target, check=True)
        subprocess.run(ASSET + ["validate"] + [target / (e["id"] + ".yda") for e in ship["assets"]], check=True)
    manifest = json.loads((compiled / f'{ship["id"]}.manifest.json').read_text())
    dressing = {"format": "ydship-dressing/1", "ship": ship["id"], "definition": manifest["definition"],
                "rooms": {"cockpit": "msf33_cockpit.yda"}, "types": {"msf_gear": "msf33_gear.yda"},
                "whole_exterior": whole, "standins": {ship["id"]: whole}, "offsets": offsets,
                "exterior": {}, "leaves": {}, "sets": len(jobs), "benchmark": True}
    write_json(target / "dressing.json", dressing)
    if args.check_fit:
        subprocess.run(["blender", "-b", "--factory-startup", "--python-exit-code", "1", "-P",
                        ROOT / "tools/msf33/check_fit.py", "--", target], check=True)
    if args.views:
        references = [item for ref in args.reference for item in ("--reference", ref)]
        if args.reference_span is not None:
            references.extend(["--reference-span", str(args.reference_span)])
        extra = ["--size", str(args.view_size)] + (["--views", args.view_list] if args.view_list else [])
        render_views(target, ship, dressing, references, extra)
        subprocess.run([craft, "render", definition, target / "collision.png", "--overlay", "collision",
                        "--side", "--width", "1024"], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--craft", type=Path, default=ROOT / "build/yd-craft")
    parser.add_argument("--out", type=Path, default=ROOT / "build/assets/craft")
    parser.add_argument("--texture-max", type=int, default=512)
    parser.add_argument("--views", action="store_true", help="render parked, retracted and compiler collision views")
    parser.add_argument("--reference", action="append", default=[], metavar="VIEW=PNG", help="local ortho overlay")
    parser.add_argument("--view-size", type=int, default=512, help="pixels per view tile")
    parser.add_argument("--view-list", help="comma list of views (default: all eight)")
    parser.add_argument("--reference-sheet", type=Path, help="the local MSF-33 three-view sheet: cut and overlay it")
    parser.add_argument("--reference-span", type=float, help="width in metres across each reference crop")
    parser.add_argument("--definition-only", action="store_true",
                        help="write, validate and compile the definition and recipes; bake no assets (tests)")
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
                for preview in ("parked.png", "retracted.png", "collision.png"):
                    (target / preview).unlink(missing_ok=True)
    print(target / "dressing.json")


if __name__ == "__main__":
    main()
