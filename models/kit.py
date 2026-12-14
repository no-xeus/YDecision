# Tools for models made of simple shapes: ship.py and suit.py use them.
import bpy, bmesh, math
from mathutils import Vector as V, Matrix
from mathutils.bvhtree import BVHTree

# ---- shapes

def mesh(verts, faces):
    bm = bmesh.new()
    vs = [bm.verts.new(v) for v in verts]
    for f in faces: bm.faces.new([vs[i] for i in f])
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=1e-5)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    return bm

def loft(sections, caps=True):
    n = len(sections[0])
    verts = [p for s in sections for p in s]
    faces = [(i * n + j, i * n + (j + 1) % n, (i + 1) * n + (j + 1) % n, (i + 1) * n + j) for i in range(len(sections) - 1) for j in range(n)]
    if caps: faces += [tuple(range(n)), tuple(range(len(verts) - n, len(verts)))]
    return mesh(verts, faces)

def box(a, b):
    (x, y, z), (X, Y, Z) = a, b
    return loft([[(x, y, z), (X, y, z), (X, Y, z), (x, Y, z)], [(x, y, Z), (X, y, Z), (X, Y, Z), (x, Y, Z)]])

def prism(points, axis, lo, hi):   # points in the other two axes, in the order y z / x z / x y
    def at(p, h): return {'x': (h, p[0], p[1]), 'y': (p[0], h, p[1]), 'z': (p[0], p[1], h)}[axis]
    return loft([[at(p, lo) for p in points], [at(p, hi) for p in points]])

def frame(d):
    d = V(d).normalized()
    s = d.cross(V((0, 1, 0)) if abs(d.y) < 0.9 else V((1, 0, 0))).normalized()
    return s, s.cross(d).normalized(), d

def turned(profile, at, d, seg=24, closed=False):   # profile: (way along d, radius)
    s, u, d = frame(d)
    rings = [[V(at) + d * t + (s * math.cos(a) + u * math.sin(a)) * r for a in (i * math.tau / seg for i in range(seg))] for t, r in profile]
    if closed: rings.append(rings[0])
    return loft(rings, caps=not closed)

def rod(a, b, r, seg=12): return turned([(0, r), ((V(b) - V(a)).length, r)], a, V(b) - V(a), seg)

def beam(a, b, w, h, up):   # a bar from a to b, its wide side facing `up`
    a, b = V(a), V(b)
    d = (b - a).normalized()
    s = d.cross(V(up)).normalized() * w / 2
    u = s.cross(d).normalized() * h / 2
    return loft([[a + s + u, a - s + u, a - s - u, a + s - u], [b + s + u, b - s + u, b - s - u, b + s - u]])

def text(words, size, matrix, deep=0.004):
    c = bpy.data.curves.new('t', 'FONT')
    c.body, c.size, c.extrude, c.align_x, c.align_y, c.resolution_u = words, size, deep, 'CENTER', 'CENTER', 3
    o = bpy.data.objects.new('t', c)
    bpy.context.collection.objects.link(o)
    me = bpy.data.meshes.new_from_object(o.evaluated_get(bpy.context.evaluated_depsgraph_get()))
    bm = bmesh.new()
    bm.from_mesh(me)
    bm.transform(matrix)
    bpy.data.objects.remove(o)
    return bm

def cut(bm, holes):
    def thing(b):
        me = bpy.data.meshes.new('m')
        b.to_mesh(me)
        o = bpy.data.objects.new('o', me)
        bpy.context.collection.objects.link(o)
        return o
    o = thing(bm)
    tools = [thing(h) for h in holes]
    for t in tools:
        m = o.modifiers.new('b', 'BOOLEAN')
        m.operation, m.solver, m.object = 'DIFFERENCE', 'EXACT', t
    r = bmesh.new()
    r.from_mesh(o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh())
    for t in [o] + tools: bpy.data.objects.remove(t)
    bmesh.ops.remove_doubles(r, verts=r.verts, dist=1e-4)
    bmesh.ops.dissolve_limit(r, angle_limit=0.002, verts=r.verts, edges=r.edges)
    return r

# ---- adding a shape to a piece

out = {}                           # piece -> triangles: (three points, three normals, material, inside or another mark)
swap = {}                          # materials that change on the mirrored side
longest = lambda piece, mark: 0.35 # edges longer than this are split, so light that does not reach corners can be kept at each point

def add(bm, mat, piece='hull', inside=False, bevel=0.012, steps=2, mirror=False, smooth=40, where=None):
    """where: for each face (middle, normal) -> (material, inside), to give one shape several"""
    if bevel:
        sharp = [e for e in bm.edges if len(e.link_faces) == 2 and e.calc_face_angle(0) > 0.5]
        bmesh.ops.bevel(bm, geom=sharp, offset=bevel, segments=steps, profile=0.5, affect='EDGES', clamp_overlap=True)
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bm.normal_update()
    near = math.cos(math.radians(smooth))
    tris = []
    # Large faces win at a shared corner, so a flat side stays flat and only its edge is round.
    for f in bm.faces:
        if f.calc_area() < 1e-9: continue
        ns = []
        for v in f.verts:
            n = V((0, 0, 0))
            for g in v.link_faces:
                if g.normal.dot(f.normal) > near: n += g.normal * g.calc_area()
            ns.append(n.normalized() if n.length > 0 else f.normal.copy())
        m, i = where(f.calc_center_median(), f.normal) if where else (mat, inside)
        tris.append(([v.co.copy() for v in f.verts], ns, m, i))
    bm.free()
    while True:
        more = []
        done = True
        for p, n, m, i in tris:
            l = [(p[(k + 1) % 3] - p[k]).length for k in range(3)]
            k = l.index(max(l))
            if l[k] <= longest(piece, i):
                more.append((p, n, m, i))
                continue
            done = False
            a, b, c = k, (k + 1) % 3, (k + 2) % 3
            q, nq = (p[a] + p[b]) / 2, (n[a] + n[b]).normalized()
            more += [([p[a], q, p[c]], [n[a], nq, n[c]], m, i), ([q, p[b], p[c]], [nq, n[b], n[c]], m, i)]
        tris = more
        if done: break
    out[piece] += tris
    if mirror:
        f = lambda v: V((-v.x, v.y, v.z))
        for p, n, m, i in tris: out[piece].append(([f(p[0]), f(p[2]), f(p[1])], [f(n[0]), f(n[2]), f(n[1])], swap.get(m, m), i))

# ---- how open each point lies to the light around (the moving pieces are left out of the hull's, they are not always there)

def openness(tris):
    pts = [p for t in tris for p in t[0]]
    tree = BVHTree.FromPolygons(pts, [(i, i + 1, i + 2) for i in range(0, len(pts), 3)])
    rays = []
    for i in range(40):
        u, a = (i + 0.5) / 40, i * 2.39996
        rays.append(V((math.sqrt(u) * math.cos(a), math.sqrt(u) * math.sin(a), math.sqrt(1 - u))))
    known = {}
    result = []
    for ps, ns, m, inside in tris:
        g = (ps[1] - ps[0]).cross(ps[2] - ps[0]).normalized()
        mid = (ps[0] + ps[1] + ps[2]) / 3
        row = []
        for p, n in zip(ps, ns):
            key = (round(p.x, 3), round(p.y, 3), round(p.z, 3), round(n.x, 1), round(n.y, 1), round(n.z, 1))
            if key not in known:
                s, u, d = frame(n)
                at = p + (mid - p) * 0.03 + g * 0.004
                reach = 1.1 if inside else 2.5
                got, buried = 0, 0
                for r in rays:
                    hit = tree.ray_cast(at, s * r.x + u * r.y + d * r.z, reach)
                    got += 1 if hit[0] is None else (hit[3] / reach) ** 0.7
                    buried += hit[0] is not None and hit[1].dot(s * r.x + u * r.y + d * r.z) > 0
                known[key] = None if buried > 0.6 * len(rays) else got / len(rays)   # None: inside of another shape
            row.append(known[key])
        result.append(row)
    # A point inside another shape says nothing about the rest of its triangle; nobody sees it. It takes after its neighbours.
    spot = lambda p: (round(p.x, 3), round(p.y, 3), round(p.z, 3))
    for _ in range(3):
        sums = {}
        for (ps, _n, _m, _i), row in zip(tris, result):
            good = [l for l in row if l is not None]
            for p, l in zip(ps, row):
                if l is None and good:
                    s = sums.setdefault(spot(p), [0, 0])
                    s[0] += sum(good)
                    s[1] += len(good)
        for (ps, _n, _m, _i), row in zip(tris, result):
            for k in range(3):
                if row[k] is None and spot(ps[k]) in sums: row[k] = sums[spot(ps[k])][0] / sums[spot(ps[k])][1]
    return result

def pack(n):
    s = abs(n.x) + abs(n.y) + abs(n.z)
    x, y = n.x / s, n.y / s
    if n.z < 0: x, y = (1 - abs(y)) * (1 if x >= 0 else -1), (1 - abs(x)) * (1 if y >= 0 else -1)
    q = lambda v: int(round(max(-1, min(1, v)) * 32767)) & 0xffff
    return q(x) | q(y) << 16

