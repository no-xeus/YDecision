# Builds everything a person can be made of and writes models/body.mesh:  blender -b --factory-startup -P models/body.py
# First the replacements: composite shells, pistons and artificial muscle, round the skeleton of somebody 1.80 m tall who stands
# with the arms half raised (models/skeleton.json): metres, y up, facing +z, the left side at +x. Every part hangs on its own joint
# and can be swapped: `piece 'Shin:guarded'` is another shin. Living parts, faces, hair and clothes come from models/person.bin,
# which models/person.py makes (not kept in git: half a gigabyte). The recordings in models/moves.bin belong to the same skeleton.
import json, math, os, pickle, random, struct, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
import kit
from kit import *
from mathutils import Quaternion, noise

HERE = os.path.dirname(os.path.abspath(__file__))
# The bones that move, in the order of moves.bin.
BONES = ['pelvis', 'spine_01', 'spine_02', 'spine_03', 'neck_01', 'head', 'clavicle_l', 'upperarm_l', 'lowerarm_l', 'hand_l', 'clavicle_r', 'upperarm_r', 'lowerarm_r', 'hand_r',
         'thigh_l', 'calf_l', 'foot_l', 'ball_l', 'thigh_r', 'calf_r', 'foot_r', 'ball_r']
REST = {k: (V(v['at']), Quaternion((v['rot'][3], *v['rot'][:3]))) for k, v in json.load(open(os.path.join(HERE, 'skeleton.json'))).items()}
at = lambda b: REST[b][0]

# Materials, as in shaders/suit.frag.
CLOTH, CLOTH2, SHELL, DARK, METAL, BRASS, RED, RUBBER, VISOR, GLOW, MARK, REDMARK, STRAP, MUSCLE, GREY, SKIN, HAIR, FABRIC, LEATHER, EYE, ENAMEL = range(21)
# The places for parts, as `Slot` in src/figure.h. Those in PAIRS are built for the left side and mirrored.
SLOTS = ['Helmet', 'Neck', 'Torso', 'Waist', 'Pelvis', 'Pack', 'UpperArmL', 'UpperArmR', 'ForearmL', 'ForearmR', 'HandL', 'HandR', 'ThighL', 'ThighR', 'ShinL', 'ShinR', 'FootL', 'FootR',
         'Head', 'Hair', 'Top', 'SleeveL', 'SleeveR', 'Trousers', 'LegL', 'LegR', 'Wrap']
PAIRS = ['UpperArm', 'Forearm', 'Hand', 'Thigh', 'Shin', 'Foot']
kit.longest = lambda piece, mark: 0.12
skins = []                               # how the points of a shape follow the bones; a triangle's mark is a place in this list
random.seed(7)

def skin(weights):
    """weights: place -> {bone: share}"""
    skins.append(weights)
    return len(skins) - 1
MIRROR = 1000

def put(bm, mat, how, piece='Torso', mirror=True, bevel=0.004, steps=2, smooth=40, where=None):
    """Of a pair the mirrored half always goes to the right part; of the others only when `mirror` says so."""
    slot, _, kind = piece.partition(':')
    tail = ':' + kind if kind else ''
    left, right = (slot + 'L' + tail, slot + 'R' + tail) if slot in PAIRS else (piece, piece)
    for p in (left, right): out.setdefault(p, [])
    first = len(out[left])
    add(bm, mat, left, how, bevel, steps, False, smooth, where)
    if mirror or slot in PAIRS:
        f = lambda v: V((-v.x, v.y, v.z))
        for p, n, m, i in out[left][first:]: out[right].append(([f(p[0]), f(p[2]), f(p[1])], [f(n[0]), f(n[2]), f(n[1])], m, i + MIRROR))
def one(bm, mat, how, piece='Torso', **k): put(bm, mat, how, piece, False, **k)
fixed = {}
def rigid(bone):
    if bone not in fixed: fixed[bone] = skin(lambda p: {bone: 1})
    return fixed[bone]

# Pistons and muscles: something between two points on two bones. The game works out how each lies now (src/figure.cpp):
# a barrel that stays at the first point, a rod that stays at the second, and a muscle that stretches and gets thin.
links = []                               # (bone, point, bone, point); the next one is its mirror image
BARREL, ROD, STRETCH = range(3)
def link(a, p, b, q):
    f = lambda v: V((-v.x, v.y, v.z))
    links.append((a, V(p), b, V(q)))
    links.append((swapped(a), f(V(p)), swapped(b), f(V(q))))
    return len(links) - 2
def swapped(b):
    if isinstance(b, tuple): return (b[0] ^ 1, b[1])
    return b[:-2] + {'_l': '_r', '_r': '_l'}.get(b[-2:], b[-2:])

smoothstep = lambda a, b, x: (lambda t: t * t * (3 - 2 * t))(max(0, min(1, (x - a) / (b - a))))

# ---- cloth

def path(points, round_):
    """A line through the points with its corners rounded, as short straight pieces: places and the way walked."""
    ps = [V(p) for p in points]
    line = [ps[0]]
    for a, b, c in zip(ps, ps[1:], ps[2:]):
        r = min(round_, (a - b).length * 0.45, (c - b).length * 0.45)
        p, q = b + (a - b).normalized() * r, b + (c - b).normalized() * r
        line += [(p * (1 - t) ** 2 + b * 2 * t * (1 - t) + q * t * t) for t in (i / 10 for i in range(11))]
    line.append(ps[-1])
    way = [0]
    for a, b in zip(line, line[1:]): way.append(way[-1] + (b - a).length)
    return line, way

def along(line, way, s):
    for i in range(len(way) - 1):
        if s <= way[i + 1] or i == len(way) - 2:
            t = (s - way[i]) / max(way[i + 1] - way[i], 1e-9)
            return line[i].lerp(line[i + 1], t), (line[i + 1] - line[i]).normalized()

def nearest(line, way, p):
    best = (1e9, 0)
    for i in range(len(line) - 1):
        d = line[i + 1] - line[i]
        t = max(0, min(1, (p - line[i]).dot(d) / max(d.dot(d), 1e-12)))
        best = min(best, ((p - line[i] - d * t).length, way[i] + d.length * t))
    return best[1]

def curve(table, s):   # (way, value) pairs, smooth between
    for (a, x), (b, y) in zip(table, table[1:]):
        if s <= b: return x + (y - x) * smoothstep(a, b, s)
    return table[-1][1]

def tube(line, way, radii, seg=36, step=0.009, start=None, squash=1.0, crumple=0.0035, gathers=()):
    """A sleeve round a line. gathers: (way, width, height) of places where it is bunched up."""
    total = way[-1]
    n = max(2, int(total / step))
    side = None
    rings = []
    for i in range(n + 1):
        s = total * i / n
        c, d = along(line, way, s)
        if side is None: side = (V(start or (1, 0, 0)) - d * d.dot(V(start or (1, 0, 0)))).normalized()
        side = (side - d * d.dot(side)).normalized()
        up = d.cross(side)
        ring = []
        for k in range(seg):
            a = k * math.tau / seg
            o = side * math.cos(a) + up * math.sin(a) * squash
            p = c + o * curve(radii, s)
            r = crumple * (noise.noise(p * 16) + 0.5 * noise.noise(p * 37))
            for g, w, h in gathers: r += h * math.exp(-((s - g) / w) ** 2) * math.sin((s - g) * 260 + 2.5 * noise.noise(p * 13) + 1.2 * math.sin(a * 2))
            ring.append(p + o * r)
        rings.append(ring)
    return loft(rings)


# ---- tools for hard and sewn parts

def placed(bm, where, x, y):
    """Puts a shape built round the origin at `where`, its x and y axes along those given."""
    x = V(x).normalized()
    y = (V(y) - x * x.dot(V(y))).normalized()
    z = x.cross(y)
    bm.transform(Matrix(((x.x, y.x, z.x, where[0]), (x.y, y.y, z.y, where[1]), (x.z, y.z, z.z, where[2]), (0, 0, 0, 1))))
    return bm

def cushion(a, b, bulge=0.012, r=0.018, rough=0.0025):
    """A stuffed bag."""
    a, b = V(a), V(b)
    bm = box(a, b)
    bmesh.ops.bevel(bm, geom=list(bm.edges), offset=r, segments=3, profile=0.5, affect='EDGES', clamp_overlap=True)
    for _ in range(5):
        long_ = [e for e in bm.edges if e.calc_length() > 0.022]
        if not long_: break
        bmesh.ops.subdivide_edges(bm, edges=long_, cuts=1, use_grid_fill=True)
    bm.normal_update()
    c, h = (a + b) / 2, (b - a) / 2
    move = {}
    for v in bm.verts:
        q = V([(v.co[k] - c[k]) / h[k] for k in range(3)])
        flat = max(0, (1 - q.x ** 4)) * max(0, (1 - q.y ** 4)) + max(0, (1 - q.y ** 4)) * max(0, (1 - q.z ** 4)) + max(0, (1 - q.x ** 4)) * max(0, (1 - q.z ** 4))
        move[v] = v.normal * (bulge * min(flat, 1) + rough * (noise.noise(v.co * 22) + 0.6 * noise.noise(v.co * 51)))
    for v, m in move.items(): v.co += m
    return bm

def band(points, wide, thick, face, round_=0.03, step=0.02):
    """A flat strap along a line; face: place -> the way its broad side looks."""
    line, way = path(points, round_)
    n = max(2, int(way[-1] / step))
    rings = []
    for i in range(n + 1):
        c, d = along(line, way, way[-1] * i / n)
        f = V(face(c))
        f = (f - d * d.dot(f)).normalized()
        s = d.cross(f) * wide / 2
        f = f * thick / 2
        rings.append([c + s + f, c - s + f, c - s - f, c + s - f])
    return loft(rings)

def buckle(where, x, y, how, piece='Torso', size=1.0, mirror=True, mat=DARK):
    k = size
    for a, b, m in (((-0.018, -0.022, 0), (0.018, 0.022, 0.007), mat), ((-0.012, -0.006, 0.006), (0.012, 0.014, 0.010), mat), ((-0.021, -0.030, 0.001), (0.021, -0.023, 0.008), METAL)):
        put(placed(box([q * k for q in a], [q * k for q in b]), where, x, y), m, how, piece, mirror, bevel=0.002 * k)

def bolt(where, d, r, how, piece='Torso', mirror=True):
    put(turned([(-0.004, r), (0.002, r), (0.0035, r * 0.8), (0.0035, r * 0.5), (0.0015, r * 0.45)], where, d, 20), BRASS, how, piece, mirror, bevel=0)

def label(words, size, where, x, y, how, piece='Torso', mat=MARK):
    b = text(words, size, Matrix.Identity(4), 0.0008)
    one(placed(b, where, x, y), mat, how, piece, bevel=0)

def clip(where, x, y, how, piece='Torso', mirror=True):   # an orange hook
    ring = [V((0.011 * math.cos(a), 0.020 * math.sin(a), 0)) for a in (i * math.tau / 14 for i in range(14))]
    rings = [[p * (1 + 0.0035 * math.cos(b) / p.length) + V((0, 0, 0.0035 * math.sin(b))) for b in (j * math.tau / 8 for j in range(8))] for p in ring]
    put(placed(loft(rings + [rings[0]], caps=False), where, x, y), RED, how, piece, mirror, bevel=0, smooth=70)
    put(placed(box((-0.006, 0.016, -0.005), (0.006, 0.034, 0.005)), where, x, y), RED, how, piece, mirror, bevel=0.002)

def hose(points, r, how, piece='Torso', mirror=False, mat=RUBBER, round_=0.06):
    line, way = path(points, round_)
    n = int(way[-1] / 0.005)
    rings = []
    side = None
    for i in range(n + 1):
        c, d = along(line, way, way[-1] * i / n)
        if side is None: side = frame(d)[0]
        side = (side - d * d.dot(side)).normalized()
        u = d.cross(side)
        rings.append([c + (side * math.cos(a) + u * math.sin(a)) * r * (1 + 0.10 * (i % 2)) for a in (k * math.tau / 12 for k in range(12))])
    put(loft(rings), mat, how, piece, mirror, bevel=0, smooth=80)

# ---- tools for limbs

class Frame:
    """Places along a limb: x out of the body, y back towards the joint it hangs on, z ahead; from that joint."""
    def __init__(self, o, y, z):
        self.o, self.y = V(o), V(y).normalized()
        self.z = (V(z) - self.y * self.y.dot(V(z))).normalized()
        self.x = self.y.cross(self.z)
    def __call__(self, x, y, z): return self.o + self.x * x + self.y * y + self.z * z
    def way(self, x, y, z): return self.x * x + self.y * y + self.z * z
    def put(self, bm): return placed(bm, self.o, self.x, self.y)

def hull(points, both=False):
    """The tightest shape with flat faces round some points; both: and their mirror images"""
    ps = [V(p) for p in points]
    if both: ps += [V((-p.x, p.y, p.z)) for p in ps]
    bm = bmesh.new()
    for p in ps: bm.verts.new(p)
    r = bmesh.ops.convex_hull(bm, input=bm.verts)
    bmesh.ops.delete(bm, geom=list({g for g in r['geom_interior'] + r['geom_unused'] if isinstance(g, bmesh.types.BMVert)}), context='VERTS')
    bmesh.ops.dissolve_limit(bm, angle_limit=0.02, verts=bm.verts, edges=bm.edges)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    return bm

def ring(row, seg, e=0.8, a0=0, a1=None, shrink=0):
    y, rx, rz, cx, cz = row
    n = seg if a1 is None else seg + 1
    full = math.tau if a1 is None else a1 - a0
    f = lambda v: math.copysign(abs(v) ** e, v)
    return [V((cx + (rx - shrink) * f(math.cos(a0 + full * i / seg)), y, cz + (rz - shrink) * f(math.sin(a0 + full * i / seg)))) for i in range(n)]
def shell(fr, rows, seg=12, e=0.75):
    """A closed shape round a limb. rows: (y, half width, half depth, middle x, middle z)"""
    return fr.put(loft([ring(r, seg, e) for r in rows]))
def plate(fr, rows, a0, a1, thick=0.006, seg=8, e=0.75):
    """A part of such a shape between two angles (degrees from x to z), as a sheet."""
    a0, a1 = math.radians(a0), math.radians(a1)
    return fr.put(loft([ring(r, seg, e, a0, a1) + ring(r, seg, e, a0, a1, thick)[::-1] for r in rows]))
def slab(points, axis, lo, hi, fr):
    return fr.put(prism(points, axis, lo, hi))

def muscle(k, r, ribs, piece, flat=1.0, side=(1, 0, 0), ends=0.40, mat=MUSCLE, cap=GREY, fat=0.5):
    """A bundle of fibres along a link, thickest at `fat` of its way, held by a cap at both ends."""
    a, b = links[k][1], links[k][3]
    d = b - a
    l, d = d.length, d.normalized()
    x = (V(side) - d * d.dot(V(side))).normalized()
    y = d.cross(x)
    seg, rows = ribs * 6, []
    for i in range(25):
        t = i / 24
        u = t ** (math.log(0.5) / math.log(fat))
        big = r * (ends + (1 - ends) * math.sin(math.pi * u) ** 0.8)
        row = []
        for j in range(seg):
            w = j * math.tau / seg
            groove = abs(math.sin(w * ribs / 2)) ** 0.5
            q = big * (0.84 + 0.16 * groove)
            row.append(a + d * l * t + x * q * math.cos(w) + y * q * flat * math.sin(w))
        rows.append(row)
    S = skin(lambda p: {(k, STRETCH): 1})
    put(loft(rows), mat, S, piece, bevel=0, smooth=50)
    for t, way in ((0, 1), (1, -1)):
        c = a + d * l * t
        e = r * ends
        bm = turned([(-0.004, e * 1.0), (0, e * 1.25), (0.010, e * 1.45), (0.022, e * 1.55), (0.025, e * 1.40)], (0, 0, 0), (0, 0, 1), 10)
        bmesh.ops.scale(bm, vec=(1, flat, 1), verts=bm.verts)
        put(placed(bm, c, x * way, y), cap, S, piece, bevel=0, smooth=30)

def piston(k, r, piece, share=0.58, mat=GREY):
    a, b = links[k][1], links[k][3]
    d = b - a
    l, d = d.length, d.normalized()
    B, R = skin(lambda p: {(k, BARREL): 1}), skin(lambda p: {(k, ROD): 1})
    s = l * share
    put(turned([(-r * 0.6, r * 0.7), (0, r * 0.9), (r, r), (s - r, r), (s - r * 0.9, r * 1.18), (s, r * 1.18), (s + 0.002, r * 0.7)], a, d, 16), mat, B, piece, bevel=0, smooth=30)
    put(turned([(s * 0.30, r * 1.06), (s * 0.30 + 0.008, r * 1.06)], a, d, 16), RED, B, piece, bevel=0)
    put(rod(a + d * s * 0.5, b, r * 0.52, 14), METAL, R, piece, bevel=0)
    put(turned([(-r * 1.5, r * 0.75), (-r, r * 0.95), (r * 0.5, r * 0.95), (r * 0.8, r * 0.6)], b, d, 12), DARK, R, piece, bevel=0, smooth=30)

def hub(c, axis, r, deep, how, piece, mat=DARK, accent=RED):
    """A round joint seen from its side: rim, groove, coloured ring, bolt."""
    c, axis = V(c), V(axis).normalized()
    put(turned([(-deep, r * 0.94), (-0.004, r), (0.004, r), (0.007, r * 0.92), (0.007, r * 0.72), (0.002, r * 0.70), (0.002, r * 0.46), (0.008, r * 0.42), (0.009, r * 0.2)], c, axis, 32), mat, how, piece, bevel=0, smooth=30)
    if accent is not None: put(turned([(0.001, r * 0.69), (0.0035, r * 0.69), (0.0035, r * 0.50), (0.001, r * 0.50)], c, axis, 32), accent, how, piece, bevel=0)
    put(turned([(0.006, r * 0.26), (0.012, r * 0.24), (0.012, r * 0.12), (0.009, r * 0.10)], c, axis, 6), BRASS, how, piece, bevel=0)
    for i in range(6):
        a = i * math.tau / 6
        u, v = frame(axis)[:2]
        put(turned([(0.006, 0.0032), (0.0085, 0.0028)], c + (V(u) * math.cos(a) + V(v) * math.sin(a)) * r * 0.82, axis, 8), METAL, how, piece, bevel=0)

def on_top(piece, where, x, y):
    """The place on what is built so far below a sign, and the way it lies there."""
    slot, _, kind = piece.partition(':')
    tris = [t[0] for t in out[slot + ('L' if slot in PAIRS else '') + (':' + kind if kind else '')]]
    n = x.cross(y).normalized()
    tree = BVHTree.FromPolygons([p for t in tris for p in t], [(i * 3, i * 3 + 1, i * 3 + 2) for i in range(len(tris))])
    hit, m, _, _ = tree.ray_cast(where + n * 0.03, -n, 0.08)
    if hit is None: raise SystemExit('a sign on %s hangs in the air' % piece)
    if m.dot(n) < 0: m = -m
    x = (x - m * m.dot(x)).normalized()
    return hit, x, m.cross(x)

def mark(fr, where, x, y, size, how, piece, kind='box', mat=REDMARK):
    """Small printed signs: 'box', 'bar', 'warn'. x, y: the way they read and their up, in the frame."""
    w, h = {'box': (1, 0.6), 'bar': (3.2, 0.25), 'warn': (1, 1)}[kind]
    if kind == 'warn':
        tri = lambda s, z: [V((s * math.sin(a), s * math.cos(a) - 0.15 * size, z)) for a in (0, math.tau / 3, 2 * math.tau / 3)]
        bm = loft([tri(size * 0.6, 0), tri(size * 0.6, 0.0006)])
    else: bm = box((-w * size / 2, -h * size / 2, 0), (w * size / 2, h * size / 2, 0.0006))
    put(placed(bm, *on_top(piece, fr(*where), fr.way(*x), fr.way(*y))), mat, how, piece, bevel=0)
def words(t, size, fr, where, x, y, how, piece, mat=MARK):
    """On both sides of the body, readable on both."""
    slot, _, kind = piece.partition(':')
    o, x, y = on_top(piece, fr(*where), fr.way(*x), fr.way(*y))
    for s, side, bone in ((1, 'L', how), (-1, 'R', swapped(how))):
        f = lambda v: V((v.x * s, v.y, v.z))
        q = out.setdefault(slot + side + (':' + kind if kind else ''), [])
        add(placed(text(t, size, Matrix.Identity(4), 0.0007), f(o), f(x) * s, f(y)), mat, slot + side + (':' + kind if kind else ''), rigid(bone), 0, 2, False, 40, None)

closes = lambda a, b, c: ((a - b).normalized() + (c - b).normalized()).normalized()   # the inner side of a bend
SH, EL, WR = at('upperarm_l'), at('lowerarm_l'), at('hand_l')
HI, KN, AN, BA = at('thigh_l'), at('calf_l'), at('foot_l'), at('ball_l')
UA, FA = Frame(SH, SH - EL, closes(SH, EL, WR)), Frame(EL, EL - WR, closes(SH, EL, WR))
TH, SN = Frame(HI, HI - KN, (0, 0, 1)), Frame(KN, KN - AN, (0, 0, 1))
CH, PE, HD = rigid('spine_03'), rigid('pelvis'), rigid('head')
T, C, U, A, CL = rigid('thigh_l'), rigid('calf_l'), rigid('upperarm_l'), rigid('lowerarm_l'), rigid('clavicle_l')
Z = Frame((0, 0, 0), (0, 1, 0), (0, 0, 1))
long_thigh, long_shin, long_upper, long_fore = (HI - KN).length, (KN - AN).length, (SH - EL).length, (EL - WR).length

# ---- thigh: a composite shell with a window to what works inside, a block that comes off, a knee in a fork

rows = [(-0.030, 0.060, 0.070, 0.004, 0.000), (-0.055, 0.078, 0.086, 0.004, 0.002), (-0.130, 0.084, 0.092, 0.004, 0.005), (-0.230, 0.079, 0.087, 0.002, 0.008), (-0.320, 0.064, 0.074, 0.001, 0.007), (-0.372, 0.056, 0.062, 0, 0.004)]
body_ = shell(TH, rows, 14, 0.72)
holes = [TH.put(hull([(x, y, z) for x in (0.040, 0.14) for y, z in ((-0.075, -0.048), (-0.075, 0.022), (-0.090, 0.034), (-0.185, 0.034), (-0.200, 0.018), (-0.200, -0.020), (-0.165, -0.048))])),
         TH.put(hull([(x, y, z) for z in (0.050, 0.14) for x, y in ((-0.046, -0.070), (0.046, -0.070), (0.046, -0.190), (0.034, -0.205), (-0.034, -0.205), (-0.046, -0.190))])),
         TH.put(hull([(x, y, z) for z in (-0.14, -0.048) for x, y in ((-0.036, -0.150), (0.036, -0.150), (0.030, -0.40), (-0.030, -0.40))])),
         TH.put(box((-0.042, -0.45, -0.1), (0.042, -0.335, 0.12)))]
put(cut(body_, holes), SHELL, T, 'Thigh', bevel=0.004, smooth=30)
put(shell(TH, [(0.0, 0.040, 0.040, 0, 0), (-0.06, 0.052, 0.058, 0, 0), (-0.22, 0.050, 0.052, 0, 0), (-0.36, 0.034, 0.036, 0, 0)], 12), DARK, T, 'Thigh', smooth=30)
put(turned([(0, 0.062), (0.010, 0.072), (0.026, 0.074), (0.032, 0.066)], TH(0.004, -0.014, 0.0), -TH.y, 28), GREY, T, 'Thigh', bevel=0, smooth=30)
# In the window: a pump, and pipes to the knee.
put(rod(TH(0.056, -0.088, -0.010), TH(0.056, -0.185, -0.010), 0.021, 18), METAL, T, 'Thigh', bevel=0.003)
for y in (-0.105, -0.135, -0.165): put(turned([(0, 0.0225), (0.005, 0.0225)], TH(0.056, y, -0.010), TH.y, 18), RED if y == -0.135 else DARK, T, 'Thigh', bevel=0)
for z in (0.018, 0.026): hose([TH(0.058, -0.080, z), TH(0.060, -0.140, z), TH(0.056, -0.195, z)], 0.0036, T, 'Thigh', True, METAL)
# The block: red, with a dark lid and a light corner.
put(TH.put(hull([(x * k, y, z) for z, k in ((0.060, 1), (0.112, 0.95), (0.119, 0.84)) for x, y in ((-0.042, -0.074), (0.042, -0.074), (0.042, -0.186), (0.032, -0.201), (-0.032, -0.201), (-0.042, -0.186))])), RED, T, 'Thigh', bevel=0.004, steps=3, smooth=30)
put(TH.put(hull([(x, y, z) for z in (0.058, 0.121) for x, y in ((-0.043, -0.064), (0.043, -0.064), (0.043, -0.086), (0.016, -0.086), (0.010, -0.098), (-0.010, -0.098), (-0.016, -0.086), (-0.043, -0.086))])), GREY, T, 'Thigh', bevel=0.003)
put(TH.put(hull([(x, y, z) for z in (0.100, 0.1205) for x, y in ((-0.032, -0.200), (-0.030, -0.165), (-0.010, -0.165), (0.002, -0.200))])), SHELL, T, 'Thigh', bevel=0.002)
put(TH.put(box((0.012, -0.186, 0.110), (0.030, -0.177, 0.1205))), DARK, T, 'Thigh', bevel=0.002)
words('M-04', 0.013, TH, (-0.006, -0.125, 0.1193), (1, 0, 0), (0, 1, 0), 'thigh_l', 'Thigh', SHELL)
# Fork and hub of the knee.
for s in (-1, 1):
    put(TH.put(hull([(s * x, y, z) for x in (0.040, 0.056) for y, z in ((-0.33, -0.034), (-0.33, 0.044), (-0.40, 0.040), (-0.40, -0.034))] + [(s * x, -long_thigh + 0.036 * math.sin(a), 0.036 * math.cos(a)) for x in (0.042, 0.055) for a in (i * math.tau / 14 for i in range(14))])), SHELL, T, 'Thigh', bevel=0.003, smooth=30)
    hub(KN + TH.x * s * 0.056, TH.x * s, 0.033, 0.016, T, 'Thigh')
put(TH.put(prism([(-0.215, 0.088), (-0.222, 0.0955), (-0.318, 0.0835), (-0.310, 0.074)], 'x', -0.018, 0.018)), GREY, T, 'Thigh', bevel=0.003)
mark(TH, (0.0845, -0.245, 0.012), (0, 0, -1), (0, 1, 0), 0.009, T, 'Thigh')
mark(TH, (0.0820, -0.262, 0.012), (0, 0, -1), (0, 1, 0), 0.009, T, 'Thigh', 'bar')
mark(TH, (0.0568, -0.375, 0.026), (0, 0, -1), (0, 1, 0), 0.012, T, 'Thigh', 'warn')
words('YD-01', 0.016, TH, (0.0845, -0.225, 0.034), (0, 0, -1), (0, 1, 0), 'thigh_l', 'Thigh')
# Behind: the two bundles that bend the knee. They belong to the thigh and reach over to the shin.
for x in (-0.017, 0.017): muscle(link('thigh_l', TH(x, -0.125, -0.066), 'calf_l', SN(x * 1.1, -0.062, -0.052)), 0.024, 7, 'Thigh', side=TH.x)
muscle(link('pelvis', (0.088, 1.000, -0.085), 'thigh_l', TH(0.004, -0.105, -0.080)), 0.042, 10, 'Pelvis', flat=0.65, ends=0.5)

# ---- shin: muscle in a red frame, a strut with a piston behind it

def knee(piece):
    put(turned([(-0.039, 0.030), (0.039, 0.030)], KN, SN.x, 24), DARK, C, piece, bevel=0.003)
    put(SN.put(hull([(x, y, z) for x in (-0.036, 0.036) for y, z in ((0.018, 0.030), (0.030, 0.052), (-0.010, 0.066), (-0.060, 0.058), (-0.072, 0.036), (-0.03, 0.02))] + [(x, -0.010, 0.074) for x in (-0.018, 0.018)])), SHELL, C, piece, bevel=0.005, steps=3, smooth=30)
    put(SN.put(box((-0.034, -0.075, -0.050), (0.034, -0.015, 0.030))), DARK, C, piece, bevel=0.006)
    for s in (-1, 1): put(SN.put(hull([(s * x, y, z) for x in (0.030, 0.041) for y, z in ((0.0, -0.028), (0.0, 0.024), (-0.085, 0.012), (-0.085, -0.045))])), RED, C, piece, bevel=0.003)
def ankle(piece):
    d = -SN.y
    put(turned([(-0.085, 0.036), (-0.080, 0.043), (-0.052, 0.044), (-0.046, 0.038)], AN, d, 10), RED, C, piece, bevel=0.002, smooth=30)
    put(turned([(-0.050, 0.030), (-0.026, 0.030), (-0.022, 0.025)], AN, d, 20), DARK, C, piece, bevel=0)
    put(SN.put(box((-0.011, -long_shin - 0.016, -0.018), (0.011, -long_shin + 0.034, 0.018))), RED, C, piece, bevel=0.005)
    put(SN.put(box((-0.010, -long_shin + 0.060, 0.036), (0.010, -long_shin + 0.070, 0.046))), DARK, C, piece, bevel=0.002)
def strut(piece):
    k = link('calf_l', SN(0, -0.190, -0.066), 'foot_l', AN + V((0, 0.012, -0.056)))
    put(SN.put(hull([(x, y, z) for x in (-0.024, 0.024) for y, z in ((-0.010, -0.040), (-0.020, -0.066), (-0.080, -0.088), (-0.150, -0.086), (-0.180, -0.070), (-0.170, -0.048), (-0.06, -0.035))])), GREY, C, piece, bevel=0.006, steps=3, smooth=30)
    put(SN.put(box((-0.012, -0.120, -0.0905), (0.012, -0.095, -0.080))), DARK, C, piece, bevel=0.002)
    piston(k, 0.0125, piece)
    put(rod(SN(-0.028, -0.190, -0.066), SN(0.028, -0.190, -0.066), 0.008, 14), BRASS, C, piece, bevel=0.001)

for piece in ('Shin', 'Shin:guarded'):
    knee(piece), ankle(piece), strut(piece)
# The frame: two rails with a brace between them.
for s in (-1, 1):
    put(beam(SN(s * 0.030, -0.070, -0.034), SN(s * 0.026, -long_shin + 0.075, -0.026), 0.016, 0.010, SN.x), RED, C, 'Shin', bevel=0.003)
    put(beam(SN(s * 0.030, -0.150, -0.030), SN(s * 0.020, -0.185, -0.066), 0.012, 0.008, SN.x), RED, C, 'Shin', bevel=0.002)
    put(beam(SN(s * 0.029, -0.215, -0.030), SN(s * 0.020, -0.192, -0.066), 0.012, 0.008, SN.x), RED, C, 'Shin', bevel=0.002)
    put(turned([(0, 0.0075), (0.004, 0.0075), (0.005, 0.004)], SN(s * 0.031, -0.300, -0.029), SN.x * s, 14), BRASS, C, 'Shin', bevel=0)
muscle(link('calf_l', SN(0, -0.062, 0.006), 'foot_l', AN + SN.y * 0.066 + SN.z * 0.008), 0.056, 13, 'Shin', side=SN.x, ends=0.55, fat=0.40, cap=GREY, flat=0.95)
# Another shin: a closed shell, for rough ground.
put(cut(shell(SN, [(-0.062, 0.046, 0.046, 0, 0.010), (-0.100, 0.056, 0.058, 0.002, 0.008), (-0.180, 0.058, 0.060, 0.002, 0.004), (-0.300, 0.046, 0.048, 0, 0.002), (-0.375, 0.039, 0.040, 0, 0)], 10, 0.7),
        [SN.put(hull([(x, y, z) for x in (0.030, 0.1) for y, z in ((-0.130, -0.020), (-0.130, 0.020), (-0.250, 0.016), (-0.275, -0.002), (-0.250, -0.020))])), SN.put(box((-0.028, -0.5, -0.12), (0.028, -0.15, -0.040)))]), SHELL, C, 'Shin:guarded', bevel=0.004, smooth=30)
put(shell(SN, [(-0.06, 0.036, 0.036, 0, 0), (-0.20, 0.044, 0.040, 0, 0), (-0.40, 0.028, 0.028, 0, 0)], 12), DARK, C, 'Shin:guarded')
put(SN.put(prism([(-0.095, 0.066), (-0.110, 0.074), (-0.290, 0.056), (-0.300, 0.046)], 'x', -0.015, 0.015)), RED, C, 'Shin:guarded', bevel=0.003)

# ---- foot: an ankle in a fork, a sole in two halves

F_, B_ = rigid('foot_l'), rigid('ball_l')
X = AN.x
for s in (-1, 1):
    put(hull([(X + s * x, y, z) for x in (0.016, 0.028) for y, z in ((0.040, -0.040), (0.040, 0.045), (0.060, 0.030), (0.060, -0.030))] + [(X + s * x, AN.y + 0.022 * math.sin(a), AN.z + 0.022 * math.cos(a)) for x in (0.016, 0.028) for a in (i * math.tau / 12 for i in range(12))]), DARK, F_, 'Foot', bevel=0.003, smooth=30)
    hub((X + s * 0.028, AN.y, AN.z), (s, 0, 0), 0.018, 0.010, F_, 'Foot', accent=RED)
put(rod((X - 0.030, AN.y, AN.z), (X + 0.030, AN.y, AN.z), 0.009, 14), BRASS, F_, 'Foot', bevel=0.001)
def sole(z0, z1, w0, w1, low=0.001, high=0.018):
    return hull([(X + s * w * k, y, z) for s in (-1, 1) for (w, z) in ((w0, z0), (w1, z1)) for y, k in ((low, 0.92), (low + 0.008, 1), (high, 1))])
put(sole(-0.066, 0.034, 0.034, 0.041), RUBBER, F_, 'Foot', bevel=0.004)
put(sole(0.040, 0.128, 0.041, 0.047), RUBBER, F_, 'Foot', bevel=0.004)
put(sole(0.134, 0.215, 0.047, 0.034), RUBBER, B_, 'Foot', bevel=0.005)
for z in (-0.050, -0.026, -0.002, 0.056, 0.080, 0.104): put(box((X - 0.036, -0.004, z), (X + 0.036, 0.006, z + 0.012)), RUBBER, F_, 'Foot', bevel=0.002)
for z in (0.146, 0.168, 0.190): put(box((X - 0.032, -0.004, z), (X + 0.032, 0.006, z + 0.012)), RUBBER, B_, 'Foot', bevel=0.002)
put(hull([(X + s * w, y, z) for s in (-1, 1) for w, y, z in ((0.036, 0.014, -0.064), (0.030, 0.050, -0.066), (0.034, 0.046, -0.028), (0.039, 0.014, -0.020))]), GREY, F_, 'Foot', bevel=0.005, steps=3, smooth=30)
put(hull([(X + s * w, y, z) for s in (-1, 1) for w, y, z in ((0.040, 0.014, 0.018), (0.028, 0.072, 0.034), (0.030, 0.066, 0.062), (0.036, 0.042, 0.128), (0.046, 0.014, 0.128), (0.016, 0.078, 0.036), (0.016, 0.070, 0.066))]), SHELL, F_, 'Foot', bevel=0.005, steps=3, smooth=30)
put(hull([(X + s * w, y, z) for s in (-1, 1) for w, y, z in ((0.046, 0.014, 0.137), (0.036, 0.040, 0.137), (0.032, 0.033, 0.180), (0.034, 0.014, 0.213), (0.026, 0.024, 0.205))]), GREY, B_, 'Foot', bevel=0.005, steps=3, smooth=30)
put(box((X - 0.034, 0.020, 0.126), (X + 0.034, 0.036, 0.140)), DARK, F_, 'Foot', bevel=0.004)
put(hull([(X + s * w, y, z) for s in (-1, 1) for w, y, z in ((0.012, 0.079, 0.036), (0.012, 0.072, 0.066), (0.012, 0.046, 0.126), (0.012, 0.040, 0.120), (0.012, 0.06, 0.036))]), RED, F_, 'Foot', bevel=0.002)

# ---- pelvis: a dark bowl with a hub for each leg and one for the spine

put(cut(hull([(0.060, 0.878, 0.030), (0.050, 0.880, -0.050), (0.075, 0.920, 0.082), (0.070, 0.915, -0.098), (0.150, 1.000, 0.070), (0.150, 1.000, -0.085), (0.135, 1.035, 0.080), (0.130, 1.035, -0.092), (0.060, 1.040, 0.100), (0.055, 1.040, -0.105)], True),
        [turned([(-0.2, 0.074), (0.2, 0.074)], HI + V((0.02, -0.045, 0)), (0.35, -1, 0), 24), turned([(-0.2, 0.074), (0.2, 0.074)], V((-HI.x - 0.02, HI.y - 0.045, HI.z)), (-0.35, -1, 0), 24)]), DARK, PE, 'Pelvis', mirror=False, bevel=0.005, steps=3, smooth=30)
put(turned([(i * 0.010, (0.050, 0.060, 0.063, 0.060, 0.050)[i]) for i in range(5)], HI + V((-0.020, 0.018, 0)), (0.2, -1, 0), 24), RUBBER, PE, 'Pelvis', bevel=0, smooth=60)
put(hull([(x, y, z) for x, y, z in ((0.135, 1.030, -0.045), (0.135, 1.030, 0.045), (0.172, 1.010, -0.040), (0.172, 1.010, 0.040), (0.178, 0.960, -0.036), (0.178, 0.960, 0.036), (0.168, 0.925, -0.018), (0.168, 0.925, 0.018), (0.140, 0.960, -0.04), (0.140, 0.960, 0.04))]), SHELL, PE, 'Pelvis', bevel=0.005, steps=3, smooth=30)
hub((0.178, 0.972, 0.0), (1, 0.06, 0), 0.030, 0.010, PE, 'Pelvis')
put(hull([(0.030, 1.040, 0.102), (0.052, 1.015, 0.104), (0.034, 0.920, 0.100), (0.016, 0.890, 0.076), (0.030, 1.040, 0.085), (0.052, 1.015, 0.085), (0.034, 0.920, 0.080), (0.016, 0.890, 0.06)], True), SHELL, PE, 'Pelvis', mirror=False, bevel=0.004, steps=3, smooth=30)
put(box((-0.014, 0.985, 0.098), (0.014, 1.018, 0.110)), RED, PE, 'Pelvis', mirror=False, bevel=0.003)
put(hull([(0.036, 1.050, -0.112), (0.046, 1.000, -0.116), (0.020, 0.925, -0.108), (0.036, 1.050, -0.095), (0.046, 1.000, -0.095), (0.020, 0.925, -0.090)], True), GREY, PE, 'Pelvis', mirror=False, bevel=0.004, steps=3, smooth=30)
hub((0, 1.000, -0.122), (0, 0, -1), 0.030, 0.010, PE, 'Pelvis')
put(box((0.100, 1.004, 0.074), (0.122, 1.022, 0.098)), GREY, PE, 'Pelvis', bevel=0.003)

# ---- waist: a rubber core, muscle round it, the spine behind

def spine(p):
    w, left = {}, 1.0
    for a, b, lo, hi in (('pelvis', 'spine_01', 1.00, 1.09), ('spine_01', 'spine_02', 1.08, 1.17), ('spine_02', 'spine_03', 1.14, 1.25)):
        on = smoothstep(lo, hi, p.y)
        w[a] = w.get(a, 0) + left * (1 - on)
        left *= on
    w['spine_03'] = w.get('spine_03', 0) + left
    return w
W = skin(spine)
rows = []
for i in range(41):
    y = 1.015 + 0.225 * i / 40
    k = 1 + 0.030 * math.cos(i * math.pi / 2)
    rows.append((y, 0.100 * k, 0.074 * k, 0, -0.004))
one(loft([ring(r, 40, 0.85) for r in rows]), RUBBER, W, 'Waist', bevel=0, smooth=60)
muscle(link('pelvis', (0.034, 1.030, 0.078), 'spine_03', (0.038, 1.236, 0.092)), 0.029, 8, 'Waist', flat=0.62, ends=0.62)
muscle(link('pelvis', (0.092, 1.030, 0.060), 'spine_03', (0.088, 1.240, 0.076)), 0.031, 8, 'Waist', flat=0.7, ends=0.55, side=(0.8, 0, -0.6))
muscle(link('pelvis', (0.122, 1.030, 0.000), 'spine_03', (0.130, 1.245, 0.010)), 0.031, 8, 'Waist', flat=0.7, ends=0.5, side=(0, 0, 1))
muscle(link('pelvis', (0.080, 1.030, -0.070), 'spine_03', (0.082, 1.240, -0.076)), 0.034, 9, 'Waist', flat=0.7, ends=0.5)
n = 15                                                                            # vertebrae
for i in range(n):
    y = 1.052 + (1.512 - 1.052) * i / (n - 1)
    z = -0.092 - 0.018 * math.sin(max(0, (y - 1.15) / 0.36) * math.pi) + 0.06 * smoothstep(1.42, 1.53, y)
    c = V((0, y, z))
    how = skin(lambda p, c=c: spine(c))
    one(hull([(s * x, c.y + dy, c.z + dz) for s in (-1, 1) for x, dy, dz in ((0.024, 0.011, 0.016), (0.024, -0.011, 0.016), (0.019, 0.012, -0.012), (0.019, -0.010, -0.014), (0.007, 0.006, -0.026), (0.007, -0.014, -0.030))]), GREY if i % 2 else DARK, how, 'Waist', bevel=0.002, smooth=30)
    put(hull([(x, c.y + dy, c.z + dz) for x, dy, dz in ((0.020, 0.007, 0.010), (0.020, -0.007, 0.010), (0.042, 0.004, 0.012), (0.042, -0.006, 0.012), (0.020, 0.007, -0.004), (0.020, -0.007, -0.004), (0.040, -0.001, 0.0))]), DARK, how, 'Waist', bevel=0.0015)
    one(box((-0.004, c.y - 0.010, c.z - 0.0315), (0.004, c.y + 0.001, c.z - 0.024)), RED, how, 'Waist', bevel=0.001)

# ---- torso: dark ribs, white plates on them, what keeps it going in the middle

one(cut(hull([(0.085, 1.215, 0.072), (0.085, 1.215, -0.070), (0.128, 1.260, 0.074), (0.128, 1.260, -0.072), (0.146, 1.360, 0.070), (0.146, 1.360, -0.080), (0.126, 1.450, 0.052), (0.128, 1.450, -0.072), (0.060, 1.500, 0.052), (0.060, 1.500, -0.058), (0.050, 1.360, 0.104), (0.045, 1.240, 0.092), (0.050, 1.420, 0.078), (0.050, 1.36, -0.104)], True),
        [box((-0.030, 1.225, 0.088), (0.030, 1.425, 0.2))]), DARK, CH, 'Torso', bevel=0.006, steps=3, smooth=30)
# Breast plates, sloped like a ship's bow, and smaller ones below them.
put(hull([(0.034, 1.425, 0.098), (0.034, 1.318, 0.128), (0.044, 1.300, 0.126), (0.120, 1.315, 0.108), (0.158, 1.345, 0.072), (0.150, 1.425, 0.062), (0.112, 1.462, 0.058), (0.050, 1.462, 0.068),
          (0.034, 1.425, 0.080), (0.034, 1.318, 0.100), (0.120, 1.315, 0.07), (0.150, 1.345, 0.05)]), SHELL, CH, 'Torso', bevel=0.006, steps=3, smooth=28)
put(hull([(0.036, 1.290, 0.120), (0.040, 1.236, 0.104), (0.092, 1.240, 0.092), (0.118, 1.268, 0.088), (0.122, 1.302, 0.098), (0.046, 1.288, 0.122), (0.036, 1.290, 0.09), (0.040, 1.236, 0.08), (0.118, 1.268, 0.065), (0.12, 1.300, 0.07)]), GREY, CH, 'Torso', bevel=0.004, steps=3, smooth=28)
put(hull([(0.150, 1.330, 0.052), (0.150, 1.330, -0.052), (0.164, 1.350, 0.036), (0.164, 1.350, -0.036), (0.134, 1.250, 0.044), (0.134, 1.250, -0.044), (0.140, 1.262, 0.030), (0.140, 1.262, -0.030), (0.12, 1.26, 0), (0.14, 1.34, 0)]), SHELL, CH, 'Torso', bevel=0.005, steps=3, smooth=28)
for y in (1.275, 1.295, 1.315): put(hull([(0.150 + (y - 1.295) * 0.25, y + s * 0.003, z) for s in (-1, 1) for z in (-0.024, 0.024)] + [(0.135, y, 0)]), DARK, CH, 'Torso', bevel=0)
for x, z in ((0.072, 1), (0.104, 1)): put(hull([(x + s * 0.010, y, zz) for s in (-1, 1) for y, zz in ((1.350, 0.10), (1.356, 0.10))] + [(x + s * 0.010, y, 0.1235 - (x - 0.034) * 0.21) for s in (-1, 1) for y in (1.350, 1.356)]), DARK, CH, 'Torso', bevel=0)
# Back plates either side of the spine.
put(hull([(0.046, 1.450, -0.078), (0.046, 1.270, -0.092), (0.060, 1.245, -0.086), (0.120, 1.270, -0.080), (0.150, 1.340, -0.084), (0.140, 1.430, -0.078), (0.100, 1.465, -0.070),
          (0.050, 1.360, -0.116), (0.110, 1.360, -0.106), (0.046, 1.450, -0.06), (0.06, 1.245, -0.06), (0.14, 1.34, -0.05)]), SHELL, CH, 'Torso', bevel=0.006, steps=3, smooth=28)
# In the gap: two gauges, a lamp, a row of switches.
one(box((-0.029, 1.232, 0.080), (0.029, 1.418, 0.094)), RUBBER, CH, 'Torso', bevel=0.002)
for y, r, way in ((1.385, 0.0200, 0.9), (1.335, 0.0150, 2.3)):
    c = V((0, y, 0.095))
    one(turned([(0, r), (0.012, r), (0.012, r * 0.86), (0.005, r * 0.84)], c, (0, 0, 1), 28), BRASS, CH, 'Torso', bevel=0)
    one(turned([(0.004, r * 0.85), (0.0055, r * 0.85)], c, (0, 0, 1), 24), SHELL, CH, 'Torso', bevel=0)
    for k in range(9):
        a = math.radians(220 - k * 32)
        o = V((math.cos(a), math.sin(a), 0))
        one(placed(box((-0.0006, -0.0022, 0), (0.0006, 0.0022, 0.0004)), c + o * r * 0.68 + V((0, 0, 0.0060)), (o.y, -o.x, 0), o), MARK, CH, 'Torso', bevel=0)
    o = V((math.cos(way), math.sin(way), 0))
    one(placed(box((-0.0008, -0.003, 0), (0.0008, r * 0.70, 0.0006)), c + V((0, 0, 0.0066)), (o.y, -o.x, 0), o), REDMARK, CH, 'Torso', bevel=0)
one(box((-0.017, 1.288, 0.092), (0.017, 1.306, 0.101)), GLOW, CH, 'Torso', bevel=0.002)
for i in range(3): one(box((-0.018 + i * 0.013, 1.256, 0.092), (-0.009 + i * 0.013, 1.272, 0.104)), RED if i == 2 else METAL, CH, 'Torso', bevel=0.002)
o, x, y = on_top('Torso', V((0.094, 1.392, 0.12)), V((1, 0, -0.3)), V((0, 1, 0)))
one(placed(text('YD-01', 0.017, Matrix.Identity(4), 0.0007), o, x, y), MARK, CH, 'Torso', bevel=0)
# The ring the neck comes out of.
one(turned([(-0.012, 0.074), (-0.008, 0.084), (0.006, 0.086), (0.012, 0.080), (0.016, 0.070), (0.016, 0.058), (-0.012, 0.058)], (0, 1.500, 0.008), (0, 1, 0.12), 40, closed=True), GREY, CH, 'Torso', bevel=0, smooth=30)
one(turned([(0.0062, 0.0866), (0.0015, 0.0866)], (0, 1.500, 0.008), (0, 1, 0.12), 40), RED, CH, 'Torso', bevel=0)
# Collar bones: they carry the shoulder hub.
put(hull([(0.066, 1.470, 0.030), (0.066, 1.470, -0.030), (0.070, 1.498, 0.018), (0.070, 1.498, -0.022), (0.168, 1.486, 0.026), (0.168, 1.486, -0.016), (0.172, 1.440, 0.034), (0.172, 1.440, -0.020), (0.12, 1.43, 0)]), GREY, CL, 'Torso', bevel=0.005, steps=3, smooth=30)
put(rod((0.085, 1.500, 0.020), (0.160, 1.491, 0.020), 0.005, 10), METAL, CL, 'Torso', bevel=0)
muscle(link('spine_03', (0.105, 1.395, 0.070), 'upperarm_l', UA(-0.008, -0.052, 0.026)), 0.026, 8, 'Torso', flat=0.7, ends=0.5)
muscle(link('spine_03', (0.112, 1.370, -0.070), 'upperarm_l', UA(-0.008, -0.058, -0.026)), 0.028, 8, 'Torso', flat=0.7, ends=0.5)

# ---- neck

neck = skin(lambda p: {'spine_03': 1 - smoothstep(1.50, 1.56, p.y), 'neck_01': smoothstep(1.50, 1.56, p.y) * (1 - smoothstep(1.57, 1.63, p.y)), 'head': smoothstep(1.50, 1.56, p.y) * smoothstep(1.57, 1.63, p.y)})
one(turned([(i * 0.0055, 0.056 + 0.004 * (i % 2)) for i in range(26)], (0, 1.495, 0.010), (0, 1, 0.16), 36), RUBBER, neck, 'Neck', bevel=0, smooth=80)
for x, z, X_, Z_ in ((0.040, 0.052, 0.048, 0.070), (0.062, 0.000, 0.060, 0.010), (0.038, -0.044, 0.040, -0.030)):
    muscle(link('spine_03', (x, 1.502, z), 'head', (X_, 1.625, Z_)), 0.018, 6, 'Neck', ends=0.6)

# ---- upper arm: a round shoulder, muscle that bends the elbow, a piston that stretches it

O = UA.x
put(turned([(-0.030, 0.036), (-0.022, 0.046), (0.010, 0.048), (0.016, 0.042)], SH, O, 28), DARK, U, 'UpperArm', bevel=0, smooth=30)
put(cut(UA.put(hull([(x, y, z) for x, y, z in ((0.020, 0.056, 0.036), (0.020, 0.056, -0.036), (0.050, 0.044, 0.030), (0.050, 0.044, -0.030), (0.062, 0.000, 0.046), (0.062, 0.000, -0.046), (0.020, 0.010, 0.060), (0.020, 0.010, -0.060), (0.054, -0.070, 0.036), (0.054, -0.070, -0.036), (0.030, -0.096, 0.026), (0.030, -0.096, -0.026), (0.016, -0.055, 0.050), (0.016, -0.055, -0.050))])),
        [turned([(0.030, 0.030), (0.2, 0.030)], SH, O, 24), UA.put(box((-0.05, -0.2, -0.034), (0.030, 0.034, 0.034)))]), SHELL, U, 'UpperArm', bevel=0.006, steps=3, smooth=28)
hub(SH + O * 0.052, O, 0.029, 0.030, U, 'UpperArm')
put(shell(UA, [(-0.030, 0.028, 0.030, 0, 0), (-0.120, 0.024, 0.026, 0, 0), (-0.225, 0.022, 0.022, 0, 0)], 12), DARK, U, 'UpperArm', smooth=30)
put(UA.put(hull([(x, y, z) for y, z0, z1, x in ((-0.100, -0.030, 0.022, 0.044), (-0.150, -0.034, 0.018, 0.047), (-0.215, -0.026, 0.012, 0.040)) for z in (z0, z1) for x in (x, x - 0.018)])), SHELL, U, 'UpperArm', bevel=0.004, steps=3, smooth=28)
put(UA.put(hull([(x, y, z) for y, z in ((-0.118, -0.020), (-0.118, 0.006), (-0.150, 0.004), (-0.142, -0.020)) for x in (0.030, 0.0495)])), RED, U, 'UpperArm', bevel=0.002)
words('CAUTION', 0.0095, UA, (0.0492, -0.182, -0.008), (0, 1, 0), (0, 0, 1), 'upperarm_l', 'UpperArm', REDMARK)
muscle(link('upperarm_l', UA(0, -0.048, 0.030), 'lowerarm_l', FA(0, -0.048, 0.024)), 0.030, 9, 'UpperArm', side=UA.x, ends=0.42, fat=0.5)
piston(link('upperarm_l', UA(0.0, -0.085, -0.040), 'lowerarm_l', FA(0.0, 0.016, -0.034)), 0.0105, 'UpperArm')
put(rod(UA(-0.014, -0.085, -0.040), UA(0.014, -0.085, -0.040), 0.007, 14), BRASS, U, 'UpperArm', bevel=0.001)
put(UA.put(box((-0.010, -0.100, -0.044), (0.010, -0.070, -0.010))), DARK, U, 'UpperArm', bevel=0.003)
for s in (-1, 1):
    put(UA.put(hull([(s * x, y, z) for x in (0.022, 0.033) for y, z in ((-0.200, -0.018), (-0.200, 0.018))] + [(s * x, -long_upper + 0.024 * math.sin(a), 0.024 * math.cos(a)) for x in (0.024, 0.033) for a in (i * math.tau / 12 for i in range(12))])), GREY, U, 'UpperArm', bevel=0.003, smooth=30)
    hub(EL + UA.x * s * 0.033, UA.x * s, 0.022, 0.010, U, 'UpperArm')

# ---- forearm

for piece in ('Forearm', 'Forearm:guarded'):
    put(turned([(-0.022, 0.021), (0.022, 0.021)], EL, FA.x, 24), DARK, A, piece, bevel=0.003)
    put(FA.put(hull([(x, y, z) for x in (-0.019, 0.019) for y, z in ((0.024, -0.040), (0.010, -0.044), (-0.050, -0.032), (-0.060, 0.0), (-0.030, 0.028), (-0.010, 0.014), (0.02, -0.024))])), DARK, A, piece, bevel=0.004, smooth=30)
    put(shell(FA, [(-0.040, 0.022, 0.022, 0, 0), (-0.140, 0.020, 0.020, 0, 0), (-0.235, 0.018, 0.018, 0, 0)], 12), DARK, A, piece, smooth=30)
    put(turned([(-0.052, 0.030), (-0.048, 0.034), (-0.030, 0.034), (-0.026, 0.030)], WR, -FA.y, 10), RED, A, piece, bevel=0.001, smooth=30)
    put(turned([(-0.028, 0.026), (-0.006, 0.026), (0.002, 0.020)], WR, -FA.y, 24), DARK, A, piece, bevel=0, smooth=30)
put(FA.put(hull([(x, y, z) for y, z0, z1, x in ((-0.030, -0.034, 0.016, 0.034), (-0.080, -0.044, 0.026, 0.044), (-0.150, -0.038, 0.022, 0.040), (-0.205, -0.026, 0.012, 0.031)) for z in (z0, z1) for x in (x, x - 0.016)])), SHELL, A, 'Forearm', bevel=0.005, steps=3, smooth=28)
put(FA.put(hull([(x, y, z) for y, z0, z1, x in ((-0.085, -0.016, 0.008, 0.0455), (-0.145, -0.014, 0.006, 0.0425)) for z in (z0, z1) for x in (x, x - 0.016)])), GREY, A, 'Forearm', bevel=0.002)
put(beam(FA(-0.022, -0.050, -0.020), FA(-0.022, -0.212, -0.012), 0.013, 0.009, FA.x), RED, A, 'Forearm', bevel=0.002)
muscle(link('lowerarm_l', FA(-0.008, -0.040, 0.016), 'hand_l', WR + FA.y * 0.044 + FA.z * 0.010), 0.030, 9, 'Forearm', side=FA.x, ends=0.5, fat=0.35, cap=GREY)
muscle(link('lowerarm_l', FA(-0.004, -0.045, -0.020), 'hand_l', WR + FA.y * 0.044 - FA.z * 0.012), 0.022, 8, 'Forearm', side=FA.x, ends=0.5, fat=0.35, cap=GREY)
words('GIMBAL', 0.009, FA, (0.0440, -0.172, -0.006), (0, 1, 0), (0, 0, 1), 'lowerarm_l', 'Forearm')
put(shell(FA, [(-0.034, 0.032, 0.034, 0, 0), (-0.070, 0.042, 0.044, 0.002, 0), (-0.150, 0.040, 0.041, 0.002, 0), (-0.212, 0.031, 0.032, 0, 0)], 10, 0.7), SHELL, A, 'Forearm:guarded', bevel=0.004, smooth=30)
put(FA.put(hull([(x, y, z) for y, x in ((-0.075, 0.0475), (-0.165, 0.0435)) for z in (-0.014, 0.014) for x in (x, x - 0.016)])), RED, A, 'Forearm:guarded', bevel=0.003)

# A wide shell for rough work, in mustard enamel: scarred, screwed together, its owner counts something on it.
IN = 'Forearm:enamel'
put(turned([(-0.022, 0.021), (0.022, 0.021)], EL, FA.x, 24), DARK, A, IN, bevel=0.003)
put(FA.put(hull([(x, y, z) for x in (-0.019, 0.019) for y, z in ((0.024, -0.040), (0.010, -0.044), (-0.050, -0.032), (-0.060, 0.0), (-0.030, 0.028), (-0.010, 0.014), (0.02, -0.024))])), DARK, A, IN, bevel=0.004, smooth=30)
put(cut(FA.put(hull([(x, y, z) for y, w, z0, z1 in ((-0.026, 0.030, -0.030, 0.026), (-0.058, 0.050, -0.052, 0.046), (-0.125, 0.052, -0.052, 0.048), (-0.212, 0.036, -0.034, 0.034)) for x, z in ((-w, z0 * 0.6), (-w, z1 * 0.6), (w, z0 * 0.6), (w, z1 * 0.6), (w * 0.62, z0), (-w * 0.62, z0), (w * 0.62, z1), (-w * 0.62, z1))])),
        [FA.put(box((0.046, -0.175, -0.010), (0.1, -0.095, 0.010))), turned([(0.0, 0.021), (0.06, 0.021)], FA(0.030, -0.066, 0), FA.x, 24)]), ENAMEL, A, IN, bevel=0.005, steps=3, smooth=28)
put(FA.put(box((0.034, -0.172, -0.008), (0.0475, -0.098, 0.008))), DARK, A, IN, bevel=0.002)
hub(FA(0.047, -0.066, 0), FA.x, 0.0195, 0.012, A, IN, mat=SHELL, accent=DARK)
for x, y, z in ((0.040, -0.100, 0.034), (0.034, -0.185, 0.026), (0.040, -0.100, -0.036), (0.034, -0.185, -0.028), (-0.040, -0.100, 0.034), (-0.034, -0.185, 0.026)):
    d = FA.way(x, 0, z * 1.25).normalized()
    tree = BVHTree.FromPolygons([p for t in out['ForearmL:enamel'] for p in t[0]], [(i * 3, i * 3 + 1, i * 3 + 2) for i in range(len(out['ForearmL:enamel']))])
    h = tree.ray_cast(FA(0, y, 0) + d * 0.12, -d)[0]
    put(turned([(-0.002, 0.0062), (0.0015, 0.0062), (0.003, 0.0045), (0.003, 0.0025), (0.0008, 0.002)], h, d, 14), METAL, A, IN, bevel=0)
for k in range(5):                                                    # tallies, scratched in
    o, x, y = on_top(IN, FA(0.030 - k * 0.0052 if k < 4 else 0.022, -0.140, 0.05), FA.way(1, 0.0, 0), FA.way(0.0, 1, 0))
    put(placed(box((-0.0005, -0.009, 0), (0.0005, 0.009, 0.0004)), o, x if k < 4 else x * 0.55 + y * 0.8, y if k < 4 else y * 0.55 - x * 0.8), MARK, A, IN, bevel=0)
put(turned([(-0.056, 0.032), (-0.050, 0.036), (-0.030, 0.036), (-0.026, 0.031)], WR, -FA.y, 24), SHELL, A, IN, bevel=0.001, smooth=30)
put(turned([(-0.028, 0.026), (-0.006, 0.026), (0.002, 0.020)], WR, -FA.y, 24), DARK, A, IN, bevel=0, smooth=30)

# ---- hands: a frame, a plate on its back, fingers of three links, half closed as round a stick

H = rigid('hand_l')
along_h = (at('middle_01_l') - WR).normalized()
across_h = at('index_01_l') - at('pinky_01_l')
across_h = (across_h - along_h * along_h.dot(across_h)).normalized()       # towards the index finger
back_h = across_h.cross(along_h)                                          # out of the back of the hand
if back_h.y < 0: back_h = -back_h
def palm(rows): return hull([WR + along_h * t + across_h * w + back_h * h for t, w0, w1, low, high in rows for w in (w0, w1) for h in (low, high)])
def finger(names, r, curl, end, HAND, PLATE, LINK):
    ps = [at(n + '_l') for n in names]
    ps.append(ps[-1] + (ps[-1] - ps[-2]).normalized() * end)
    thumb = names[0][0] == 't'
    axis = (across_h * 0.4 + back_h * 0.6 - along_h * 0.2).normalized() if thumb else across_h
    if (Matrix.Rotation(0.3, 3, axis) @ along_h).dot(back_h) > 0: axis = -axis       # closes towards the palm
    q = [ps[0]]
    for i, (a, b) in enumerate(zip(ps, ps[1:])): q.append(q[-1] + Matrix.Rotation(math.radians(curl * (i + 1)), 3, axis) @ (b - a))
    for i, (a, b) in enumerate(zip(q, q[1:])):
        d = (b - a).normalized()
        o = (back_h - d * d.dot(back_h)).normalized()
        s = o.cross(d)
        k = r * (1 - 0.08 * i)
        l = (b - a).length
        tip = i == 2
        put(hull([a + d * t + s * x * k * w + o * y * k * w for t, w in ((k * 0.5, 0.86), (l * 0.5, 0.96), (l - (0 if tip else k * 0.45), 0.55 if tip else 0.84)) for x, y in ((-1, 0.4), (1, 0.4), (0.6, 1), (-0.6, 1), (0.8, -0.9), (-0.8, -0.9))]), RUBBER if tip else LINK, H, HAND, bevel=0.0015, smooth=30)
        put(rod(a - s * k * 0.98, a + s * k * 0.98, k * 0.72, 12), METAL if i else DARK, H, HAND, bevel=0.001)
        if not tip: put(hull([a + d * t + s * x * k + o * y * k for t in (l * 0.28, l * 0.80) for x, y in ((-0.55, 0.8), (0.55, 0.8), (0.4, 1.18), (-0.4, 1.18))]), PLATE if i == 0 or LINK == ENAMEL else DARK, H, HAND, bevel=0.001)
for HAND, PLATE, SPOT, LINK in (('Hand', SHELL, RED, GREY), ('Hand:enamel', ENAMEL, DARK, ENAMEL)):
    put(palm([(-0.004, -0.020, 0.020, -0.014, 0.014), (0.030, -0.034, 0.034, -0.017, 0.015), (0.092, -0.042, 0.044, -0.013, 0.012), (0.104, -0.038, 0.040, -0.008, 0.009)]), DARK, H, HAND, bevel=0.005, steps=3, smooth=30)
    put(palm([(0.020, -0.022, 0.024, 0.010, 0.021), (0.050, -0.034, 0.036, 0.010, 0.022), (0.092, -0.034, 0.036, 0.008, 0.017)]), PLATE, H, HAND, bevel=0.004, steps=3, smooth=28)
    put(palm([(0.038, -0.010, 0.012, 0.015, 0.0235), (0.070, -0.010, 0.012, 0.014, 0.0215)]), SPOT, H, HAND, bevel=0.002)
    for n, r, curl, end in (('index', 0.0102, 21, 0.024), ('middle', 0.0105, 24, 0.026), ('ring', 0.0100, 26, 0.024), ('pinky', 0.0090, 28, 0.020)): finger([n + '_0%d' % i for i in (1, 2, 3)], r, curl, end, HAND, PLATE, LINK)
    finger(['thumb_01', 'thumb_02', 'thumb_03'], 0.0120, 12, 0.026, HAND, PLATE, LINK)

# ---- helmet: a faceted shell that runs back, a flat visor flush with it, machinery at the jaw that carries both

HE = dict(piece='Helmet', mirror=False)
front = lambda x, y, deep=0.0: (x, y, 0.164 + (y - 1.640) * 0.10 - deep)                # the plane of the face
face = [(0.052, 1.640), (0.100, 1.688), (0.112, 1.780), (0.094, 1.850)]
sides = [front(*p) for p in face] + [(0.086, 1.882, 0.120), (0.076, 1.898, 0.040), (0.060, 1.880, -0.080), (0.050, 1.836, -0.150), (0.052, 1.740, -0.168), (0.060, 1.668, -0.130),
         (0.118, 1.830, 0.080), (0.128, 1.800, -0.010), (0.112, 1.800, -0.100), (0.134, 1.725, 0.000), (0.126, 1.700, 0.090), (0.112, 1.700, -0.105), (0.112, 1.640, 0.010), (0.076, 1.625, 0.110), (0.090, 1.640, -0.080)]
def pane(k, z0, z1):
    ps = [(x - (0.011 if x > 0 else -0.011) * k, y + (0.010 if y < 1.7 else -0.010) * k) for x, y in face + [(-x, y) for x, y in reversed(face)]]
    return loft([[V(front(x, y, d)) for x, y in ps] for d in (z0, z1)])
put(cut(hull(sides, True), [pane(0.75, 0.040, -0.05)]), SHELL, HD, bevel=0.005, steps=3, smooth=24, **HE)
put(pane(0.78, 0.030, 0.0045), RUBBER, HD, bevel=0.001, **HE)
put(pane(1.25, 0.020, 0.0015), VISOR, HD, bevel=0.003, steps=3, smooth=20, **HE)
# A brow over the visor, running back along the shell as a ridge.
put(hull([(0.092, 1.862, 0.172), (0.080, 1.880, 0.168), (0.092, 1.850, 0.200), (0.078, 1.868, 0.206), (0.112, 1.840, 0.120), (0.092, 1.886, 0.110), (0.0, 1.884, 0.206), (0.0, 1.900, 0.120), (0.0, 1.868, 0.204)], True), SHELL, HD, bevel=0.004, steps=3, smooth=24, **HE)
put(hull([(0.020, 1.898, 0.110), (0.018, 1.906, 0.060), (0.016, 1.896, -0.070), (0.014, 1.846, -0.156), (0.016, 1.880, 0.1), (0.016, 1.870, -0.06), (0.012, 1.83, -0.13)], True), GREY, HD, bevel=0.003, smooth=24, **HE)
put(hull([(x, y, z) for x, y, z in ((0.030, 1.8745, 0.2035), (0.070, 1.8705, 0.2025), (0.066, 1.8620, 0.2055), (0.030, 1.8660, 0.2065), (0.030, 1.87, 0.19), (0.070, 1.867, 0.19))]), RED, HD, 'Helmet', True, bevel=0.001)
# Ears: thick drums set into the shell.
E_, ax = V((0.112, 1.700, -0.028)), V((1, 0.04, 0))
put(turned([(-0.03, 0.060), (0.012, 0.064), (0.020, 0.062), (0.022, 0.056), (0.040, 0.056), (0.046, 0.050), (0.046, 0.036), (0.038, 0.034), (0.038, 0.020), (0.044, 0.018)], E_, ax, 32), GREY, HD, 'Helmet', True, bevel=0, smooth=30)
put(turned([(0.0385, 0.0335), (0.0405, 0.0335), (0.0405, 0.0215), (0.0385, 0.0215)], E_, ax, 32), RED, HD, 'Helmet', True, bevel=0)
put(turned([(0.040, 0.014), (0.048, 0.013), (0.048, 0.006), (0.044, 0.005)], E_, ax, 6), BRASS, HD, 'Helmet', True, bevel=0)
for i in range(4):
    a = i * math.tau / 4 + 0.4
    put(placed(box((-0.009, -0.004, 0), (0.009, 0.004, 0.008)), E_ + V((0.026, 0.060 * math.sin(a), 0.060 * math.cos(a) * 0.93)), (0, math.cos(a), -math.sin(a)), (1, 0, 0)), DARK, HD, 'Helmet', True, bevel=0.0015)
# Arms from the ears forward to the jaw.
put(hull([(x, y, z) for x in (0.104, 0.132) for y, z in ((1.672, 0.000), (1.700, 0.030), (1.655, 0.030))] + [(x, y, z) for x in (0.082, 0.112) for y, z in ((1.652, 0.110), (1.616, 0.120), (1.612, 0.090))]), DARK, HD, 'Helmet', True, bevel=0.004, steps=3, smooth=30)
put(hull([(x, y, z) for x, y, z in ((0.134, 1.682, 0.034), (0.134, 1.662, 0.034), (0.118, 1.650, 0.104), (0.116, 1.628, 0.104), (0.10, 1.66, 0.04), (0.09, 1.64, 0.1))]), SHELL, HD, 'Helmet', True, bevel=0.003, steps=3, smooth=30)
# The jaw.
put(hull([(0.084, 1.646, 0.100), (0.060, 1.640, 0.160), (0.044, 1.648, 0.186), (0.080, 1.586, 0.060), (0.074, 1.578, 0.120), (0.046, 1.572, 0.172), (0.030, 1.590, 0.200), (0.030, 1.632, 0.204), (0.092, 1.620, 0.050), (0.07, 1.640, 0.03)], True), DARK, HD, bevel=0.005, steps=3, smooth=28, **HE)
put(hull([(0.016, 1.640, 0.200), (0.022, 1.600, 0.208), (0.014, 1.580, 0.196), (0.016, 1.638, 0.18), (0.022, 1.600, 0.18), (0.014, 1.582, 0.17)], True), GREY, HD, bevel=0.003, **HE)
for i in range(3): put(box((-0.012, 1.596 + i * 0.011, 0.200), (0.012, 1.601 + i * 0.011, 0.2105)), DARK, HD, bevel=0.001, **HE)
d = V((0.42, -0.10, 0.90)).normalized()
c = V((0.066, 1.602, 0.112))
put(turned([(0, 0.026), (0.030, 0.032), (0.034, 0.028), (0.082, 0.028), (0.086, 0.033), (0.104, 0.033), (0.108, 0.028), (0.108, 0.021), (0.100, 0.019)], c, d, 24), DARK, HD, 'Helmet', True, bevel=0, smooth=30, where=lambda m, n: (GREY if 0.035 < (m - c).dot(d) < 0.081 else DARK, HD))
put(turned([(0.0855, 0.0335), (0.0925, 0.0335)], c, d, 24), RED, HD, 'Helmet', True, bevel=0)
for i in range(4): put(turned([(0.040 + i * 0.011, 0.0288), (0.044 + i * 0.011, 0.0288)], c, d, 24), DARK, HD, 'Helmet', True, bevel=0)
hose([(0.092, 1.622, 0.070), (0.126, 1.610, 0.030), (0.122, 1.622, -0.060), (0.070, 1.650, -0.130)], 0.0085, HD, 'Helmet', True, round_=0.04)
put(hull([(0.044, 1.790, -0.160), (0.040, 1.700, -0.168), (0.036, 1.780, -0.182), (0.032, 1.710, -0.186)], True), DARK, HD, bevel=0.004, **HE)
for i in range(3): put(box((-0.026, 1.722 + i * 0.018, -0.1885), (0.026, 1.728 + i * 0.018, -0.175)), GREY, HD, bevel=0.001, **HE)
put(rod((-0.112, 1.770, -0.090), (-0.122, 1.935, -0.150), 0.0024, 8), DARK, HD, bevel=0, **HE)
put(rod((-0.111, 1.760, -0.086), (-0.115, 1.812, -0.105), 0.0055, 10), METAL, HD, bevel=0.001, **HE)

# ---- the pack

PK = dict(piece='Pack', mirror=False)
B = rigid('spine_03')
put(box((-0.150, 1.06, -0.150), (0.150, 1.47, -0.118)), DARK, B, bevel=0.012, **PK)
put(cushion((-0.152, 1.085, -0.295), (0.152, 1.420, -0.145), 0.016, 0.030, 0.004), CLOTH, B, bevel=0, smooth=60, **PK)
put(cushion((-0.160, 1.385, -0.305), (0.160, 1.480, -0.135), 0.012, 0.026, 0.003), CLOTH, B, bevel=0, smooth=60, **PK)   # its lid
put(box((-0.165, 1.030, -0.300), (0.165, 1.115, -0.125)), DARK, B, bevel=0.014, steps=3, **PK)
put(cushion((-0.095, 1.130, -0.345), (0.095, 1.350, -0.285), 0.006, 0.020, 0.003), CLOTH2, B, bevel=0, smooth=60, **PK)  # front pocket
put(turned([(0, 0.034), (0.003, 0.034), (0.003, 0.027), (0.001, 0.026), (0.001, 0.012), (0.004, 0.011)], (0.0, 1.20, -0.352), (0, 0, -1), 32), SHELL, B, bevel=0, **PK)
put(cushion((0.150, 1.120, -0.275), (0.215, 1.290, -0.155), 0.008, 0.018, 0.003), CLOTH, B, 'Pack', True, bevel=0, smooth=60)
put(cushion((0.150, 1.262, -0.280), (0.221, 1.312, -0.150), 0.004, 0.012, 0.002), CLOTH2, B, 'Pack', True, bevel=0, smooth=60)
buckle((0.223, 1.255, -0.215), (0, 0, -1), (0, 1, 0), B, 'Pack', 0.9)
for y in (1.505,):                                                                # a roll on top
    put(turned([(-0.135, 0.030), (-0.130, 0.038), (0.130, 0.038), (0.135, 0.030)], (0, y, -0.215), (1, 0, 0), 28), CLOTH2, B, bevel=0, smooth=50, **PK)
    for x in (-0.085, 0.085): put(turned([(-0.011, 0.0405), (0.011, 0.0405)], (x, y, -0.215), (1, 0, 0), 28), STRAP, B, bevel=0.001, **PK)
for x in (-0.085, 0.085):
    put(band([(x, 1.49, -0.262), (x, 1.485, -0.312), (x, 1.42, -0.326), (x, 1.36, -0.318), (x * 1.22, 1.30, -0.322), (x * 1.22, 1.115, -0.316)], 0.022, 0.004, lambda p: (0, 0.5 * smoothstep(1.45, 1.49, p.y), -1), 0.02, 0.012), STRAP, B, bevel=0.0008, **PK)
    buckle((x * 1.1, 1.335, -0.322), (-1, 0, 0), (0, 1, 0), B, 'Pack', 1.0, mirror=False)
put(band([(-0.172, 1.40, -0.20), (-0.168, 1.40, -0.308), (0.168, 1.40, -0.308), (0.172, 1.40, -0.20)], 0.024, 0.005, lambda p: (p.x * 0.3, 0, p.z + 0.2), 0.02, 0.015), STRAP, B, bevel=0.001, **PK)
clip((-0.130, 1.370, -0.330), (-1, 0, 0), (0, 1, 0), B, **PK)
clip((0.165, 1.36, -0.15), (0, 0, -1), (0, 1, 0), B, **PK)
put(box((-0.060, 1.338, -0.356), (-0.052, 1.352, -0.346)), RED, B, bevel=0.002, **PK)
put(band([(-0.080, 1.335, -0.350), (0.080, 1.335, -0.350)], 0.006, 0.003, lambda p: (0, 0, -1)), DARK, B, bevel=0, **PK)     # a zip
for x in (-0.07, 0.07):                                                           # bottles for air, in the base
    put(turned([(-0.12, 0.012), (-0.112, 0.030), (0.10, 0.034), (0.118, 0.022), (0.126, 0.012), (0.145, 0.012)], (x, 1.052, -0.200), (1 if x > 0 else -1, 0, 0), 24), SHELL, B, bevel=0, smooth=50, **PK)
    put(turned([(0, 0.016), (0.014, 0.016)], (x * 3.0, 1.052, -0.200), (1 if x > 0 else -1, 0, 0), 8), BRASS, B, bevel=0.002, **PK)
label('LIFE SUPPORT', 0.016, (0, 1.072, -0.3012), (-1, 0, 0), (0, 1, 0), B, 'Pack', SHELL)
label('YD-01', 0.030, (0, 1.300, -0.3545), (-1, 0, 0), (0, 1, 0), B, 'Pack')

# ---- what lives, and clothes

LIVING = pickle.load(open(os.path.join(HERE, 'person.bin'), 'rb'))
# A piece is now a list of blocks: places, normals, colours (as the eye sees them; 4th: wear or wetness), shares, material.
blocks = {}
for p, tris in out.items():
    if not tris: continue
    for mark in sorted({t[3] for t in tris}):
        for mat in sorted({t[2] for t in tris if t[3] == mark}):
            some = [t for t in tris if t[3] == mark and t[2] == mat]
            P, N = np.array([[tuple(q) for q in t[0]] for t in some]), np.array([[tuple(q) for q in t[1]] for t in some])
            known, w4, b4 = {}, np.zeros((len(some), 3, 4)), np.zeros((len(some), 3, 4), int)
            for i, t in enumerate(some):
                for j, q in enumerate(t[0]):
                    key = (round(q.x, 5), round(q.y, 5), round(q.z, 5))
                    if key not in known:
                        w = skins[mark % MIRROR](V((-q.x, q.y, q.z)) if mark >= MIRROR else q)
                        if mark >= MIRROR: w = {swapped(b): x for b, x in w.items()}
                        known[key] = sorted(((x, len(BONES) + b[0] * 3 + b[1] if isinstance(b, tuple) else BONES.index(b)) for b, x in w.items() if x > 0.002), reverse=True)[:4]
                    for k, (x, b) in enumerate(known[key]): w4[i, j, k], b4[i, j, k] = x, b
            blocks.setdefault(p, []).append(dict(P=P, N=N, C=np.ones((len(some), 3, 4)), w=w4, b=b4, mat=mat))
for q in LIVING['pieces']:
    b4 = np.argsort(-q['W'], axis=2)[..., :4]
    blocks.setdefault(q['name'], []).append(dict(P=q['P'], N=q['N'], C=q['C'], w=np.take_along_axis(q['W'], b4, 2), b=b4, mat=q['mat']))

# ---- what hides what: each garment has a bit, and each triangle knows which garments cover it. Those are left out when it is worn.

def far_along(P, a, b):
    d = np.array(at(b) - at(a))
    return (P - np.array(at(a))) @ d / d.dot(d)
def sleeve(s, end):                                            # covers the arm down to `end`: 1 is the elbow, 2 the wrist
    l = '_' + s.lower()
    def f(p, P):
        if p == 'UpperArm' + s: return far_along(P, 'upperarm' + l, 'lowerarm' + l) < end
        if p == 'Forearm' + s: return far_along(P, 'lowerarm' + l, 'hand' + l) < end - 1
        return False
    return f
def leg(s, end):
    l = '_' + s.lower()
    def f(p, P):
        if p == 'Thigh' + s: return far_along(P, 'thigh' + l, 'calf' + l) < end
        if p == 'Shin' + s: return far_along(P, 'calf' + l, 'foot' + l) < end - 1
        return False
    return f
def shirt(deep):                                               # all but what an open collar shows
    def f(p, P):
        open_ = (P[:, 1] > deep) & (np.hypot(P[:, 0], P[:, 2]) < 0.14) & (np.abs(P[:, 0]) < 0.085)
        if p in ('Torso', 'Waist', 'Pelvis'): return ~open_ & ((p != 'Pelvis') | (P[:, 1] > 1.05))
        if p == 'Head': return (P[:, 1] < 1.535) & (np.hypot(P[:, 0], P[:, 2]) > 0.078)
        return False
    return f
def helmet(p, P):
    if p == 'Hair': return True
    return P[:, 1] > 1.585 if p == 'Head' else False
def boot(s): return lambda p, P: P[:, 1] < 0.262 if p == 'Shin' + s else False
# The ring of a replaced torso holds only the neck.
COVERS = {'Helmet': helmet, 'Torso': lambda p, P: (P[:, 1] < 1.56) & (np.hypot(P[:, 0], P[:, 2]) > 0.070) if p == 'Head' else False, 'Top:work': shirt(1.37), 'Top:uniform': shirt(1.44), 'Trousers:work': lambda p, P: p == 'Pelvis' or (p == 'Waist') & (P[:, 1] < 1.05), 'Trousers:uniform': lambda p, P: p == 'Pelvis' or (p == 'Waist') & (P[:, 1] < 1.05)}
for s in 'LR':
    COVERS.update({'Sleeve%s:work' % s: sleeve(s, 1.90), 'Sleeve%s:uniform' % s: sleeve(s, 1.90), 'Sleeve%s:work rolled' % s: sleeve(s, 0.68),
                   'Leg%s:work' % s: leg(s, 2), 'Leg%s:uniform' % s: leg(s, 2), 'Leg%s:work cut' % s: leg(s, 0.79), 'Foot%s:boot' % s: boot(s), 'Foot%s:uniform boot' % s: boot(s)})
BITS = {g: i for i, g in enumerate(COVERS)}
assert all(g in blocks for g in COVERS) and len(BITS) <= 32
for p, bs in blocks.items():
    for b in bs:
        mid = b['P'].mean(1)
        b['hidden'] = np.zeros(len(mid), np.uint32)
        for g, f in COVERS.items():
            if g != p: b['hidden'] |= np.where(np.broadcast_to(f(p.partition(':')[0], mid), len(mid)), np.uint32(1 << BITS[g]), np.uint32(0))

# ---- light does not reach into corners: every piece is looked at in one set of clothes it is worn in

LEFT_RIGHT = lambda *names: [n.replace('*', s, 1) for n in names for s in 'LR']
PLAIN = ['Pelvis:human', 'Waist:human', 'Torso:human'] + LEFT_RIGHT('UpperArm*:human', 'Forearm*:human', 'Hand*:human', 'Thigh*:human', 'Shin*:human')
MACHINE = [p for p in ('Neck', 'Torso', 'Waist', 'Pelvis') + tuple(LEFT_RIGHT('UpperArm*', 'Forearm*', 'Hand*', 'Thigh*', 'Shin*', 'Foot*'))]
WORK = ['Top:work', 'Trousers:work'] + LEFT_RIGHT('Leg*:work', 'Foot*:boot')
SETS = [MACHINE + ['Helmet', 'Pack'],
        PLAIN + WORK + LEFT_RIGHT('Sleeve*:work rolled') + ['Head:Adisa', 'Hair:Adisa'],
        PLAIN + WORK + LEFT_RIGHT('Sleeve*:work') + ['Head:Maren', 'Hair:Maren'],
        PLAIN + ['Top:uniform', 'Trousers:uniform'] + LEFT_RIGHT('Sleeve*:uniform', 'Leg*:uniform', 'Foot*:uniform boot') + ['Head:Teodor', 'Hair:Teodor'],
        [p for p in MACHINE if p != 'Neck'] + ['Head:Maren', 'Hair:Maren', 'Top:work', 'Trousers:work'] + LEFT_RIGHT('Sleeve*:work rolled', 'Leg*:work cut', 'Foot*:boot') + ['Wrap:grower'],
        [p for p in MACHINE if p[:-1] not in ('Forearm', 'Hand', 'Shin')] + LEFT_RIGHT('Forearm*:enamel', 'Hand*:enamel', 'Shin*:guarded'),
        MACHINE[:-10] + LEFT_RIGHT('Forearm*:guarded', 'Hand*', 'Shin*'), PLAIN]

def open_to_light(tris, N, want, rays):
    """As `openness` in kit.py, for the points of some of the triangles."""
    flat = tris.reshape(-1, 3)
    tree = BVHTree.FromPolygons(flat.tolist(), np.arange(len(flat)).reshape(-1, 3).tolist())
    P, N = tris[want].reshape(-1, 3), N[want].reshape(-1, 3)
    key = np.concatenate([np.round(P / 0.002), np.round(N * 2)], 1).astype(np.int32)
    _, first, back_ = np.unique(key, axis=0, return_index=True, return_inverse=True)
    i = (np.arange(rays) + 0.5) / rays
    a = np.arange(rays) * 2.39996
    way = np.stack([np.sqrt(i) * np.cos(a), np.sqrt(i) * np.sin(a), np.sqrt(1 - i)], 1)
    got = np.ones(len(first))
    for k, f in enumerate(first):
        n = V(N[f])
        if n.length < 0.1: continue
        s, u, d = frame(n)
        o = V(P[f]) + d * 0.0035
        sum_ = 0
        for x, y, z in (way @ np.array([s, u, d])).tolist():
            hit = tree.ray_cast(o, (x, y, z), 2.5)
            sum_ += 1 if hit[0] is None else (hit[3] / 2.5) ** 0.7
        got[k] = sum_ / rays
    return got[back_.ravel()].reshape(-1, 3)

lit = set()
for set_ in SETS:
    worn = sum(1 << BITS[p] for p in set_ if p in BITS)
    these = [(p, b, (b['hidden'] & np.uint32(worn)) == 0) for p in set_ for b in blocks[p]]
    tris = np.concatenate([b['P'][on] for _, b, on in these])
    nrm = np.concatenate([b['N'][on] for _, b, on in these])
    n0 = 0
    fresh = [p for p in set_ if p not in lit]
    for p, b, on in these:
        n = int(on.sum())
        if p in fresh:
            b.setdefault('light', np.full((len(b['P']), 3), 0.45))
            fine = b['mat'] in (HAIR, EYE)
            if n: b['light'][on] = open_to_light(tris, nrm, slice(n0, n0 + n), 14 if fine else 32)
        n0 += n
    lit |= set(set_)
    print('light on', ', '.join(fresh) or '(nothing new)')
dark = [p for p in blocks if p not in lit]
if dark: raise SystemExit('in no set of clothes: ' + ', '.join(dark))

# ---- write: for each piece, what is hidden by the same garments goes together

PIECES = sorted(blocks, key=lambda p: (SLOTS.index(p.partition(':')[0]), {'human': 0, '': 1}.get(p.partition(':')[2], 2), p))
def packed(N):
    s = np.abs(N).sum(1, keepdims=True)
    n = N / np.maximum(s, 1e-9)
    xy = np.where(n[:, 2:] < 0, (1 - np.abs(n[:, [1, 0]])) * np.where(n[:, :2] >= 0, 1, -1), n[:, :2])
    q = np.round(np.clip(xy, -1, 1) * 32767).astype(np.int32) & 0xffff
    return (q[:, 0] | q[:, 1] << 16).astype(np.uint32)
CORNER = np.dtype([('p', '<f4', 3), ('n', '<u4'), ('look', '<u4'), ('b', 'u1', 4), ('w', 'u1', 4), ('c', 'u1', 4)])
heads, verts, index, n_verts, n_index = [], [], [], 0, 0
for piece in PIECES:
    v, hidden = [], []
    for b in blocks[piece]:
        n = len(b['P'])
        r = np.zeros(n * 3, CORNER)
        r['p'] = b['P'].reshape(-1, 3)
        r['n'] = packed(b['N'].reshape(-1, 3))
        arm = piece.startswith(('UpperArm', 'Forearm', 'Hand', 'Sleeve'))
        r['look'] = b['mat'] | (np.clip(b['light'], 0, 1).reshape(-1) * 255).astype(np.uint32) << 8 | int(arm) << 16
        w = b['w'].reshape(-1, 4)
        r['w'], r['b'] = np.round(w / np.maximum(w.sum(1, keepdims=True), 1e-9) * 255), b['b'].reshape(-1, 4) * (w > 0)
        r['c'] = np.round(np.clip(b['C'], 0, 1).reshape(-1, 4) * 255)
        v.append(r), hidden.append(b['hidden'])
    v, hidden = np.concatenate(v), np.concatenate(hidden)
    uniq, ix = np.unique(v.view(np.dtype((np.void, CORNER.itemsize))), return_inverse=True)
    ix = ix.reshape(-1, 3)
    good = (ix[:, 0] != ix[:, 1]) & (ix[:, 1] != ix[:, 2]) & (ix[:, 0] != ix[:, 2])
    verts.append(uniq.tobytes())
    for mask in np.unique(hidden[good]):
        t = ix[good & (hidden == mask)]
        heads.append((n_index, t.size, piece, int(mask)))
        index.append((t + n_verts).astype('<u4').tobytes())
        n_index += t.size
    n_verts += len(uniq)
    print('%-22s %7d triangles' % (piece, good.sum()))
# The resting skeleton: for each bone its place and turn, then where fingers point and the back of the left hand.
data = struct.pack('<8I', 0x59444F43, len(heads), len(links), n_verts, n_index, len(LIVING['tones']), 0, 0)
for a, b, p, mask in heads:
    slot, _, kind = p.partition(':')
    data += struct.pack('<3IIi20s', a, b, SLOTS.index(slot), mask, BITS.get(p, -1), (kind or 'open').encode())
for name, tone in LIVING['tones'].items(): data += struct.pack('<20s3f', name.encode(), *tone)
for b in BONES: data += struct.pack('<7f', *at(b), *(REST[b][1].x, REST[b][1].y, REST[b][1].z, REST[b][1].w))
data += struct.pack('<6f', *along_h, *back_h)
for a, p, b, q in links: data += struct.pack('<2i6f', BONES.index(a), BONES.index(b), *p, *q)
to = os.path.join(HERE, 'body.mesh')
base_mesh = os.environ.get('YD_BASE_MESH', to + '.base')
with open(base_mesh, 'wb') as f: f.write(data + b''.join(verts) + b''.join(index))
import wardrobe
wardrobe.finish(base_mesh, to)
if 'YD_BASE_MESH' not in os.environ: os.remove(base_mesh)
print('extended body.mesh from base with', n_verts, 'corners,', os.path.getsize(to) // 1024, 'kB')
