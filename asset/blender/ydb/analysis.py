"""Surface analysis for authored meshes. Every function returns plain numbers (JSON-ready) so an agent can act on them,
and the visual ones also leave something to render.

  sections(ob, axis='y', stations=[...]) -> [{station, loops: [[[x, y, z], ...]], width, height, area, perimeter}]
  section_objects(ob, axis, stations, radius=0.004) -> curve objects of those cuts (red), for renders over the model
  curvature(ob, attr='yd_curvature') -> {min, max, p05, p50, p95}; writes a per-vertex colour attribute
  shading_breaks(ob, angle=30) -> edges between smooth faces turning more than `angle` that are not marked sharp
  intersections(obs) -> [{a, b, pairs}] triangle overlaps between (and within) objects
  thickness(ob, samples=2000, max_m=0.5) -> {min, p05, p50, max, thin: count under min_m}: inward ray to the next wall
  boundaries(ob) -> {open_edges, nonmanifold_edges, loose_verts, loops}
  zebra_material(stripes=24), normal_material(), curvature_material() -> materials for analysis renders
  dimensions(ob, ship=True) -> world bounds in metres (ship axes when ship=True)
"""
import math
import numpy as np


def _b():
    import bpy, bmesh
    from mathutils import Vector
    from mathutils.bvhtree import BVHTree
    return bpy, bmesh, Vector, BVHTree


def _world_bm(ob):
    _, bmesh, _, _ = _b()
    import bpy
    dg = bpy.context.evaluated_depsgraph_get()
    me = ob.evaluated_get(dg).to_mesh()
    bm = bmesh.new(); bm.from_mesh(me)
    bm.transform(ob.matrix_world)
    ob.evaluated_get(dg).to_mesh_clear()
    bm.normal_update()
    return bm


AX = {'x': 0, 'y': 1, 'z': 2}


def sections(ob, axis='y', stations=()):
    _, bmesh, Vector, _ = _b()
    out = []
    a = AX[axis]
    for s in stations:
        bm = _world_bm(ob)
        no = [0, 0, 0]; no[a] = 1; co = [0, 0, 0]; co[a] = float(s)
        r = bmesh.ops.bisect_plane(bm, geom=list(bm.verts) + list(bm.edges) + list(bm.faces), plane_co=co, plane_no=no, dist=1e-6)
        cut = [e for e in r['geom_cut'] if isinstance(e, bmesh.types.BMEdge)]
        loops = _chains(cut)
        pts = np.array([p for l in loops for p in l]) if loops else np.zeros((0, 3))
        o = [i for i in range(3) if i != a]
        area = sum(abs(_shoelace(np.array(l)[:, o])) for l in loops if len(l) > 2)
        per = sum(float(np.linalg.norm(np.diff(np.array(l), axis=0), axis=1).sum()) for l in loops)
        out.append(dict(station=float(s), loops=[np.round(l, 5).tolist() for l in loops],
                        width=float(np.ptp(pts[:, o[0]])) if len(pts) else 0.0, height=float(np.ptp(pts[:, o[1]])) if len(pts) else 0.0,
                        area=float(area), perimeter=per))
        bm.free()
    return out


def _shoelace(p): return 0.5 * float(np.dot(p[:, 0], np.roll(p[:, 1], -1)) - np.dot(p[:, 1], np.roll(p[:, 0], -1)))


def _chains(edges):
    adj = {}
    for e in edges:
        a, b = e.verts
        adj.setdefault(a, []).append(b); adj.setdefault(b, []).append(a)
    seen, loops = set(), []
    for start in adj:
        if start in seen: continue
        chain = [start]; seen.add(start); cur = start
        while True:
            nxt = [v for v in adj[cur] if v not in seen]
            if not nxt: break
            cur = nxt[0]; seen.add(cur); chain.append(cur)
        if start in adj.get(cur, []) and len(chain) > 2: chain.append(start)
        loops.append([list(v.co) for v in chain])
    return loops


def section_objects(ob, axis='y', stations=(), radius=0.004, collection=None):
    import bpy
    mat = _emission('yd_section', (1.0, 0.05, 0.02))
    obs = []
    for sec in sections(ob, axis, stations):
        for i, l in enumerate(sec['loops']):
            cu = bpy.data.curves.new('section.%.3f.%d' % (sec['station'], i), 'CURVE')
            cu.dimensions = '3D'; cu.bevel_depth = radius
            sp = cu.splines.new('POLY'); sp.points.add(len(l) - 1)
            for k, p in enumerate(l): sp.points[k].co = (*p, 1)
            o = bpy.data.objects.new(cu.name, cu); o.data.materials.append(mat)
            (collection or bpy.context.scene.collection).objects.link(o)
            obs.append(o)
    return obs


def curvature(ob, attr='yd_curvature'):
    """Mean curvature per vertex (1/m) by the normal's change along each edge, averaged; colour: blue concave, red convex."""
    me = ob.data
    n = len(me.vertices)
    P = np.empty(n * 3); me.vertices.foreach_get('co', P); P = P.reshape(-1, 3)
    me.calc_normals_split() if hasattr(me, 'calc_normals_split') else None
    N = np.empty(n * 3); me.vertices.foreach_get('normal', N); N = N.reshape(-1, 3)
    E = np.empty(len(me.edges) * 2, np.int64); me.edges.foreach_get('vertices', E); E = E.reshape(-1, 2)
    d = P[E[:, 1]] - P[E[:, 0]]
    k = ((N[E[:, 1]] - N[E[:, 0]]) * d).sum(1) / np.maximum((d * d).sum(1), 1e-12)
    acc = np.zeros(n); cnt = np.zeros(n)
    np.add.at(acc, E[:, 0], k); np.add.at(acc, E[:, 1], k); np.add.at(cnt, E[:, 0], 1); np.add.at(cnt, E[:, 1], 1)
    c = acc / np.maximum(cnt, 1)
    s = float(np.percentile(np.abs(c), 95)) or 1.0
    t = np.clip(c / s, -1, 1)
    col = np.column_stack([np.clip(t, 0, 1), 1 - np.abs(t), np.clip(-t, 0, 1), np.ones(n)]).astype(np.float32)
    a = me.color_attributes.get(attr) or me.color_attributes.new(attr, 'FLOAT_COLOR', 'POINT')
    a.data.foreach_set('color', col.ravel())
    return dict(min=float(c.min()), max=float(c.max()), p05=float(np.percentile(c, 5)), p50=float(np.percentile(c, 50)),
                p95=float(np.percentile(c, 95)), unit='1/m')


def shading_breaks(ob, angle=30.0):
    bm = _world_bm(ob)
    out = []
    lim = math.radians(angle)
    for e in bm.edges:
        if len(e.link_faces) != 2 or not e.smooth: continue
        f0, f1 = e.link_faces
        if not (f0.smooth and f1.smooth): continue
        a = f0.normal.angle(f1.normal, 0)
        if a > lim: out.append(dict(at=[round(x, 4) for x in (e.verts[0].co + e.verts[1].co) / 2], degrees=round(math.degrees(a), 1)))
    bm.free()
    return out


def intersections(obs, self_check=True):
    _, _, _, BVHTree = _b()
    trees = {}
    for o in obs:
        bm = _world_bm(o); trees[o.name] = BVHTree.FromBMesh(bm); bm.free()
    out = []
    names = list(trees)
    for i, a in enumerate(names):
        for b in names[i + 1:]:
            p = trees[a].overlap(trees[b])
            if p: out.append(dict(a=a, b=b, pairs=len(p)))
        if self_check:
            bm = _world_bm(bpy_obj(a)); pairs = trees[a].overlap(trees[a])
            # adjacent triangles share an edge or a vertex: only pairs with no common vertex are real self-intersections
            bm.faces.ensure_lookup_table()
            real = sum(1 for x, y in pairs if x < y and not set(v.index for v in bm.faces[x].verts) & set(v.index for v in bm.faces[y].verts))
            bm.free()
            if real: out.append(dict(a=a, b=a, pairs=real))
    return out


def bpy_obj(name):
    import bpy
    return bpy.data.objects[name]


def thickness(ob, samples=2000, max_m=0.5, min_m=0.002, seed=0):
    _, _, Vector, BVHTree = _b()
    bm = _world_bm(ob)
    tree = BVHTree.FromBMesh(bm)
    bm.faces.ensure_lookup_table()
    rng = np.random.default_rng(seed)
    area = np.array([f.calc_area() for f in bm.faces])
    idx = rng.choice(len(area), min(samples, len(area)), p=area / area.sum(), replace=True)
    d = []
    for i in idx:
        f = bm.faces[int(i)]
        p = f.calc_center_median(); n = f.normal
        o, left = p - n * 1e-5, max_m
        while left > 0:          # march past grazing hits on the start face's own neighbours
            hit = tree.ray_cast(o, -n, left)
            if hit[0] is None: break
            if (hit[0] - p).length > 2e-4 and hit[1].dot(n) < -0.05:     # a wall facing the other way: the back of the solid
                d.append((hit[0] - p).length); break
            left -= (hit[0] - o).length + 1e-4; o = hit[0] - n * 1e-4
    bm.free()
    if not d: return dict(samples=0, note='no inner wall found within %.2f m (open sheet?)' % max_m)
    d = np.array(d)
    return dict(samples=len(d), min=float(d.min()), p05=float(np.percentile(d, 5)), p50=float(np.median(d)), max=float(d.max()),
                thin=int((d < min_m).sum()), unit='m')


def boundaries(ob):
    bm = _world_bm(ob)
    open_e = [e for e in bm.edges if e.is_boundary]
    nonman = [e for e in bm.edges if not e.is_manifold and not e.is_boundary]
    loose = [v for v in bm.verts if not v.link_edges]
    from collections import Counter
    loops = len(_chains(open_e)) if open_e else 0
    # winding: the two faces of a manifold edge must use it in opposite directions
    bad = 0
    for e in bm.edges:
        if len(e.link_faces) != 2: continue
        a, b = e.verts
        d = []
        for f in e.link_faces:
            vs = list(f.verts); i = vs.index(a)
            d.append(vs[(i + 1) % len(vs)] is b)
        bad += d[0] == d[1]
    vol = 0.0          # signed volume: positive when a closed surface faces outward
    for f in bm.faces:
        v0 = f.verts[0].co
        for i in range(1, len(f.verts) - 1):
            vol += v0.dot(f.verts[i].co.cross(f.verts[i + 1].co)) / 6.0
    out = dict(open_edges=len(open_e), nonmanifold_edges=len(nonman), loose_verts=len(loose), boundary_loops=loops,
               inconsistent_edges=bad, signed_volume_m3=round(vol, 9) if not open_e else None,
               faces=len(bm.faces), triangles=sum(len(f.verts) - 2 for f in bm.faces))
    bm.free()
    return out


def dimensions(ob, ship=True):
    import bpy
    dg = bpy.context.evaluated_depsgraph_get()
    me = ob.evaluated_get(dg).to_mesh()
    P = np.array([(ob.matrix_world @ v.co)[:] for v in me.vertices]) if len(me.vertices) else np.zeros((1, 3))
    ob.evaluated_get(dg).to_mesh_clear()
    if ship: P = np.column_stack([P[:, 0], P[:, 2], -P[:, 1]])
    lo, hi = P.min(0), P.max(0)
    return dict(min=lo.round(4).tolist(), max=hi.round(4).tolist(), size=(hi - lo).round(4).tolist(), axes='ship x right, y up, z back' if ship else 'blender')


def _emission(name, colour):
    import bpy
    m = bpy.data.materials.get(name)
    if m: return m
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    e = nt.nodes.new('ShaderNodeEmission'); e.inputs['Color'].default_value = (*colour, 1); e.inputs['Strength'].default_value = 1
    o = nt.nodes.new('ShaderNodeOutputMaterial'); nt.links.new(e.outputs[0], o.inputs['Surface'])
    return m


def zebra_material(stripes=24.0):
    """Reflection stripes: their bends show curvature continuity (G1/G2) the way a car designer reads a surface."""
    import bpy
    m = bpy.data.materials.get('yd_zebra')
    if m: return m
    m = bpy.data.materials.new('yd_zebra'); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    tc = nt.nodes.new('ShaderNodeTexCoord')
    sep = nt.nodes.new('ShaderNodeSeparateXYZ'); nt.links.new(tc.outputs['Reflection'], sep.inputs[0])
    mul = nt.nodes.new('ShaderNodeMath'); mul.operation = 'MULTIPLY'; mul.inputs[1].default_value = stripes
    nt.links.new(sep.outputs['Z'], mul.inputs[0])
    sn = nt.nodes.new('ShaderNodeMath'); sn.operation = 'SINE'; nt.links.new(mul.outputs[0], sn.inputs[0])
    gt = nt.nodes.new('ShaderNodeMath'); gt.operation = 'GREATER_THAN'; gt.inputs[1].default_value = 0.0; nt.links.new(sn.outputs[0], gt.inputs[0])
    e = nt.nodes.new('ShaderNodeEmission'); nt.links.new(gt.outputs[0], e.inputs['Color'])
    o = nt.nodes.new('ShaderNodeOutputMaterial'); nt.links.new(e.outputs[0], o.inputs['Surface'])
    return m


def normal_material():
    import bpy
    m = bpy.data.materials.get('yd_normals')
    if m: return m
    m = bpy.data.materials.new('yd_normals'); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    g = nt.nodes.new('ShaderNodeNewGeometry')
    vm = nt.nodes.new('ShaderNodeVectorMath'); vm.operation = 'MULTIPLY_ADD'
    vm.inputs[1].default_value = (0.5, 0.5, 0.5); vm.inputs[2].default_value = (0.5, 0.5, 0.5)
    nt.links.new(g.outputs['Normal'], vm.inputs[0])
    e = nt.nodes.new('ShaderNodeEmission'); nt.links.new(vm.outputs[0], e.inputs['Color'])
    o = nt.nodes.new('ShaderNodeOutputMaterial'); nt.links.new(e.outputs[0], o.inputs['Surface'])
    return m


def curvature_material(attr='yd_curvature'):
    import bpy
    m = bpy.data.materials.get('yd_curvature')
    if m: return m
    m = bpy.data.materials.new('yd_curvature'); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    a = nt.nodes.new('ShaderNodeAttribute'); a.attribute_name = attr
    e = nt.nodes.new('ShaderNodeEmission'); nt.links.new(a.outputs['Color'], e.inputs['Color'])
    o = nt.nodes.new('ShaderNodeOutputMaterial'); nt.links.new(e.outputs[0], o.inputs['Surface'])
    return m
