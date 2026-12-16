#!/usr/bin/env python3
"""Build the MSF-33 native authored study with the existing spacecraft/asset SDKs."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import craft_assets as sdk

ROOT = Path(__file__).resolve().parents[1]
SHIP = ROOT / "craft/ships/msf33_study.ship.json"
RECIPES = ROOT / "asset/recipes/ships"

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--craft", type=Path, default=ROOT / "build/yd-craft")
    p.add_argument("--out", type=Path, default=ROOT / "build/assets/craft")
    p.add_argument("--texture-max", type=int, default=512)
    a = p.parse_args()
    target = a.out.resolve() / "msf33_study"
    compiled = target / "compiled"
    compiled.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(a.craft.resolve()), "validate", str(SHIP)], check=True)
    subprocess.run([str(a.craft.resolve()), "compile", str(SHIP), str(compiled)], check=True)
    sid, _, dressing = sdk.ship_recipes(str(SHIP), str(compiled), str(target), a.texture_max)
    # Native, ship-space loft recipes replace generic plated boxes and cockpit slabs.
    # Built-in mesh LODs preserve the silhouette instead of a box-shaped far proxy.
    recipes = ("msf33_exterior", "msf33_cockpit", "msf33_gear")
    for name in recipes:
        rec = json.loads((RECIPES / (name + ".json")).read_text())
        n, status, why = sdk.build_one((str(ROOT / "asset/yd-asset"), str(target), name, rec, a.texture_max))
        if status == "failed":
            raise RuntimeError(n + ": " + why)
        subprocess.run([sys.executable, "-B", str(ROOT / "asset/yd-asset"), "validate", str(target / (name + ".yda"))], check=True)
    exterior = "msf33_exterior.yda"
    dressing["whole_exterior"] = [exterior]
    dressing["exterior"] = {}
    dressing["standins"] = {sid: [exterior]}
    dressing["rooms"] = {"cockpit": "msf33_cockpit.yda"}
    # Other systems have SDK state, but their proxy boxes must not obscure the authored shell.
    dressing["types"] = {"msf_gear": "msf33_gear.yda"}
    dressing["leaves"] = {}
    dressing["offsets"] = {}
    dressing["sets"] = len(recipes)
    dressing["benchmark"] = True
    dressing["note"] = "Authored reference study, not production art. Open canopy; no live physical screens; approximate compiler collision."
    path = target / "dressing.json"
    tmp = target / "dressing.json.tmp"
    tmp.write_text(json.dumps(dressing, indent=2, sort_keys=True) + "\n")
    tmp.replace(path)
    print(path)
    return 0

if __name__ == "__main__":
    sys.exit(main())
