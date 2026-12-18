"""Topology editing and manufactured-geometry helpers on bmesh, for local work on an existing surface.

Selections (all return lists of bmesh faces of `bm`):
  faces_in_polygon(bm, polygon, view='top', facing=None)   face centres inside a polygon drawn in an orthographic view
                                                          (top: x, y; side: y, z; front: x, z); facing: a direction the
                                                          face normal must lean toward (e.g. (0, 0, 1) for the upper skin)
  faces_in_box(bm, lo, hi), faces_in_group(ob, bm, group, threshold=0.5)
Operations (in place on bm; each returns what it made):
  inset(bm, faces, thickness, depth=0, individual=False)        -> new rim faces
  extrude(bm, faces, offset)                                    along the region's average normal
  bevel_edges(bm, edges, width, segments=2, profile=0.5)        width may be a function edge -> metres (variable width)
  bridge(bm, edges_a, edges_b), subdivide(bm, edges, cuts=1), crease(bm, edges, value), recalc_normals(bm)
  replace_region(bm, faces, new_verts, new_faces)               delete a patch and stitch a new one in its place
  canonical(bm, grid=1e-6)                                      snap, then order elements by geometry (repeatable export)
Manufacturing (on a whole object, recorded in its yd_ops property):
  panel_gap(ob, polygon, view, gap=0.006, depth=0.004, facing=None)    a groove round a panel: inset, then sunk
  recessed_panel(ob, polygon, view, inset=0.01, depth=0.01, facing=None)
  hatch(ob, polygon, view, gap=0.004, facing=None, thickness=0.01) -> door object cut out of the skin, with its gap
  shell(ob, thickness, offset=-1)                                 a solidify that is applied (layered shell thickness)
  rib(name, path, height, width), seal(name, path, radius), hinge(name, a, b, radius, knuckles=3)
  fastener_sockets(ob, points, normals, radius, depth=0.0015)    countersinks as detail geometry (high-poly source)
"""
import json, math
import numpy as np


def _b():
    import bpy, bmesh
    from mathutils import Vector
    return bpy, bmesh, Vector


def _inside(pts, poly):
    """Even-odd rule, vectorised: pts (n, 2), poly (m, 2)."""
    x, y = pts[:, 0][:, None], pts[:, 1][:, None]
    px, py = poly[:, 0][None], poly[:, 1][None]
    qx, qy = np.roll(px, -1, 1), np.roll(py, -1, 1)
    cross = ((py > y) != (qy > y)) & (x < (qx - px) * (y - py) / np.where(qy - py == 0, 1e-12, qy - py) + px)
    return cross.sum(1) % 2 == 1


VIEWS = {'top': (0, 1), 'side': (1, 2), 'front': (0, 2)}


def faces_in_polygon(bm, polygon, view='top', facing=None):
    a, b = VIEWS[view]
    bm.faces.ensure_lookup_table()
    c = np.array([f.calc_center_median()[:] for f in bm.faces])
    sel = _inside(c[:, [a, b]], np.asarray(polygon, float))
    if facing is not None:
        n = np.array([f.normal[:] for f in bm.faces])
        sel &= n @ np.asarray(facing, float) > 0.2
    return [f for f, s in zip(bm.faces, sel) if s]


def faces_in_box(bm, lo, hi):
    lo, hi = np.asarray(lo), np.asarray(hi)
    return [f for f in bm.faces if np.all((np.array(f.calc_center_median()[:]) >= lo) & (np.array(f.calc_center_median()[:]) <= hi))]


def faces_in_group(ob, bm, group, threshold=0.5):
    gi = ob.vertex_groups[group].index
    dl = bm.verts.layers.deform.active
    if dl is None: return []
    return [f for f in bm.faces if all(v[dl].get(gi, 0) >= threshold for v in f.verts)]


def inset(bm, faces, thickness, depth=0.0, individual=False):
    _, bmesh, _ = _b()
    op = bmesh.ops.inset_individual if individual else bmesh.ops.inset_region
    r = op(bm, faces=faces, thickness=thickness, depth=depth, use_even_offset=True)
    return r['faces']


def extrude(bm, faces, offset):
    _, bmesh, Vector = _b()
    n = sum((f.normal for f in faces), Vector()).normalized()
    r = bmesh.ops.extrude_face_region(bm, geom=faces)
    bmesh.ops.delete(bm, geom=faces, context='FACES')      # extrude_face_region keeps the originals
    verts = [v for v in r['geom'] if isinstance(v, bmesh.types.BMVert)]
    bmesh.ops.translate(bm, verts=verts, vec=n * offset)
    return r['geom']


def bevel_edges(bm, edges, width, segments=2, profile=0.5):
    _, bmesh, _ = _b()
    if callable(width):      # variable width: bevel each width group on its own
        groups = {}
        for e in edges: groups.setdefault(round(float(width(e)), 5), []).append(e)
        out = []
        for w, es in sorted(groups.items()):
            es = [e for e in es if e.is_valid]
            if es: out += bmesh.ops.bevel(bm, geom=es, offset=w, segments=segments, profile=profile, affect='EDGES', clamp_overlap=True)['faces']
        return out
    return bmesh.ops.bevel(bm, geom=edges, offset=width, segments=segments, profile=profile, affect='EDGES', clamp_overlap=True)['faces']


def bridge(bm, edges_a, edges_b):
    _, bmesh, _ = _b()
    return bmesh.ops.bridge_loops(bm, edges=list(edges_a) + list(edges_b))['faces']


def subdivide(bm, edges, cuts=1):
    _, bmesh, _ = _b()
    return bmesh.ops.subdivide_edges(bm, edges=edges, cuts=cuts, use_grid_fill=True)


def crease(bm, edges, value):
    layer = bm.edges.layers.float.get('crease_edge') or bm.edges.layers.float.new('crease_edge')
    for e in edges:
        e[layer] = value
        if value > 0.5: e.smooth = False


def recalc_normals(bm):
    _, bmesh, _ = _b()
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)


def replace_region(bm, faces, new_verts, new_faces):
    """Remove `faces`, add a patch whose boundary vertices (given in new_verts) sit on the hole's boundary (welded within 0.1 mm)."""
    _, bmesh, _ = _b()
    bmesh.ops.delete(bm, geom=faces, context='FACES_ONLY')
    vs = [bm.verts.new(p) for p in new_verts]
    for f in new_faces: bm.faces.new([vs[i] for i in f])
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-4)
    return vs


def _edit(ob, fn):
    _, bmesh, _ = _b()
    bm = bmesh.new(); bm.from_mesh(ob.data)
    bm.normal_update()
    out = fn(bm)
    bm.normal_update()
    bm.to_mesh(ob.data); bm.free(); ob.data.update()
    return out


def _record(ob, op, **kw):
    ops = json.loads(ob.get('yd_ops', '[]'))
    ops.append(dict(op=op, **{k: (np.asarray(v).tolist() if isinstance(v, (list, tuple, np.ndarray)) else v) for k, v in kw.items()}))
    ob['yd_ops'] = json.dumps(ops)


def panel_gap(ob, polygon, view='top', gap=0.006, depth=0.004, facing=None):
    """A controlled panel gap: the panel is inset by `gap`, and that rim is extruded inward by `depth` (a groove)."""
    _, bmesh, Vector = _b()
    def f(bm):
        faces = faces_in_polygon(bm, polygon, view, facing)
        if not faces: raise ValueError('panel_gap: no faces inside the polygon in the %s view' % view)
        rim = inset(bm, faces, gap)
        r = bmesh.ops.extrude_face_region(bm, geom=rim)
        bmesh.ops.delete(bm, geom=rim, context='FACES')        # the originals stay unless removed
        vs = [v for v in r['geom'] if isinstance(v, bmesh.types.BMVert)]
        bm.normal_update()
        for v in vs: v.co -= v.normal * depth
        return len(faces)
    n = _edit(ob, f)
    _record(ob, 'panel_gap', polygon=polygon, view=view, gap=gap, depth=depth, facing=facing)
    return n


def recessed_panel(ob, polygon, view='top', inset_m=0.01, depth=0.01, facing=None):
    def f(bm):
        faces = faces_in_polygon(bm, polygon, view, facing)
        if not faces: raise ValueError('recessed_panel: no faces inside the polygon')
        inset(bm, faces, inset_m)
        inset(bm, faces, 0.0005, depth=-depth)
        return len(faces)
    n = _edit(ob, f)
    _record(ob, 'recessed_panel', polygon=polygon, view=view, inset=inset_m, depth=depth, facing=facing)
    return n


def hatch(ob, polygon, view='top', gap=0.004, facing=None, thickness=0.01, name=None):
    """Cut the region out as its own object (a door or hatch), leaving a gap of `gap` all round in the skin."""
    bpy, bmesh, _ = _b()
    door = ob.copy(); door.data = ob.data.copy(); door.name = name or ob.name + '.hatch'
    for c in ob.users_collection: c.objects.link(door)
    def keep_inside(bm):
        faces = faces_in_polygon(bm, polygon, view, facing)
        if not faces: raise ValueError('hatch: no faces inside the polygon')
        keep = set(faces)
        bmesh.ops.delete(bm, geom=[x for x in bm.faces if x not in keep], context='FACES')
        # the door is `gap` smaller all round; its outline is an open edge now, which inset_region skips unless told
        rim = bmesh.ops.inset_region(bm, faces=list(bm.faces), thickness=gap, use_even_offset=True, use_boundary=True)['faces']
        if not rim: raise ValueError('hatch: the inset made no rim; the gap was not cut')
        bmesh.ops.delete(bm, geom=rim, context='FACES')
        bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context='VERTS')
        skin = list(bm.faces)
        r = bmesh.ops.extrude_face_region(bm, geom=skin)       # the originals stay as the outer skin
        vs = [v for v in r['geom'] if isinstance(v, bmesh.types.BMVert)]
        bm.normal_update()                                       # new vertices have no normal until this
        for v in vs: v.co -= v.normal * thickness
        # the door is now a closed solid: orient it as one (outward), whatever winding extrusion gave the copy and walls;
        # analysis.boundaries reports inconsistent edges and the signed volume to confirm
        bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
        return len(keep)
    def cut_out(bm):
        faces = faces_in_polygon(bm, polygon, view, facing)   # the hole is the region itself
        bmesh.ops.delete(bm, geom=faces, context='FACES')
        return len(faces)
    _edit(door, keep_inside); _edit(ob, cut_out)
    _record(ob, 'hatch', polygon=polygon, view=view, gap=gap, facing=facing, door=door.name)
    return door


def canonical(bm, grid=1e-6):
    """Make bm's element order depend on its geometry only, so equal solids export byte for byte equal: coordinates
    snapped to `grid` metres, vertices sorted by position, every face starting at its lowest vertex, faces sorted by
    material and vertices, edges by vertices. Loop UVs and colours, smoothing and material move with their faces."""
    _, bmesh, Vector = _b()
    for v in bm.verts:
        v.co = Vector([round(c / grid) * grid for c in v.co])
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=grid * 0.1)
    _sort(bm.verts, lambda v: tuple(round(c / grid) for c in v.co))
    layers = [l for kind in ('uv', 'color', 'float_color', 'float', 'int', 'float_vector')
              for l in getattr(bm.loops.layers, kind, {}).values()]
    for f in list(bm.faces):
        vs = [l.vert for l in f.loops]
        k = min(range(len(vs)), key=lambda i: vs[i].index)
        if k == 0: continue
        data = [[_copy(l[x]) for x in layers] for l in f.loops]
        mat, smooth, sel, hid = f.material_index, f.smooth, f.select, f.hide
        bmesh.ops.delete(bm, geom=[f], context='FACES_ONLY')
        g = bm.faces.new(vs[k:] + vs[:k])
        g.material_index, g.smooth, g.select, g.hide = mat, smooth, sel, hid
        for l, d in zip(g.loops, data[k:] + data[:k]):
            for x, val in zip(layers, d): _assign(l, x, val)
    _sort(bm.faces, lambda f: (f.material_index, tuple(v.index for v in f.verts)))
    _sort(bm.edges, lambda e: tuple(sorted(v.index for v in e.verts)))
    bm.normal_update()


def _sort(seq, key):
    """BMesh sequences sort by a number only: rank the elements by a tuple key, then sort by rank."""
    rank = {e: i for i, e in enumerate(sorted(seq, key=key))}
    seq.sort(key=lambda e: rank[e]); seq.index_update()


def _copy(x):
    if hasattr(x, 'uv'): return tuple(x.uv)
    return tuple(x) if hasattr(x, '__len__') else x


def _assign(loop, layer, val):
    if hasattr(loop[layer], 'uv'): loop[layer].uv = val
    else: loop[layer] = val


def union(obs, name=None):
    """One closed solid from touching or overlapping closed solids (exact boolean), keeping each part's material:
    separate boxes that share a face weld into non-manifold edges on export, a union does not. -> the first object"""
    bpy, _, _ = _b()
    base = obs[0]
    for o in obs[1:]:
        m = base.modifiers.new('yd_union', 'BOOLEAN')
        m.operation = 'UNION'; m.solver = 'EXACT'; m.object = o
        if hasattr(m, 'material_mode'): m.material_mode = 'TRANSFER'
        with bpy.context.temp_override(object=base, active_object=base, selected_objects=[base]):
            bpy.ops.object.modifier_apply(modifier=m.name)
        bpy.data.objects.remove(o)
    _, bmesh, _ = _b()
    bm = bmesh.new(); bm.from_mesh(base.data)                   # exact booleans leave zero-area slivers on shared faces
    bmesh.ops.dissolve_degenerate(bm, dist=1e-6, edges=list(bm.edges))
    bmesh.ops.remove_doubles(bm, verts=list(bm.verts), dist=1e-6)
    # the exact solver is multithreaded: the same solids come back in a different vertex and face order, with
    # coordinates differing in the last bits, from run to run; order them canonically before and after triangulating
    canonical(bm)
    # cut seams leave faces with collinear points; the export would fan them into zero-area triangles. A beauty
    # triangulation per face chooses diagonals that avoid them, and unlike dissolve_limit it is the same every run
    bmesh.ops.triangulate(bm, faces=list(bm.faces), quad_method='BEAUTY', ngon_method='BEAUTY')
    canonical(bm)
    bm.to_mesh(base.data); bm.free(); base.data.update()
    if name: base.name = name; base.data.name = name
    _record(base, 'union', parts=len(obs))
    return base


def shell(ob, thickness, offset=-1.0):
    bpy, _, _ = _b()
    m = ob.modifiers.new('yd_shell', 'SOLIDIFY')
    m.thickness = thickness; m.offset = offset; m.use_even_offset = True; m.use_quality_normals = True
    with bpy.context.temp_override(object=ob, active_object=ob, selected_objects=[ob]):
        bpy.ops.object.modifier_apply(modifier=m.name)
    _record(ob, 'shell', thickness=thickness, offset=offset)


def rib(name, path, height, width, collection=None):
    from .surface import sweep
    h, w = height, width / 2
    return sweep(name, [[-w, 0], [w, 0], [w, h], [-w, h]], path, collection=collection, cap=True)


def seal(name, path, radius, collection=None, seg=8):
    from .surface import sweep
    a = np.linspace(0, 2 * math.pi, seg, endpoint=False)
    return sweep(name, np.column_stack([np.cos(a), np.sin(a)]) * radius, path, collection=collection, cap=True)


def hinge(name, a, b, radius, knuckles=3, gap=0.002, collection=None, seg=12):
    """Knuckles along the axis a -> b, with gaps between them; one object."""
    from .surface import sweep
    a, b = np.asarray(a, float), np.asarray(b, float)
    L = np.linalg.norm(b - a); d = (b - a) / L
    k = (L - gap * (knuckles - 1)) / knuckles
    ang = np.linspace(0, 2 * math.pi, seg, endpoint=False)
    prof = np.column_stack([np.cos(ang), np.sin(ang)]) * radius
    obs = []
    for i in range(knuckles):
        s0 = i * (k + gap)
        obs.append(sweep('%s.%d' % (name, i), prof, [a + d * s0, a + d * (s0 + k / 2), a + d * (s0 + k)], collection=collection, cap=True))
    return _join(obs, name)


def _join(obs, name):
    bpy, _, _ = _b()
    if len(obs) == 1: obs[0].name = name; return obs[0]
    with bpy.context.temp_override(active_object=obs[0], selected_editable_objects=obs, object=obs[0]):
        bpy.ops.object.join()
    obs[0].name = name
    return obs[0]


def fastener_sockets(name, points, normals, radius=0.003, depth=0.0015, collection=None, seg=10):
    """Countersunk fastener heads as one object of small dishes, for the high-poly source (detail baked to normals)."""
    bpy, bmesh, Vector = _b()
    bm = bmesh.new()
    for p, n in zip(np.asarray(points, float), np.asarray(normals, float)):
        n = n / np.linalg.norm(n)
        t = np.cross(n, [0, 0, 1.0] if abs(n[2]) < 0.9 else [1.0, 0, 0]); t /= np.linalg.norm(t); s = np.cross(n, t)
        ring = [bm.verts.new((p + radius * (math.cos(a) * t + math.sin(a) * s)).tolist()) for a in np.linspace(0, 2 * math.pi, seg, endpoint=False)]
        mid = bm.verts.new((p - n * depth).tolist())
        for i in range(seg): bm.faces.new([ring[i], ring[(i + 1) % seg], mid])
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    ob = bpy.data.objects.new(name, me)
    (collection or bpy.context.scene.collection).objects.link(ob)
    ob['yd_detail'] = 'high'
    return ob
