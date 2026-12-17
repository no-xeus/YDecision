"""ydb: YDecision production authoring inside Blender (Production Authoring SDK, PA1-PA3, PA7).

The same modules run headless (asset/blender/author.py, `yd-asset workspace build`) and in a live Blender through MCP:

    import sys; sys.path.insert(0, '<repo>/asset/blender'); import ydb
    ws = ydb.workspace.open('<repo>/asset/workspaces/msf33_nose')   # rebuild the scene from the workspace's scripts
    ydb.workspace.op(ws, 'raise_crown', "...python...")             # run, journal and keep an interactive step as a script

  axes        ship (x right, y up, z back) <-> Blender (x right, y forward, z up)
  native      compiled .yda assets loaded read only as context (a ship round a new part)
  surface     sections with per-key sharpness, guide curves, lofts, sweeps and Coons patches
  topo        selections by region, inset, extrude, bevel, bridge, crease, local replacement; manufacturing helpers
              (panel gaps, recessed panels, hatches, shell thickness, seals, hinges, fastener sockets)
  analysis    sections, curvature, zebra and normal views, shading discontinuities, intersections, thickness, boundaries
  studio      the inspection environment: lights, grid, standard cameras, modes, region captures, contact sheets
  figure      the shared player body (models/body.mesh, skeleton.json) posed standing or seated, for scale and reach
  workspace   open / rebuild / op / journal / save / export of a workspace

Lengths are metres everywhere. Nothing here talks to the network.
"""
import importlib, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..', '..'))
sys.dont_write_bytecode = True

from . import axes, surface, topo, analysis, studio, figure, workspace, native   # noqa: E402,F401


def reload():
    """After editing ydb in a live Blender: pick the changes up without restarting."""
    for m in (axes, surface, topo, analysis, studio, figure, workspace, native): importlib.reload(m)
