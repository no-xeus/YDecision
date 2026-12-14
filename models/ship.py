# Builds the ship and writes models/ship.mesh:  blender -b --factory-startup -P models/ship.py
# The ship's own axes: x right, y up, z back, floor inside at y = 0, as in src/ship.h. What one bumps into are the boxes in
# src/ship.cpp; keep both together. Pieces that move are built round the point they are placed by.
import bpy, bmesh, math, os, struct, sys
from mathutils import Vector as V, Matrix
from mathutils.bvhtree import BVHTree
import random

# Materials, as in shaders/ship.frag.
WHITE, GREY, BLACK, ORANGE, METAL, WALL, FLOOR, SEAT, LAMP, SCREEN, RED, GREEN, HOT, HAZARD, MARK = range(15)
PIECES = ['hull', 'ramp', 'door', 'strut', 'foot', 'glass']
out = {p: [] for p in PIECES}      # triangles: (three points, three normals, material, inside)
random.seed(4)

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

LONGEST, LONGEST_INSIDE = 0.35, 0.2   # edges longer than this are split, so light that does not reach corners can be kept at each point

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
            if l[k] <= (LONGEST_INSIDE if i else LONGEST) or piece == 'glass':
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
        for p, n, m, i in tris: out[piece].append(([f(p[0]), f(p[2]), f(p[1])], [f(n[0]), f(n[2]), f(n[1])], {RED: GREEN}.get(m, m), i))

def both(bm, mat, **k): add(bm, mat, mirror=True, **k)

def pane(points, nudge=0):
    add(mesh(points, [tuple(range(len(points)))]), 0, 'glass', bevel=0)

# ---- the body

def ring(z, side=2.35, top=2.78, shoulder=1.75, belly=-0.42):
    return [(side, 0.1, z), (side, 2.08, z), (shoulder, top, z), (-shoulder, top, z), (-side, 2.08, z), (-side, 0.1, z), (-1.9, belly, z), (1.9, belly, z)]

body = loft([ring(-5.0), ring(4.55), ring(5.0, 2.28, 2.70, 1.72, -0.34)])
window = prism([(0.98, -4.86), (0.98, -2.95), (1.35, -2.5), (2.12, -2.5), (2.12, -4.86)], 'x', -3, 3)
roof_window = prism([(-1.35, -4.8), (1.35, -4.8), (1.2, -3.68), (-1.2, -3.68)], 'y', 2.2, 3)
room = box((-2, 0, -5.5), (2, 2.4, 5.5))
lamp_room = box((-0.24, 2.3, -0.1), (0.24, 2.46, 3.7))

def shell(c, n):
    inside = abs(c.x) < 2.01 and -0.01 < c.y < 2.47 and abs(c.z) < 4.99
    if inside: return (FLOOR if n.y > 0.9 and c.y < 0.1 else WALL, True)
    if c.y < -0.1: return (GREY, False)
    return (WHITE, False)
add(cut(body, [window, roof_window, room, lamp_room]), WHITE, bevel=0.018, where=shell)

# Frames round the windows, a dark seal against the glass.
w = [(1.02, -4.80), (1.02, -2.97), (1.37, -2.56), (2.08, -2.56), (2.08, -4.80)]
for i in range(5):
    a, b = w[i], w[(i + 1) % 5]
    both(beam((2.17, *a), (2.17, *b), 0.09, 0.30, (0, b[1] - a[1], -(b[0] - a[0]))), BLACK, bevel=0.01, where=lambda c, n: (BLACK, c.x < 2.1))
pane([(2.17, y, z) for y, z in w])
pane([(-2.17, y, z) for y, z in reversed(w)])
w = [(-1.30, -4.75), (1.30, -4.75), (1.16, -3.73), (-1.16, -3.73)]
for i in range(4):
    a, b = w[i], w[(i + 1) % 4]
    add(beam((a[0], 2.6, a[1]), (b[0], 2.6, b[1]), 0.12, 0.42, (0, 1, 0)), BLACK, bevel=0.01, where=lambda c, n: (BLACK, c.y < 2.5))
add(beam((0, 2.6, -4.78), (0, 2.6, -3.7), 0.08, 0.16, (0, 1, 0)), BLACK, where=lambda c, n: (BLACK, n.y < -0.5))
pane([(x, 2.62, z) for x, z in w])

# ---- nose and canopy

T, SH, L, N = (1.42, 2.70, -4.96), (2.30, 2.02, -4.96), (2.30, 0.64, -4.96), (0.98, 0.42, -6.95)
def nose(z, x, deck, side, belly, keel): return [(x, side, z), (x, deck, z), (-x, deck, z), (-x, side, z), (-keel, belly, z), (keel, belly, z)]
add(loft([nose(-4.95, 2.34, 0.63, 0.1, -0.42, 1.9), nose(-6.0, 1.72, 0.525, 0.02, -0.40, 1.35), nose(-7.0, 1.04, 0.40, -0.05, -0.30, 0.78), nose(-7.35, 0.74, 0.28, -0.02, -0.18, 0.56)]),
    WHITE, bevel=0.03, steps=3, where=lambda c, n: (BLACK if n.y > 0.8 and c.z > -6.93 else GREY if n.y < -0.4 else WHITE, n.y > 0.8 and c.z > -6.93))
both(prism([(0.06, -6.4), (0.30, -6.4), (0.22, -7.05), (0.08, -7.05)], 'x', 1.1, 1.52), ORANGE)
add(box((-0.42, -0.02, -7.44), (0.42, 0.14, -7.30)), BLACK)                        # what it looks and lands with
for x in (-0.27, 0, 0.27): add(turned([(0, 0.055), (0.03, 0.055)], (x, 0.06, -7.43), (0, 0, -1), 16), LAMP if x else METAL, bevel=0.005)
add(turned([(0, 0.16), (0.12, 0.15), (0.2, 0.08)], (0, -0.38, -6.2), (0, -1, 0), 20), BLACK)

m = lambda p: (-p[0], p[1], p[2])
bars = [(T, N, 0.10), (SH, N, 0.07), (L, N, 0.08), (T, SH, 0.12), (SH, L, 0.12)]
mid = V((0, 1.2, -5.2))
for a, b, wide in bars:
    both(beam(a, b, wide, 0.09, (V(a) + V(b)) / 2 - mid), WHITE, bevel=0.015, where=lambda c, n: (BLACK, True) if n.dot(mid - c) > 0 else (WHITE, False))
for a in (T, N): add(beam(a, m(a), 0.12, 0.09, (0, 0.7, -0.7)), WHITE, bevel=0.015, where=lambda c, n: (BLACK, True) if n.dot(mid - c) > 0 else (WHITE, False))
pane([T, N, m(N), m(T)])
for f in (lambda p: p, m):
    pane([f(T), f(SH), f(N)])
    pane([f(SH), f(L), f(N)])

# ---- outside, on the body

# A spine along the roof with vents, and what listens and talks.
add(loft([[(-0.5, 2.75, z), (0.5, 2.75, z), (0.5 * k, 2.75 + h, z), (-0.5 * k, 2.75 + h, z)] for z, h, k in ((-3.3, 0.03, 0.9), (-2.4, 0.22, 0.72), (4.0, 0.22, 0.72), (4.85, 0.05, 0.85))]), GREY, bevel=0.02)
for z in (-1.6, -1.35, -1.1, 1.6, 1.85, 2.1, 2.35): add(box((-0.3, 2.95, z), (0.3, 2.995, z + 0.14)), BLACK, bevel=0.006)
add(turned([(0, 0.2), (0.05, 0.2), (0.16, 0.12), (0.19, 0.02)], (0, 2.96, 0.4), (0, 1, 0), 24), WHITE)
add(rod((0.2, 2.9, 3.2), (0.2, 3.75, 3.45), 0.012, 8), BLACK, bevel=0)
add(rod((-0.2, 2.9, 3.4), (-0.2, 3.5, 3.6), 0.012, 8), BLACK, bevel=0)
# Plates that stand off the sides and the roof.
both(prism([(1.05, -2.2), (1.75, -2.2), (1.95, -1.9), (1.95, 0.9), (1.05, 0.9)], 'x', 2.33, 2.385), WHITE, bevel=0.015)
both(prism([(1.28, 1.15), (1.95, 1.15), (1.95, 4.2), (1.75, 4.45), (1.28, 4.45)], 'x', 2.33, 2.385), WHITE, bevel=0.015)
both(box((2.33, 1.10, 1.02), (2.40, 1.95, 1.07)), BLACK)
for z in (-2.7, -0.6, 1.5): both(box((0.75, 2.76, z), (1.55, 2.81, z + 1.8)), WHITE, bevel=0.015)
both(prism([(2.02, -4.6), (2.09, -4.6), (2.09, 4.6), (2.02, 4.6)], 'x', 2.33, 2.365), ORANGE, bevel=0.008)
both(box((2.33, 0.78, -2.2), (2.37, 0.9, 1.5)), GREY)
# Steps and handles by the ramp, pipes along the belly.
both(rod((2.36, 0.9, 4.72), (2.36, 1.7, 4.72), 0.018, 8), METAL, bevel=0)
for x in (0.5, 0.62, 0.74): both(rod((x, -0.43, -4.4), (x, -0.43, 4.2), 0.035, 10), METAL, bevel=0)
for z in (-3.6, -1.8, 0, 1.8, 3.6): both(box((0.42, -0.485, z), (0.82, -0.40, z + 0.1)), BLACK)
add(box((-0.3, -0.5, -2.2), (0.3, -0.4, 2.6)), GREY, bevel=0.03)

# Mouths of the small jets.
def jet(at, d, r, mirror=True):
    k = r / 0.16
    add(turned([(-0.05, r * 1.35), (0.02 * k, r * 1.35), (0.05 * k, r * 1.22), (0.05 * k, r), (-0.10 * k, r * 0.55), (-0.11 * k, 0.005)], at, d, 24, False), METAL, bevel=0, mirror=mirror, smooth=30,
        where=lambda c, n: (HOT if (c - V(at)).dot(V(d)) < 0.02 * k and n.dot(V(d)) > 0.1 and (c - V(at) - V(d) * (c - V(at)).dot(V(d))).length < r else METAL, False))
Y = 0.32                                         # the height of the middle of the mass
for z in (-3.70, 4.90):
    if z < 0: jet((2.0, 2.45, z), V((0.79, 0.61, 0)), 0.11)
jet((1.55, 2.76, 4.65), V((0, 1, 0)), 0.11)
jet((2.35, Y, -3.70), V((1, 0, 0)), 0.12)
jet((1.55, -0.42, -4.35), V((0, -1, 0)), 0.17)
jet((1.35, -0.42, 4.55), V((0, -1, 0)), 0.17)

# Pods with the brakes.
def pod(z, r): return [(2.2, Y - r, z), (2.75, Y - r, z), (2.97, Y - r * 0.45, z), (2.97, Y + r * 0.45, z), (2.75, Y + r, z), (2.2, Y + r, z)]
both(loft([pod(-2.72, 0.26), pod(-2.45, 0.33), pod(-1.4, 0.33), [(2.2, Y - 0.2, -0.5), (2.45, Y - 0.2, -0.5), (2.5, Y - 0.1, -0.5), (2.5, Y + 0.1, -0.5), (2.45, Y + 0.2, -0.5), (2.2, Y + 0.2, -0.5)]]), GREY, bevel=0.02)
jet((2.6, Y, -2.72), V((0, 0, -1)), 0.18)

# Wings, thinner and further back towards the tip, with a flap behind.
def slice_(x, front, back, thick, y=0.35):
    c = back - front
    s = [(0, 0), (0.04, 0.6), (0.16, 1), (0.45, 1), (1, 0.16)]
    up = [(x, y + thick * h / 2, front + c * t) for t, h in s]
    return up + [(x, y - thick * h / 2, front + c * t) for t, h in reversed(s[1:])]
both(loft([slice_(2.2, -0.95, 2.72, 0.34), slice_(3.9, 0.0, 2.75, 0.27), slice_(6.95, 1.35, 2.85, 0.15)]), WHITE, bevel=0.008)
for a, b, ta, tb in ((3.95, 5.4, 0.13, 0.10), (5.44, 6.9, 0.10, 0.07)):
    both(loft([slice_(a, 2.76, 3.45, ta), slice_(b, 2.82, 3.45, tb)]), ORANGE if a > 5 else WHITE, bevel=0.006)
both(loft([[(x + 0.13 * math.cos(t) * r, 0.35 + 0.13 * math.sin(t) * r, z) for t in (i * math.tau / 16 for i in range(16))] for x, z, r in ((7.02, 0.75, 0.15), (7.02, 1.0, 0.7), (7.02, 1.4, 1), (7.02, 3.2, 1), (7.02, 3.6, 0.5))]), ORANGE, bevel=0.005)
both(turned([(0, 0.06), (0.05, 0.05), (0.08, 0.02)], (7.14, 0.35, 1.7), (1, 0, 0), 12), RED, bevel=0)
both(beam((4.3, 0.505, 0.75), (4.3, 0.485, 2.6), 0.03, 0.05, (0, 1, 0)), BLACK, bevel=0.005)

# Engines: a cowl with a lip, fan blades ahead, petals behind.
def eng(profile, mat, seg=40, closed=False, **k): both(turned(profile, (3.1, 0.40, 0), (0, 0, 1), seg, closed), mat, bevel=0, **k)
eng([(1.75, 0.50), (1.50, 0.56), (1.42, 0.60), (1.42, 0.645), (1.50, 0.69), (1.75, 0.735), (2.0, 0.745), (2.4, 0.755), (2.42, 0.735), (2.46, 0.735), (2.48, 0.755), (4.1, 0.75), (4.12, 0.73), (4.16, 0.73), (4.18, 0.745), (5.0, 0.69), (5.0, 0.64), (4.6, 0.64), (4.6, 0.5)], WHITE, closed=True, smooth=32,
    where=lambda c, n: (METAL if c.z < 1.56 else BLACK if c.z < 1.76 and (V((c.x, c.y)) - V((3.1, 0.4))).length < 0.57 else ORANGE if 2.0 < c.z < 2.4 else GREY if c.z > 4.17 else WHITE, False))
eng([(1.72, 0.002), (1.72, 0.52)], BLACK)
eng([(1.38, 0.002), (1.42, 0.06), (1.55, 0.13), (1.75, 0.16)], METAL)
for i in range(18):
    a = i * math.tau / 18
    r, s = V((math.cos(a), math.sin(a), 0)), V((-math.sin(a), math.cos(a), 0))
    c = V((3.1, 0.40, 1.64))
    both(mesh([c + r * 0.14 - s * 0.03 + V((0, 0, -0.04)), c + r * 0.14 + s * 0.03 + V((0, 0, 0.04)), c + r * 0.53 + s * 0.07 + V((0, 0, 0.03)), c + r * 0.53 - s * 0.07 + V((0, 0, -0.03)),
               c + r * 0.14 - s * 0.03 + V((0, 0, -0.03)), c + r * 0.14 + s * 0.03 + V((0, 0, 0.05)), c + r * 0.53 + s * 0.07 + V((0, 0, 0.04)), c + r * 0.53 - s * 0.07 + V((0, 0, -0.02))],
              [(0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)]), METAL, bevel=0)
for i in range(16):
    a, h = i * math.tau / 16, math.tau / 34
    def p(t, r, z): return V((3.1 + math.cos(t) * r, 0.40 + math.sin(t) * r, z))
    both(loft([[p(a - h, 0.655, 4.98), p(a + h, 0.655, 4.98), p(a + h, 0.60, 4.98), p(a - h, 0.60, 4.98)], [p(a - h, 0.55, 5.72), p(a + h, 0.55, 5.72), p(a + h, 0.52, 5.72), p(a - h, 0.52, 5.72)]]), METAL, bevel=0.006)
eng([(5.6, 0.51), (5.0, 0.58), (4.75, 0.45), (4.70, 0.002), (4.66, 0.002), (4.70, 0.5), (5.0, 0.62), (5.6, 0.53)], HOT, closed=True)
eng([(4.71, 0.24), (5.05, 0.20), (5.35, 0.05), (5.38, 0.002)], METAL)
both(loft([[(2.3, 0.1, 1.9), (2.9, 0.1, 1.9), (2.9, 0.85, 1.9), (2.3, 0.75, 1.9)], [(2.3, 0.1, 4.9), (2.8, 0.1, 4.9), (2.8, 0.75, 4.9), (2.3, 0.7, 4.9)]]), GREY)
both(box((2.95, -0.40, 2.7), (3.25, -0.30, 3.9)), GREY, bevel=0.02)
jet((3.84, Y, 4.90), V((1, 0, 0)), 0.11)

# Fins.
def fin(y, front, back, thick): return [(3.1 + thick * s / 2, y, front + (back - front) * t) for t, s in ((0, 0), (0.12, 0.8), (0.4, 1), (1, 0.2), (1, -0.2), (0.4, -1), (0.12, -0.8))]
both(loft([fin(1.02, 2.95, 5.15, 0.20), fin(2.75, 4.05, 5.35, 0.10), fin(3.10, 4.40, 5.40, 0.07)]), WHITE, bevel=0.008, where=lambda c, n: (ORANGE if c.y > 2.45 else WHITE, False))
both(loft([fin(1.3, 5.17, 5.50, 0.08), fin(2.6, 5.36, 5.62, 0.05)]), ORANGE, bevel=0.005)
both(turned([(0, 0.035), (0.05, 0.02)], (3.1, 3.0, 5.4), (0, 0, 1), 10), LAMP, bevel=0)

# Name and number.
side = Matrix.Translation((2.39, 1.52, -0.65)) @ Matrix(((0, 0, 1, 0), (0, 1, 0, 0), (-1, 0, 0, 0), (0, 0, 0, 1)))
add(text('YD-01', 0.62, side), MARK, bevel=0)
add(text('YD-01', 0.62, Matrix.Translation((-2.39, 1.52, -0.65)) @ Matrix(((0, 0, -1, 0), (0, 1, 0, 0), (1, 0, 0, 0), (0, 0, 0, 1)))), MARK, bevel=0)
add(text('01', 0.55, Matrix.Translation((5.0, 0.478, 1.75)) @ Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))), MARK, bevel=0)

# Where the legs come out.
for z in (-3.9, 3.9):
    both(turned([(-0.1, 0.30), (0.05, 0.30), (0.08, 0.27), (0.08, 0.16), (-0.05, 0.16)], (1.8, -0.41, z), (0, -1, 0), 28), GREY, bevel=0, smooth=30)

# ---- the hold

IN = dict(inside=True)
for z in (-1.55, -0.35, 0.95, 2.25, 3.55, 4.72):     # ribs
    both(loft([[(2.02, 0.0, z), (1.93, 0.0, z), (1.93, 2.12, z), (1.72, 2.33, z), (0.36, 2.33, z), (0.36, 2.42, z), (2.02, 2.42, z)], [(2.02, 0.0, z + 0.13), (1.93, 0.0, z + 0.13), (1.93, 2.12, z + 0.13), (1.72, 2.33, z + 0.13), (0.36, 2.33, z + 0.13), (0.36, 2.42, z + 0.13), (2.02, 2.42, z + 0.13)]]), GREY, bevel=0.01, **IN)
for a, b in ((-1.42, -0.35), (-0.22, 0.95), (1.08, 2.25), (2.38, 3.55), (3.68, 4.72)):   # panels between
    both(box((1.975, 0.42, a + 0.05), (2.02, 1.12, b - 0.05)), WALL, bevel=0.012, **IN)
    both(box((1.975, 1.18, a + 0.05), (2.02, 2.02, b - 0.05)), WALL, bevel=0.012, **IN)
    both(box((1.955, 0.70, (a + b) / 2 - 0.16), (2.0, 0.76, (a + b) / 2 + 0.16)), BLACK, bevel=0.008, **IN)
    both(box((0.45, 2.365, a + 0.06), (1.6, 2.42, b - 0.06)), WALL, bevel=0.012, **IN)
both(box((1.80, 0.0, -1.2), (2.02, 0.33, 4.6)), GREY, bevel=0.015, **IN)
both(box((1.78, 0.33, -1.2), (2.02, 0.352, 4.6)), BLACK, bevel=0.006, **IN)
for z in (-0.6, 0.6, 1.8, 3.0, 4.1): both(box((1.79, 0.12, z - 0.2), (1.81, 0.24, z + 0.2)), ORANGE, bevel=0.005, **IN)
both(rod((1.84, 2.24, -1.7), (1.84, 2.24, 4.8), 0.035, 10), ORANGE, bevel=0, **IN)
both(rod((1.91, 2.16, -1.7), (1.91, 2.16, 4.8), 0.022, 10), METAL, bevel=0, **IN)
for z in (-0.9, 0.6, 2.1, 3.6):                       # rings to tie things down, level with the floor
    both(turned([(0, 0.075), (0.004, 0.075), (0.004, 0.05), (0, 0.05)], (1.35, 0.0, z), (0, 1, 0), 20), METAL, bevel=0, **IN)
add(box((-0.2, 2.40, -0.05), (0.2, 2.44, 3.65)), LAMP, bevel=0.004, **IN)
for x in (-0.23, 0.23): add(box((x - 0.03, 2.35, -0.12), (x + 0.03, 2.42, 3.72)), BLACK, bevel=0.008, **IN)
for z in (1.1, 2.4): add(box((-0.22, 2.37, z), (0.22, 2.42, z + 0.04)), BLACK, bevel=0.006, **IN)
both(prism([(1.5, 0.0), (2.02, 0.0), (2.02, 2.42), (1.3, 2.42), (1.5, 2.2)], 'z', 4.84, 5.0), HAZARD, bevel=0.01, where=lambda c, n: (HAZARD, n.z < 0.5 and n.x > -2))
both(rod((1.62, 0.55, 4.78), (1.62, 1.7, 4.78), 0.03, 12), METAL, bevel=0, **IN)          # what lifts the ramp

# The wall towards the cockpit, with the frame of the door.
add(cut(box((-2.02, 0, -1.88), (2.02, 2.42, -1.72)), [box((-0.55, -1, -3), (0.55, 2.1, 0))]), WALL, bevel=0.01, **IN)
both(prism([(0.55, 0.0), (0.68, 0.0), (0.68, 2.23), (-0.01, 2.23), (-0.01, 2.10), (0.45, 2.10), (0.55, 2.0)], 'z', -1.95, -1.7), ORANGE, bevel=0.012, **IN)
add(box((-0.75, 2.17, -1.71), (1.95, 2.25, -1.60)), BLACK, **IN)                                          # the rail it hangs on
add(box((-0.98, 1.12, -1.72), (-0.80, 1.40, -1.68)), BLACK, **IN)
add(box((-0.95, 1.27, -1.685), (-0.83, 1.37, -1.675)), SCREEN, bevel=0, **IN)
add(box((-1.85, 0.5, -1.72), (-1.15, 2.0, -1.62)), GREY, bevel=0.02, **IN)
for y in (0.75, 1.1, 1.45): add(box((-1.78, y, -1.625), (-1.22, y + 0.28, -1.605)), WALL, bevel=0.008, **IN)
add(text('HOLD', 0.14, Matrix.Translation((0, 2.30, -1.715)), 0.003), MARK, bevel=0, **IN)

# ---- the cockpit

# Seat: shell, cushions, head rest, arms, with sticks at their ends.
def padded(a, b, mat, r=0.05, tilt=0, round_=None):
    b_ = box(a, b)
    if tilt: bmesh.ops.rotate(b_, verts=b_.verts, cent=round_, matrix=Matrix.Rotation(tilt, 3, 'X'))
    add(b_, mat, bevel=r, steps=4, smooth=60, **IN)
c = V((0, 0.5, -3.02))
add(turned([(0, 0.24), (0.05, 0.22), (0.08, 0.09), (0.36, 0.08)], (0, 0, -3.3), (0, 1, 0), 24), METAL, bevel=0, **IN)
add(box((-0.27, 0.34, -3.58), (0.27, 0.42, -3.02)), GREY, bevel=0.025, **IN)
padded((-0.24, 0.41, -3.60), (0.24, 0.53, -3.08), SEAT, 0.05)
for x in (-0.25, 0.25): padded((x - 0.055, 0.43, -3.56), (x + 0.055, 0.58, -3.08), SEAT, 0.045)
padded((-0.25, 0.50, -3.10), (0.25, 1.16, -2.98), SEAT, 0.05, 0.14, c)
for x in (-0.235, 0.235): padded((x - 0.05, 0.62, -3.17), (x + 0.05, 1.08, -3.02), SEAT, 0.04, 0.14, c)
padded((-0.28, 0.46, -2.99), (0.28, 1.26, -2.94), GREY, 0.02, 0.14, c)
padded((-0.15, 1.20, -3.09), (0.15, 1.42, -2.98), SEAT, 0.045, 0.14, c)
both(box((0.32, 0.62, -3.55), (0.41, 0.69, -3.05)), BLACK, bevel=0.02, **IN)
both(box((0.34, 0.40, -3.15), (0.39, 0.64, -3.08)), GREY, **IN)
both(rod((0.365, 0.68, -3.50), (0.365, 0.84, -3.52), 0.022, 12), BLACK, bevel=0, **IN)
both(turned([(0, 0.012), (0.01, 0.03), (0.05, 0.034), (0.08, 0.012)], (0.365, 0.82, -3.52), (0, 1, -0.1), 14), ORANGE, bevel=0, **IN)
for x in (-0.15, 0.15): add(beam((x, 1.12, -3.15), (x * 0.5, 0.62, -3.19), 0.045, 0.012, (0, 0, -1)), ORANGE, bevel=0.003, **IN)

# Console, its screens turned to the pilot.
both(prism([(0.0, -4.95), (0.62, -4.95), (0.80, -4.72), (0.68, -4.30), (0.45, -4.36), (0.0, -4.62)], 'x', 0.12, 1.02), BLACK, bevel=0.015, **IN)
add(prism([(0.0, -4.95), (0.66, -4.95), (0.84, -4.74), (0.64, -4.24), (0.40, -4.30), (0.0, -4.62)], 'x', -0.13, 0.13), GREY, bevel=0.015, **IN)
def on_desk(x, t, wide, high, mat, up=0.006, k=0.006):   # t: 0 at the rear edge, 1 at the front; the desk rises to the front
    a, b = V((x, 0.68, -4.30)), V((x, 0.80, -4.72))
    d = (b - a).normalized()
    n = V((0, -d.z, d.y))
    p = a + (b - a) * t + n * up
    add(loft([[p + V((sx * wide / 2, 0, 0)) + d * sy * high / 2 + n * h for sx, sy in ((-1, -1), (1, -1), (1, 1), (-1, 1))] for h in (0, 0.008)]), mat, bevel=k, steps=1, **IN)
for x in (-0.57, 0.57):
    on_desk(x, 0.18, 0.80, 0.10, GREY)
    for i in range(8): on_desk(x - 0.33 + i * 0.094, 0.18, 0.05, 0.05, random.choice((WALL, WALL, ORANGE, LAMP, GREY)), 0.014, 0.004)
# Upright screens behind the desk.
def screen(at, wide, high, lean, yaw):
    M = Matrix.Translation(at) @ Matrix.Rotation(yaw, 4, 'Y') @ Matrix.Rotation(lean, 4, 'X')
    for grow, z0, z1, mat, k in ((0.018, -0.03, 0, BLACK, 0.008), (0, 0, 0.003, SCREEN, 0)):
        b_ = box((-wide / 2 - grow, -high / 2 - grow, z0), (wide / 2 + grow, high / 2 + grow, z1))
        b_.transform(M)
        add(b_, mat, bevel=k, **IN)
screen((-0.55, 0.845, -4.66), 0.62, 0.20, -0.45, 0.16)
screen((0.55, 0.845, -4.66), 0.62, 0.20, -0.45, -0.16)
screen((0, 0.86, -4.64), 0.24, 0.17, -0.45, 0)
for x in (-0.14, 0.14): add(prism([(0.06, -4.42), (0.10, -4.46), (0.24, -4.34), (0.22, -4.30)], 'x', x - 0.06, x + 0.06), METAL, bevel=0.006, **IN)
# Consoles along the sides.
both(prism([(1.45, 0.0), (2.02, 0.0), (2.02, 0.78), (1.80, 0.78), (1.45, 0.66)], 'z', -4.92, -2.6), GREY, bevel=0.02, **IN)
for z in (-4.5, -4.0, -3.5, -3.0):
    both(loft([[(1.50, 0.685 + h, z - 0.18), (1.76, 0.775 + h, z - 0.18), (1.76, 0.775 + h, z + 0.18), (1.50, 0.685 + h, z + 0.18)] for h in (0, 0.012)]), SCREEN if z == -4.0 else BLACK, bevel=0.005, steps=1, **IN)
    if z != -4.0:
        for i in range(3):
            for j in range(4):
                p = V((1.545 + i * 0.08, 0.715 + i * 0.0277, z - 0.135 + j * 0.09))
                both(box(p - V((0.02, 0.01, 0.025)), p + V((0.02, 0.012, 0.025))), random.choice((WALL, GREY, GREY, ORANGE, LAMP)), bevel=0.004, steps=1, **IN)
both(box((1.44, 0.10, -4.2), (1.46, 0.5, -2.9)), BLACK, **IN)
both(box((1.96, 0.02, -2.42), (2.02, 2.1, -1.95)), WALL, bevel=0.015, **IN)
# Ceiling: lamp and switches.
add(box((-0.62, 2.36, -2.72), (0.62, 2.42, -2.48)), BLACK, bevel=0.012, **IN)
add(box((-0.56, 2.352, -2.68), (0.56, 2.37, -2.52)), LAMP, bevel=0.004, **IN)
add(box((-0.35, 2.33, -3.55), (0.35, 2.42, -3.0)), GREY, bevel=0.02, **IN)
for i in range(7):
    for j in range(4): add(box((-0.29 + i * 0.09, 2.31, -3.48 + j * 0.12), (-0.25 + i * 0.09, 2.335, -3.42 + j * 0.12)), random.choice((WALL, BLACK, ORANGE, LAMP)), bevel=0.004, steps=1, **IN)
for z in (-3.62, -2.35): both(loft([[(x, y, zz) for x, y in ((2.02, 2.15), (1.96, 2.15), (1.70, 2.36), (1.70, 2.42), (2.02, 2.42))] for zz in (z, z + 0.1)]), GREY, **IN)

# ---- pieces that move

# Ramp: y is its upper side, z points away from the hinge.
RL, RW = 1.25, 1.6
add(box((-RW, -0.06, -RL), (RW, 0.048, RL)), GREY, 'ramp', bevel=0.015, where=lambda c, n: (GREY, False) if n.y > -0.5 else (WHITE, False))
for i in range(11): add(box((-RW + 0.22, 0.045, -1.1 + i * 0.22), (RW - 0.22, 0.06, -1.06 + i * 0.22)), BLACK, 'ramp', bevel=0.005, steps=1)
for x in (-1, 1): add(box((x * 1.49 - 0.09, 0.044, -RL + 0.02), (x * 1.49 + 0.09, 0.058, RL - 0.02)), HAZARD, 'ramp', bevel=0.005, steps=1)
for a, b in ((-1.45, -0.1), (0.1, 1.45)): add(box((a, -0.085, -1.0), (b, -0.055, 1.05)), WHITE, 'ramp', bevel=0.02)
add(box((-1.5, -0.075, 0.98), (1.5, -0.05, 1.18)), ORANGE, 'ramp', bevel=0.01)
# Door, round its middle.
add(box((-0.6, -1.05, -0.04), (0.6, 1.05, 0.04)), ORANGE, 'door', bevel=0.012, **IN)
for z in (-0.045, 0.045):
    add(box((-0.48, -0.92, z - 0.012), (0.48, -0.15, z + 0.012)), GREY, 'door', bevel=0.012, **IN)
    for x in (-0.28, 0.28): add(box((x - 0.2, 0.0, z - 0.012), (x + 0.2, 0.82, z + 0.012)), ORANGE, 'door', bevel=0.012, **IN)
    add(box((-0.5, -0.08, z - 0.02), (-0.38, -0.05, z + 0.02)), METAL, 'door', **IN)
# Leg: the strut is 1 long and gets stretched; the foot stands on y = 0.
add(turned([(0, 0.06), (1, 0.06)], (0, -1, 0), (0, 1, 0), 24), METAL, 'strut', bevel=0)
add(turned([(0, 0.10), (0.55, 0.10)], (0, -0.55, 0), (0, 1, 0), 24), GREY, 'strut', bevel=0)
add(loft([[(x * k, y, z * k) for x, z in ((0.14, -0.38), (0.30, -0.22), (0.30, 0.22), (0.14, 0.38), (-0.14, 0.38), (-0.30, 0.22), (-0.30, -0.22), (-0.14, -0.38))] for y, k in ((0, 0.94), (0.02, 1), (0.05, 1), (0.085, 0.55))]), GREY, 'foot', bevel=0.005)
add(turned([(0.07, 0.11), (0.16, 0.085)], (0, 0, 0), (0, 1, 0), 24), BLACK, 'foot', bevel=0.008)
add(box((-0.30, 0.0, -0.06), (0.30, 0.05, 0.06)), ORANGE, 'foot', bevel=0.005)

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

data, heads = b'', []
first = 0
for piece in PIECES:
    tris = out[piece]
    light = [[1, 1, 1]] * len(tris) if piece == 'glass' else openness(tris)
    tris, light = zip(*[(t, l) for t, l in zip(tris, light) if None not in l])   # the rest is wholly hidden
    verts, index, seen = [], [], {}
    for (ps, ns, m, inside), ls in zip(tris, light):
        for p, n, l in zip(ps, ns, ls):
            v = struct.pack('<3fII', p.x, p.y, p.z, pack(n), m | int(l * 255) << 8 | int(inside) << 16)
            if v not in seen: seen[v] = len(verts); verts.append(v)
            index.append(seen[v])
    heads.append((first, len(index)))
    first += len(index)
    out[piece] = (verts, index)
    print(piece, len(tris), 'triangles', len(verts), 'corners')
base = 0
alls, ids = [], []
for piece in PIECES:
    verts, index = out[piece]
    ids += [base + i for i in index]
    alls += verts
    base += len(verts)
path = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'ship.mesh')
with open(path, 'wb') as f:
    f.write(struct.pack('<4I', 0x50494853, len(PIECES), len(alls), len(ids)))
    for h in heads: f.write(struct.pack('<2I', *h))
    f.write(b''.join(alls))
    f.write(struct.pack('<%dI' % len(ids), *ids))
print('wrote', path, os.path.getsize(path) // 1024, 'kB')
