"""ydb.native: compiled .yda assets in a Blender scene, read only, as context for authoring (an existing cockpit round a
new seat, a ship round a new canopy). Geometry is LOD 0 in ship axes placed at `at`; materials are flat colours by the
asset's material names. Nothing is written back: a .yda is built from its recipe, never from this copy."""
import os
import numpy as np


def load(path, at=(0, 0, 0), name=None, collection=None, colour=(0.5, 0.5, 0.5, 1)):
    import bpy
    from yda import export
    a = export.read(path)
    g = a['lods'][0]
    P = np.asarray(g['P'], float) + np.asarray(at, float)
    I = np.asarray(g['I'], np.int64).reshape(-1, 3)
    B = np.column_stack([P[:, 0], -P[:, 2], P[:, 1]])           # ship -> Blender
    nm = name or 'native.' + os.path.basename(path)[:-4]
    me = bpy.data.meshes.new(nm)
    me.vertices.add(len(B)); me.vertices.foreach_set('co', B.astype(np.float32).ravel())
    me.loops.add(I.size); me.loops.foreach_set('vertex_index', I.astype(np.int32).ravel())
    me.polygons.add(len(I)); me.polygons.foreach_set('loop_start', (np.arange(len(I)) * 3).astype(np.int32))
    me.polygons.foreach_set('loop_total', np.full(len(I), 3, np.int32))
    me.update(calc_edges=True); me.validate(clean_customdata=False)
    me.polygons.foreach_set('use_smooth', np.ones(len(I), bool))
    ob = bpy.data.objects.new(nm, me)
    (collection or bpy.context.scene.collection).objects.link(ob)
    m = bpy.data.materials.get('yd_native') or bpy.data.materials.new('yd_native')
    m.diffuse_color = colour
    if m.use_nodes or hasattr(m, 'node_tree'):
        m.use_nodes = True
        b = next(n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'); b.inputs['Base Color'].default_value = colour
    me.materials.append(m)
    ob['yd_native'] = os.path.abspath(path)
    return ob


def ship_assets(ship_json, select=None, collection=None):
    """Every asset of a built ship definition at its placement (rest pose); `select(id)` filters. -> objects"""
    import json
    with open(ship_json) as f: ship = json.load(f)
    base = os.path.dirname(ship_json)
    out = []
    for a in ship.get('assets', []):
        if select and not select(a['id']): continue
        p = os.path.join(base, os.path.basename(a['file']).replace('.json', '.yda'))
        if os.path.exists(p): out.append(load(p, a.get('at', (0, 0, 0)), 'native.' + a['id'], collection))
    return out
