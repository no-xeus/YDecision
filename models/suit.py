# Builds the suit and writes models/suit.mesh:  blender -b --factory-startup -P models/suit.py
# It is built round a person of 1.80 m who stands with the arms half raised (models/skeleton.json): metres, y up, facing +z,
# the left side at +x. The recordings in models/moves.bin belong to the same skeleton.
import json, math, os, random, struct, sys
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
CLOTH, CLOTH2, SHELL, DARK, METAL, BRASS, ORANGE, RUBBER, VISOR, GLOW, MARK, REDMARK, STRAP = range(13)
PIECES = ['body', 'helmet', 'pack']      # the last two can be left away
out.update({p: [] for p in PIECES})
kit.longest = lambda piece, mark: 0.12
skins = []                               # how the points of a shape follow the bones; a triangle's mark is a place in this list
random.seed(7)

def skin(weights, fold=None):
    """weights: place -> {bone: share};  fold: place -> (how much cloth gathers here, joint, metres along the limb)"""
    skins.append((weights, fold or (lambda p: (0, 0, 0))))
    return len(skins) - 1
MIRROR = 1000

def put(bm, mat, how, piece='body', mirror=True, bevel=0.004, steps=2, smooth=40, where=None):
    first = len(out[piece])
    add(bm, mat, piece, how, bevel, steps, False, smooth, where)
    if mirror:
        f = lambda v: V((-v.x, v.y, v.z))
        for p, n, m, i in out[piece][first:]: out[piece].append(([f(p[0]), f(p[2]), f(p[1])], [f(n[0]), f(n[2]), f(n[1])], m, i + MIRROR))
def one(bm, mat, how, piece='body', **k): put(bm, mat, how, piece, False, **k)
fixed = {}
def rigid(bone):
    if bone not in fixed: fixed[bone] = skin(lambda p: {bone: 1})
    return fixed[bone]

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

def joint(line, way, bones, places, fade, folds):
    """Follow a chain of bones that meet at `places` along the line. folds: (joint number, way, the side it closes to)."""
    def weights(p):
        s = nearest(line, way, p)
        w, left = {}, 1.0
        for i, b in enumerate(bones):
            on = smoothstep(places[i] - fade[i], places[i] + fade[i], s) if i < len(places) else 0
            w[b] = w.get(b, 0) + left * (1 - on)
            left *= on
        return w
    def fold(p):
        s = nearest(line, way, p)
        best = (0, 0, 0)
        for number, g, side, width in folds:
            c, _ = along(line, way, g)
            o = p - along(line, way, s)[0]
            k = math.exp(-((s - g) / width) ** 2) * smoothstep(-0.5, 0.7, o.normalized().dot(side) if o.length > 1e-6 else 0)
            if k > best[0]: best = (k, number, s - g)
        return best
    return skin(weights, fold)

# Joint numbers for folds: elbow, knee, shoulder, hip on the left 0..3, on the right 4..7.
SH, EL, WR = at('upperarm_l'), at('lowerarm_l'), at('hand_l')
HI, KN, AN, BA = at('thigh_l'), at('calf_l'), at('foot_l'), at('ball_l')
closes = lambda a, b, c: ((a - b).normalized() + (c - b).normalized()).normalized()   # the inner side of a bend

arm, arm_way = path([V((0.095, 1.452, 0.012)), SH, EL, WR], 0.05)
w_sh, w_el, w_wr = (nearest(arm, arm_way, p) for p in (SH, EL, WR))
in_el = closes(SH, EL, WR)
arm_skin = joint(arm, arm_way, ['spine_03', 'clavicle_l', 'upperarm_l', 'lowerarm_l'], [0.04, w_sh, w_el], [0.04, 0.06, 0.045], [(2, w_sh + 0.02, V((-0.3, -1, 0)).normalized(), 0.06), (0, w_el, in_el, 0.06)])
put(tube(arm, arm_way, [(0, 0.078), (w_sh, 0.088), (w_sh + 0.08, 0.077), (w_el - 0.05, 0.066), (w_el, 0.066), (w_el + 0.08, 0.067), (w_wr - 0.06, 0.055), (w_wr, 0.047)], start=(0, 0, 1),
         gathers=[(w_el, 0.035, 0.003), (w_wr - 0.035, 0.02, 0.0025)]), CLOTH, arm_skin, bevel=0, smooth=70)

leg, leg_way = path([V((0.072, 1.02, 0.0)), V((0.104, 0.93, -0.002)), KN, AN], 0.05)
w_hi, w_kn, w_an = (nearest(leg, leg_way, p) for p in (HI, KN, AN))
leg_skin = joint(leg, leg_way, ['pelvis', 'thigh_l', 'calf_l'], [w_hi + 0.02, w_kn], [0.07, 0.055], [(3, w_hi + 0.04, V((0, 0, 1)), 0.06), (1, w_kn, V((0, 0, -1)), 0.07)])
put(tube(leg, leg_way, [(0, 0.10), (w_hi + 0.06, 0.113), (w_hi + 0.16, 0.105), (w_kn - 0.08, 0.083), (w_kn, 0.079), (w_kn + 0.12, 0.084), (w_an - 0.14, 0.071), (w_an, 0.06)], seg=44, start=(0, 0, 1),
         gathers=[(w_kn, 0.05, 0.004), (w_an - 0.15, 0.05, 0.004)]), CLOTH, leg_skin, bevel=0, smooth=70)

def spine(p):
    w, left = {}, 1.0
    for a, b, lo, hi in (('pelvis', 'spine_01', 1.00, 1.09), ('spine_01', 'spine_02', 1.08, 1.17), ('spine_02', 'spine_03', 1.14, 1.25)):
        on = smoothstep(lo, hi, p.y)
        w[a] = w.get(a, 0) + left * (1 - on)
        left *= on
    w['spine_03'] = w.get('spine_03', 0) + left
    return w
body_skin = skin(spine, lambda p: (math.exp(-((p.y - 1.10) / 0.06) ** 2) * smoothstep(-0.2, 0.8, p.z / 0.12) * 0.5, 3, p.y - 1.10))
table = [(0.865, 0.085, 0.075, 0.0), (0.885, 0.135, 0.10, 0.0), (0.93, 0.172, 0.122, -0.002), (1.00, 0.172, 0.124, -0.003), (1.08, 0.160, 0.117, 0.0), (1.16, 0.164, 0.120, 0.002), (1.26, 0.182, 0.130, 0.006),
         (1.36, 0.190, 0.134, 0.010), (1.43, 0.168, 0.124, 0.014), (1.48, 0.125, 0.108, 0.017), (1.52, 0.092, 0.092, 0.018)]
rings = []
for i in range(74):
    y = 0.865 + (1.52 - 0.865) * i / 73
    k = min(len(table) - 2, sum(1 for t in table[1:] if t[0] <= y))
    a, b = table[k], table[k + 1]
    t = (y - a[0]) / (b[0] - a[0])
    rx, rz, z = (a[j] + (b[j] - a[j]) * smoothstep(0, 1, t) for j in (1, 2, 3))
    ring = []
    for q in range(64):
        u = q * math.tau / 64
        cx, sz = math.cos(u), math.sin(u)
        e = 0.8                                    # squarer than an ellipse
        p = V((rx * math.copysign(abs(cx) ** e, cx), y, z + rz * math.copysign(abs(sz) ** e, sz)))
        r = 0.004 * (noise.noise(p * 14) + 0.5 * noise.noise(p * 33)) + 0.0035 * math.exp(-((y - 1.09) / 0.05) ** 2) * math.sin(y * 230 + 2 * noise.noise(p * 9))
        ring.append(p + V((cx, 0, sz)) * r)
    rings.append(ring)
one(loft(rings), CLOTH, body_skin, bevel=0, smooth=70)

neck_skin = skin(lambda p: {'spine_03': 1 - smoothstep(1.50, 1.56, p.y), 'neck_01': smoothstep(1.50, 1.56, p.y) * (1 - smoothstep(1.57, 1.63, p.y)), 'head': smoothstep(1.50, 1.56, p.y) * smoothstep(1.57, 1.63, p.y)})
one(turned([(i * 0.006, 0.083 + 0.006 * (i % 2) - 0.0004 * i) for i in range(24)], (0, 1.495, 0.022), (0, 1, 0.10), 40), RUBBER, neck_skin, bevel=0, smooth=80)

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

def buckle(where, x, y, how, piece='body', size=1.0, mirror=True, mat=DARK):
    k = size
    for a, b, m in (((-0.018, -0.022, 0), (0.018, 0.022, 0.007), mat), ((-0.012, -0.006, 0.006), (0.012, 0.014, 0.010), mat), ((-0.021, -0.030, 0.001), (0.021, -0.023, 0.008), METAL)):
        put(placed(box([q * k for q in a], [q * k for q in b]), where, x, y), m, how, piece, mirror, bevel=0.002 * k)

def bolt(where, d, r, how, piece='body', mirror=True):
    put(turned([(-0.004, r), (0.002, r), (0.0035, r * 0.8), (0.0035, r * 0.5), (0.0015, r * 0.45)], where, d, 20), BRASS, how, piece, mirror, bevel=0)

def label(words, size, where, x, y, how, piece='body', mat=MARK):
    b = text(words, size, Matrix.Identity(4), 0.0008)
    one(placed(b, where, x, y), mat, how, piece, bevel=0)

def clip(where, x, y, how, piece='body', mirror=True):   # an orange hook
    ring = [V((0.011 * math.cos(a), 0.020 * math.sin(a), 0)) for a in (i * math.tau / 14 for i in range(14))]
    rings = [[p * (1 + 0.0035 * math.cos(b) / p.length) + V((0, 0, 0.0035 * math.sin(b))) for b in (j * math.tau / 8 for j in range(8))] for p in ring]
    put(placed(loft(rings + [rings[0]], caps=False), where, x, y), ORANGE, how, piece, mirror, bevel=0, smooth=70)
    put(placed(box((-0.006, 0.016, -0.005), (0.006, 0.034, 0.005)), where, x, y), ORANGE, how, piece, mirror, bevel=0.002)

# ---- elbows and knees: a dark hinge with brass bolts outside of the cloth, pale plates on both limbs

def hinge(a, j, b, upper, lower, r, thick, wide, reach, plate):
    """a, j, b: the joint and its neighbours; r: from the middle of the limb to the hinge"""
    inner = closes(a, j, b)
    axis = (a - j).cross(b - j).normalized()
    c = j - inner * r
    put(turned([(-wide / 2, thick * 0.86), (-wide / 2 + 0.006, thick), (wide / 2 - 0.006, thick), (wide / 2, thick * 0.86)], c - axis * 0, axis, 28), DARK, rigid(lower), bevel=0)
    put(turned([(-wide / 2 - 0.007, thick * 0.55), (wide / 2 + 0.007, thick * 0.55)], c, axis, 20), METAL, rigid(lower), bevel=0.002)
    for s in (-1, 1): bolt(c + axis * s * (wide / 2 + 0.008), axis * s, thick * 0.42, rigid(lower))
    for end, bone, k in ((a, upper, 1), (b, lower, -1)):
        d = (end - j).normalized()
        o = (-inner - d * d.dot(-inner)).normalized()       # away from the limb
        far = j + d * reach
        for s in (-1, 1):                                    # arms of the hinge at both sides
            q = axis * s * (wide / 2 - 0.008)
            put(beam(c + q, j + d * reach * 0.62 + o * (r - 0.012) + q * 0.9, 0.018, 0.012, o), DARK, rigid(bone), bevel=0.003)
        bolt(far + o * (r + 0.002) , o, 0.008, rigid(bone))
        # The plate: wide where the hinge ends, narrow and close to the limb further on.
        w1, w2, long_ = plate
        rows = []
        for t, w, h in ((0.45, w1 * 0.86, 0.012), (0.62, w1, 0.015), (1.0, w1 * 0.94, 0.008), (long_, w2, 0.000)):
            m = j + d * reach * t
            row = []
            for u in (-1, -0.62, 0, 0.62, 1):
                side = axis * u * w
                drop = o * (r + h - abs(u) ** 2 * w * 0.55)
                row.append((m + side + drop, m + side * 0.96 + drop - o * 0.008))
            rows.append([p for p, _ in row] + [p for _, p in reversed(row)])
        lip = 0.62 * reach
        put(loft(rows), SHELL, rigid(bone), bevel=0.0025, smooth=34, where=lambda m, n, k=bone, j=j, d=d: (CLOTH2 if (m - j).dot(d) < lip else SHELL, rigid(k)))
    return c, axis, inner

hinge(SH, EL, WR, 'upperarm_l', 'lowerarm_l', 0.072, 0.027, 0.062, 0.115, (0.052, 0.040, 1.55))
hinge(HI, KN, AN, 'thigh_l', 'calf_l', 0.088, 0.036, 0.088, 0.150, (0.070, 0.050, 1.75))

# Words on the plates. The elbow's outer side, read along the arm.
def on_plate(words, size, j, end, inner, r, way, side, how, mat=MARK):
    for s, name in ((1, '_l'), (-1, '_r')):
        f = lambda v: V((v.x * s, v.y, v.z))
        d = (f(end) - f(j)).normalized()
        o = -f(inner)
        o = (o - d * d.dot(o)).normalized()
        x = d * s
        label(words, size, f(j) + d * way + o * r + x.cross(o) * side * -1, x, o.cross(x), rigid(how + name), mat=mat)
on_plate('CAUTION', 0.015, EL, SH, in_el, 0.0838, 0.135, 0.008, 'upperarm', REDMARK)
on_plate('KEEP CLEAR OF JOINT', 0.0062, EL, SH, in_el, 0.0834, 0.135, -0.006, 'upperarm')
on_plate('GIMBAL', 0.014, EL, WR, in_el, 0.0838, 0.135, 0.009, 'lowerarm')
on_plate('STABILIZER  YD-01', 0.0075, EL, WR, in_el, 0.0834, 0.135, -0.006, 'lowerarm')

# ---- shoulders

out_ = (SH - EL).normalized()
for k, (grow, mat) in enumerate(((1.0, SHELL), (0.93, DARK))):
    rows = []
    for deg in (10, 34, 60, 78):
        a = math.radians(deg)
        rows.append([SH + V((0.012, 0.012, 0)) + (V((0.62, 0.78, 0)) * math.cos(a) + (V((0.78, -0.62, 0)) * math.cos(b) + V((0, 0, 1)) * math.sin(b)) * math.sin(a)) * 0.098 * grow * (1 + 0.05 * math.cos(b * 2)) for b in ((i + 0.5) * math.tau / 8 for i in range(8))])
    put(loft(rows), mat, skin(lambda p: {'clavicle_l': 0.55, 'upperarm_l': 0.45}), bevel=0.007, steps=3, smooth=24)
put(turned([(0, 0.016), (0.004, 0.016), (0.006, 0.012)], SH + V((0.012, 0.012, 0)) + V((0.62, 0.78, 0)) * 0.101, (0.62, 0.78, 0), 20), ORANGE, len(skins) - 1, bevel=0)

# ---- hands: a palm and five fingers, half closed as round a stick

hand_q = REST['hand_l'][1]
along_h = (at('middle_01_l') - WR).normalized()
across_h = (at('index_01_l') - at('pinky_01_l'))
across_h = (across_h - along_h * along_h.dot(across_h)).normalized()       # towards the index finger
back_h = across_h.cross(along_h)                                          # out of the back of the hand
if back_h.y < 0: back_h = -back_h
H = rigid('hand_l')
palm = []
for t, w, h in ((0.0, 0.030, 0.027), (0.25, 0.040, 0.026), (0.6, 0.046, 0.023), (0.95, 0.046, 0.019), (1.05, 0.042, 0.014)):
    c = WR + along_h * 0.105 * t + across_h * 0.004
    palm.append([c + across_h * w * math.copysign(abs(math.cos(a)) ** 0.75, math.cos(a)) + back_h * h * math.copysign(abs(math.sin(a)) ** 0.75, math.sin(a)) for a in (i * math.tau / 24 for i in range(24))])
put(loft(palm), CLOTH2, H, bevel=0, smooth=70)
def finger(names, r, curl, end):
    ps = [at(n + '_l') for n in names]
    ps.append(ps[-1] + (ps[-1] - ps[-2]).normalized() * end)
    axis = across_h if names[0][0] != 't' else (across_h * 0.4 + back_h * 0.6 - along_h * 0.2).normalized()
    if (Matrix.Rotation(0.3, 3, axis) @ along_h).dot(back_h) > 0: axis = -axis       # closes towards the palm
    steps = [b - a for a, b in zip(ps, ps[1:])]
    p, q = ps[0] - steps[0].normalized() * 0.022, [ps[0] - steps[0].normalized() * 0.022, ps[0]]
    for i, d in enumerate(steps):
        d = Matrix.Rotation(math.radians(curl * (i + 1)), 3, axis) @ d
        q.append(q[-1] + d)
    line, way = path(q, 0.008)
    put(tube(line, way, [(0, r * 1.12), (way[-1] * 0.7, r), (way[-1] - 0.008, r * 0.9), (way[-1], r * 0.45)], seg=14, step=0.006, crumple=0.0007), CLOTH2, H, bevel=0, smooth=70)
    for i in (1, 2):                                                              # pads on the knuckles
        s = nearest(line, way, q[i]) if i > 1 else 0.026
        c, d = along(line, way, min(s + 0.012, way[-1] - 0.005))
        o = (back_h - d * d.dot(back_h)).normalized()
        if i == 1 or names[0][0] != 't': put(placed(box((-0.010, -r * 0.75, 0), (0.010, r * 0.75, 0.004)), c + o * (r * 0.92), d, o.cross(d)), DARK, H, bevel=0.002)
for n, r, curl, end in (('index', 0.0115, 21, 0.024), ('middle', 0.0118, 24, 0.026), ('ring', 0.0113, 26, 0.024), ('pinky', 0.0102, 28, 0.020)): finger([n + '_0%d' % i for i in (1, 2, 3)], r, curl, end)
finger(['thumb_01', 'thumb_02', 'thumb_03'], 0.0135, 12, 0.026)
put(placed(box((-0.030, -0.024, 0), (0.028, 0.024, 0.010)), WR + along_h * 0.060 + back_h * 0.0255, along_h, across_h), DARK, H, bevel=0.004)
put(placed(box((-0.023, -0.017, 0.009), (0.021, 0.017, 0.0115)), WR + along_h * 0.060 + back_h * 0.0255, along_h, across_h), GLOW, H, bevel=0.0015)
d = (WR - EL).normalized()
put(turned([(-0.050, 0.054), (-0.046, 0.060), (-0.014, 0.058), (-0.010, 0.052), (0.004, 0.050), (0.008, 0.044)], WR, d, 36), DARK, rigid('lowerarm_l'), bevel=0, smooth=30)
put(turned([(-0.034, 0.0602), (-0.024, 0.0598)], WR, d, 36), ORANGE, rigid('lowerarm_l'), bevel=0)
for k in range(3):
    a = k * 2.1
    o = (Matrix.Rotation(a, 3, d) @ (back_h - d * d.dot(back_h)).normalized())
    bolt(WR - d * 0.040 + o * 0.0605, o, 0.005, rigid('lowerarm_l'))

# ---- boots

shoe = skin(lambda p: {'foot_l': 1 - smoothstep(BA.z - 0.035, BA.z + 0.035, p.z), 'ball_l': smoothstep(BA.z - 0.035, BA.z + 0.035, p.z)})
def foot(z, w, high, low=0.0, shift=0):
    x = 0.2 + shift
    return [V((x + w * cx, y, z)) for cx, y in ((-0.82, low), (0.82, low), (1, low + 0.012), (1.0, low + 0.034), (0.97, low + high * 0.55), (0.72, low + high * 0.9), (0.30, low + high), (-0.30, low + high), (-0.72, low + high * 0.9), (-0.97, low + high * 0.55), (-1.0, low + 0.034), (-1, low + 0.012))]
profile = ((-0.078, 0.030, 0.085, 0.010), (-0.068, 0.043, 0.120, 0.003), (-0.040, 0.050, 0.140, 0), (0.03, 0.050, 0.145, 0), (0.075, 0.051, 0.118, 0), (0.12, 0.056, 0.094, 0), (0.17, 0.057, 0.080, 0.001), (0.205, 0.050, 0.068, 0.005), (0.228, 0.036, 0.052, 0.012), (0.236, 0.022, 0.036, 0.018))
rows = []
for (z0, w0, h0, l0), (z1, w1, h1, l1) in zip(profile, profile[1:]):
    for i in range(4):
        t = i / 4
        rows.append(foot(*(a + (b - a) * t for a, b in ((z0, z1), (w0, w1), (h0, h1), (l0, l1)))))
rows.append(foot(*profile[-1]))
put(loft(rows), CLOTH2, shoe, bevel=0.004, smooth=50, where=lambda c, n: (RUBBER if c.y < 0.032 else DARK if c.z > 0.168 or c.z < -0.05 else CLOTH2, shoe))
for z in (-0.05, -0.02, 0.01, 0.05, 0.085, 0.12, 0.155, 0.185):
    put(box((0.2 - 0.046, -0.004, z), (0.2 + 0.046, 0.006, z + 0.016)), RUBBER, shoe, bevel=0.002)
d = (KN - AN).normalized()
put(turned([(0.010, 0.066), (0.016, 0.073), (0.085, 0.078), (0.150, 0.083), (0.156, 0.077)], AN, d, 36), SHELL, rigid('calf_l'), bevel=0, smooth=30, where=lambda c, n: (DARK if (c - AN).dot(d) < 0.03 or (c - AN).dot(d) > 0.142 else SHELL, rigid('calf_l')))
put(turned([(0, 0.079), (0.02, 0.081)], AN + d * 0.085, d, 36), STRAP, rigid('calf_l'), bevel=0.002)
buckle(AN + d * 0.095 + V((0.081, 0, 0.01)), (0, 0, -1), d, rigid('calf_l'), size=0.9)
for z in (0.045, 0.085): put(band([(0.2 - 0.056, 0.05, z), (0.2 - 0.045, 0.118 - z * 0.3, z + 0.01), (0.2 + 0.045, 0.118 - z * 0.3, z + 0.01), (0.2 + 0.056, 0.05, z)], 0.018, 0.005, lambda p: (p.x - 0.2, p.y - 0.05, 0), 0.02, 0.01), STRAP, shoe, bevel=0.001)
put(turned([(0, 0.017), (0.006, 0.017), (0.009, 0.011)], (0.2 + 0.052, 0.075, 0.0), (1, 0.1, 0), 20), BRASS, rigid('foot_l'), bevel=0)

# ---- belt, pouches, straps

def hoop(y, grow, high, mat, how):
    k = min(len(table) - 2, sum(1 for t in table[1:] if t[0] <= y))
    a, b = table[k], table[k + 1]
    t = (y - a[0]) / (b[0] - a[0])
    rx, rz, z = (a[j] + (b[j] - a[j]) * smoothstep(0, 1, t) for j in (1, 2, 3))
    ring = lambda yy, g: [V(((rx + g) * math.copysign(abs(math.cos(u)) ** 0.8, math.cos(u)), yy, z + (rz + g) * math.copysign(abs(math.sin(u)) ** 0.8, math.sin(u)))) for u in (i * math.tau / 64 for i in range(64))]
    one(loft([ring(y - high / 2, grow - 0.004), ring(y - high / 2 + 0.003, grow), ring(y + high / 2 - 0.003, grow), ring(y + high / 2, grow - 0.004)]), mat, how, bevel=0, smooth=50)
PEL = rigid('pelvis')
hoop(0.995, 0.012, 0.050, STRAP, PEL)
one(placed(box((-0.034, -0.030, 0), (0.034, 0.030, 0.014)), (0, 0.995, 0.130), (1, 0, 0), (0, 1, 0)), DARK, PEL, bevel=0.004)
one(turned([(0, 0.018), (0.005, 0.018), (0.007, 0.012)], (0, 0.995, 0.143), (0, 0, 1), 24), BRASS, PEL, bevel=0)
put(cushion((0.070, 0.925, 0.110), (0.132, 1.012, 0.160), 0.004, 0.010, 0.0015), CLOTH, PEL, bevel=0, smooth=60)
put(cushion((0.067, 0.980, 0.112), (0.135, 1.018, 0.168), 0.003, 0.008, 0.001), CLOTH2, PEL, bevel=0, smooth=60)
buckle((0.101, 0.975, 0.166), (1, 0, 0), (0, 1, 0), PEL, size=0.75)
one(cushion((-0.215, 0.890, -0.060), (-0.160, 1.010, 0.050), 0.006, 0.014, 0.002), CLOTH, PEL, bevel=0, smooth=60)
one(cushion((-0.222, 0.962, -0.063), (-0.165, 1.018, 0.053), 0.004, 0.010, 0.001), CLOTH2, PEL, bevel=0, smooth=60)
buckle((-0.224, 0.955, -0.005), (0, 0, 1), (0, 1, 0), PEL, size=0.9, mirror=False)
clip((0.165, 0.955, 0.075), (0.6, 0, -0.8), (0, 1, 0), PEL, mirror=False)
TH = rigid('thigh_l')
first = len(out['body'])
c = HI.lerp(KN, 0.45)
d = (HI - KN).normalized()
one(turned([(-0.018, 0.103), (0.018, 0.105)], c, d, 36), STRAP, TH, bevel=0.002)
one(placed(cushion((-0.045, -0.065, 0), (0.045, 0.065, 0.040), 0.005, 0.012, 0.002), c + V((0.098, 0.0, 0)), (0, 0, -1), d), CLOTH, TH, bevel=0, smooth=60)
one(placed(cushion((-0.048, 0.015, 0.004), (0.048, 0.070, 0.046), 0.003, 0.010, 0.001), c + V((0.098, 0.0, 0)), (0, 0, -1), d), CLOTH2, TH, bevel=0, smooth=60)
buckle(c + V((0.146, 0, 0)), (0, 0, -1), d, TH, size=0.85, mirror=False)

# ---- chest: a control unit with dials, hoses, the ring for the helmet

CH = rigid('spine_03')
one(prism([(1.215, 0.118), (1.235, 0.172), (1.355, 0.180), (1.385, 0.160), (1.395, 0.130)], 'x', -0.112, 0.112), SHELL, CH, bevel=0.008, steps=3)
one(prism([(1.242, 0.170), (1.246, 0.180), (1.350, 0.186), (1.354, 0.176)], 'x', -0.094, 0.094), DARK, CH, bevel=0.004)
for x, y, r in ((-0.060, 1.318, 0.022), (-0.012, 1.326, 0.015)):                       # dials, with hands
    c = V((x, y, 0.1815))
    one(turned([(0, r), (0.008, r), (0.008, r * 0.84), (0.003, r * 0.82)], c, (0, -0.05, 1), 28), BRASS, CH, bevel=0)
    one(turned([(0.003, r * 0.83), (0.0035, r * 0.83)], c, (0, -0.05, 1), 24), SHELL, CH, bevel=0)
    for k in range(9):
        a = math.radians(220 - k * 32)
        o = V((math.cos(a), math.sin(a), 0))
        one(placed(box((-0.0006, -0.0022, 0), (0.0006, 0.0022, 0.0004)), c + o * r * 0.66 + V((0, 0, 0.0040)), (o.y, -o.x, 0), o), MARK, CH, bevel=0)
    o = V((math.cos(0.9 + x * 20), math.sin(0.9 + x * 20), 0))
    one(placed(box((-0.0007, -0.003, 0), (0.0007, r * 0.68, 0.0006)), c + V((0, 0, 0.0046)), (o.y, -o.x, 0), o), REDMARK, CH, bevel=0)
for i in range(4): one(placed(box((-0.0055, -0.009, 0), (0.0055, 0.009, 0.010)), (0.024 + i * 0.017, 1.322, 0.183), (1, 0, 0), (0, 1, 0.05)), ORANGE if i == 3 else METAL, CH, bevel=0.002)
one(placed(box((-0.034, -0.013, 0), (0.034, 0.013, 0.004)), (0.048, 1.278, 0.1825), (1, 0, 0), (0, 1, 0.05)), GLOW, CH, bevel=0.0015)
for x in (-0.070, -0.040, -0.010): one(turned([(0, 0.010), (0.010, 0.009), (0.012, 0.006)], (x, 1.272, 0.181), (0, -0.05, 1), 8), DARK if x > -0.05 else ORANGE, CH, bevel=0.001)
label('YD-01', 0.018, (0.0, 1.368, 0.1755), (1, 0, 0), (0, 0.83, -0.555), CH)
put(band([(0.085, 1.470, -0.105), (0.098, 1.500, -0.030), (0.100, 1.492, 0.055), (0.100, 1.440, 0.118), (0.102, 1.36, 0.146), (0.100, 1.20, 0.142), (0.135, 1.09, 0.105), (0.168, 1.05, 0.02), (0.150, 1.05, -0.08), (0.12, 1.06, -0.13)], 0.044, 0.010,
         lambda p: (p.x * 0.5, 0.9 * smoothstep(1.40, 1.48, p.y), p.z - 0.005), 0.05, 0.012), CLOTH2, body_skin, bevel=0.003, smooth=60)
put(band([(0.098, 1.500, -0.028), (0.100, 1.493, 0.055), (0.100, 1.440, 0.118), (0.102, 1.40, 0.140)], 0.022, 0.016, lambda p: (p.x * 0.3, 0.9 * smoothstep(1.40, 1.48, p.y), p.z), 0.04, 0.012), STRAP, body_skin, bevel=0.002)
buckle((0.100, 1.425, 0.134), (1, 0, 0), (0, 0.93, -0.36), CH)
buckle((0.101, 1.175, 0.146), (1, 0, 0), (0, 1, 0.05), CH, size=0.9)
clip((0.101, 1.395, 0.160), (1, 0, 0), (0, 1, -0.2), CH, mirror=False)
one(turned([(-0.014, 0.112), (-0.010, 0.124), (0.004, 0.126), (0.008, 0.120), (0.018, 0.116), (0.022, 0.108), (0.022, 0.092), (-0.014, 0.092)], (0, 1.512, 0.022), (0, 1, 0.10), 48, closed=True), METAL, CH, bevel=0, smooth=30)
for k in range(8):
    a = (k + 0.5) * math.tau / 8
    o = V((math.cos(a), -0.1 * math.sin(a), math.sin(a)))
    one(placed(box((-0.012, -0.008, -0.002), (0.012, 0.010, 0.007)), V((0, 1.510, 0.022)) + o * 0.124, (-math.sin(a), 0, math.cos(a)), (0, 1, 0.1)), DARK if k % 4 else ORANGE, CH, bevel=0.002)
def hose(points, r, how, piece='body', mirror=False, mat=RUBBER, round_=0.06):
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
hose([(0.095, 1.25, 0.160), (0.16, 1.22, 0.165), (0.205, 1.25, 0.04), (0.175, 1.28, -0.12), (0.14, 1.28, -0.17)], 0.012, body_skin, mirror=True)
put(turned([(0, 0.016), (0.022, 0.016)], (0.092, 1.25, 0.160), (1, -0.4, 0.1), 16), BRASS, CH, bevel=0.003)

# ---- the pack

PK = dict(piece='pack', mirror=False)
B = rigid('spine_03')
put(box((-0.150, 1.06, -0.150), (0.150, 1.47, -0.118)), DARK, B, bevel=0.012, **PK)
put(cushion((-0.152, 1.085, -0.295), (0.152, 1.420, -0.145), 0.016, 0.030, 0.004), CLOTH, B, bevel=0, smooth=60, **PK)
put(cushion((-0.160, 1.385, -0.305), (0.160, 1.480, -0.135), 0.012, 0.026, 0.003), CLOTH, B, bevel=0, smooth=60, **PK)   # its lid
put(box((-0.165, 1.030, -0.300), (0.165, 1.115, -0.125)), DARK, B, bevel=0.014, steps=3, **PK)
put(cushion((-0.095, 1.130, -0.345), (0.095, 1.350, -0.285), 0.006, 0.020, 0.003), CLOTH2, B, bevel=0, smooth=60, **PK)  # front pocket
put(turned([(0, 0.034), (0.003, 0.034), (0.003, 0.027), (0.001, 0.026), (0.001, 0.012), (0.004, 0.011)], (0.0, 1.20, -0.352), (0, 0, -1), 32), SHELL, B, bevel=0, **PK)
put(cushion((0.150, 1.120, -0.275), (0.215, 1.290, -0.155), 0.008, 0.018, 0.003), CLOTH, B, 'pack', True, bevel=0, smooth=60)
put(cushion((0.150, 1.262, -0.280), (0.221, 1.312, -0.150), 0.004, 0.012, 0.002), CLOTH2, B, 'pack', True, bevel=0, smooth=60)
buckle((0.223, 1.255, -0.215), (0, 0, -1), (0, 1, 0), B, 'pack', 0.9)
for y in (1.505,):                                                                # a roll on top
    put(turned([(-0.135, 0.030), (-0.130, 0.038), (0.130, 0.038), (0.135, 0.030)], (0, y, -0.215), (1, 0, 0), 28), CLOTH2, B, bevel=0, smooth=50, **PK)
    for x in (-0.085, 0.085): put(turned([(-0.011, 0.0405), (0.011, 0.0405)], (x, y, -0.215), (1, 0, 0), 28), STRAP, B, bevel=0.001, **PK)
for x in (-0.085, 0.085):
    put(band([(x, 1.49, -0.262), (x, 1.485, -0.312), (x, 1.42, -0.326), (x, 1.36, -0.318), (x * 1.22, 1.30, -0.322), (x * 1.22, 1.115, -0.316)], 0.022, 0.004, lambda p: (0, 0.5 * smoothstep(1.45, 1.49, p.y), -1), 0.02, 0.012), STRAP, B, bevel=0.0008, **PK)
    buckle((x * 1.1, 1.335, -0.322), (-1, 0, 0), (0, 1, 0), B, 'pack', 1.0, mirror=False)
put(band([(-0.172, 1.40, -0.20), (-0.168, 1.40, -0.308), (0.168, 1.40, -0.308), (0.172, 1.40, -0.20)], 0.024, 0.005, lambda p: (p.x * 0.3, 0, p.z + 0.2), 0.02, 0.015), STRAP, B, bevel=0.001, **PK)
clip((-0.130, 1.370, -0.330), (-1, 0, 0), (0, 1, 0), B, **PK)
clip((0.165, 1.36, -0.15), (0, 0, -1), (0, 1, 0), B, **PK)
put(box((-0.060, 1.338, -0.356), (-0.052, 1.352, -0.346)), ORANGE, B, bevel=0.002, **PK)
put(band([(-0.080, 1.335, -0.350), (0.080, 1.335, -0.350)], 0.006, 0.003, lambda p: (0, 0, -1)), DARK, B, bevel=0, **PK)     # a zip
for x in (-0.07, 0.07):                                                           # bottles for air, in the base
    put(turned([(-0.12, 0.012), (-0.112, 0.030), (0.10, 0.034), (0.118, 0.022), (0.126, 0.012), (0.145, 0.012)], (x, 1.052, -0.200), (1 if x > 0 else -1, 0, 0), 24), SHELL, B, bevel=0, smooth=50, **PK)
    put(turned([(0, 0.016), (0.014, 0.016)], (x * 3.0, 1.052, -0.200), (1 if x > 0 else -1, 0, 0), 8), BRASS, B, bevel=0.002, **PK)
label('LIFE SUPPORT', 0.016, (0, 1.072, -0.3012), (-1, 0, 0), (0, 1, 0), B, 'pack', SHELL)
label('YD-01', 0.030, (0, 1.300, -0.3545), (-1, 0, 0), (0, 1, 0), B, 'pack')

# ---- helmet

HD = rigid('head')
HE = dict(piece='helmet', mirror=False)
def slab(z, w, low, high, cut_=0.040, chin=0.028, lean=0.0):
    ps = [(w * 0.80, low), (w, low + chin), (w * 1.02, low + (high - low) * 0.55), (w * 0.94, high - cut_), (w * 0.62, high - 0.006), (w * 0.25, high)]
    return [V((x, y, z + (y - low) * lean)) for x, y in ps] + [V((-x, y, z + (y - low) * lean)) for x, y in reversed(ps)]
shell_ = loft([slab(-0.132, 0.078, 1.655, 1.805, 0.034), slab(-0.100, 0.116, 1.615, 1.862), slab(-0.020, 0.137, 1.585, 1.896), slab(0.065, 0.141, 1.585, 1.898), slab(0.125, 0.138, 1.600, 1.884, lean=0.0), slab(0.172, 0.124, 1.625, 1.860, lean=0.06)])
hole = loft([[V((x * k, y, z)) for x, y in ((0.096, 1.640), (0.118, 1.672), (0.114, 1.818), (0.084, 1.842), (-0.084, 1.842), (-0.114, 1.818), (-0.118, 1.672), (-0.096, 1.640))] for z, k in ((0.085, 0.94), (0.30, 1.02))])
put(cut(shell_, [hole]), SHELL, HD, bevel=0.006, steps=3, smooth=32, where=lambda c, n: (DARK if n.z < -0.2 and c.z > 0.05 or c.z > 0.07 and abs(c.x) < 0.12 and n.z < 0.8 and 1.645 < c.y < 1.838 else SHELL, HD), **HE)
vis = []
for y, w, z in ((1.634, 0.092, 0.128), (1.668, 0.116, 0.146), (1.740, 0.119, 0.162), (1.812, 0.113, 0.158), (1.846, 0.084, 0.146)):
    vis.append([V((math.sin(a) * w * 1.18, y, z - 0.075 + math.cos(a) * 0.075 - (abs(math.sin(a)) ** 3) * 0.012)) for a in (math.radians(-58 + i * 116 / 18) for i in range(19))])
g = mesh([p for r in vis for p in r], [(i * 19 + j, i * 19 + j + 1, (i + 1) * 19 + j + 1, (i + 1) * 19 + j) for i in range(4) for j in range(18)])
bmesh.ops.subdivide_edges(g, edges=list(g.edges), cuts=1, use_grid_fill=True, smooth=0.6)
if sum((f.normal.z for f in g.faces), 0) < 0: bmesh.ops.reverse_faces(g, faces=list(g.faces))
put(g, VISOR, HD, bevel=0, smooth=80, **HE)
for a, b in (((-0.112, 1.880, 0.150), (0.112, 1.880, 0.150)),): put(beam(a, b, 0.030, 0.012, (0, 1, 0)), DARK, HD, bevel=0.004, **HE)
put(prism([(0.02, 1.868), (0.095, 1.858), (0.100, 1.868), (0.02, 1.880)], 'z', 0.160, 0.186), ORANGE, HD, 'helmet', True, bevel=0.003)
put(prism([(0.104, 1.838), (0.124, 1.820), (0.130, 1.780), (0.116, 1.790)], 'z', 0.145, 0.186), DARK, HD, 'helmet', True, bevel=0.003)
put(turned([(0, 0.010), (0.004, 0.010), (0.006, 0.007)], (0.121, 1.806, 0.185), (0, 0, 1), 16), GLOW, HD, 'helmet', True, bevel=0)
# Ear units, with a bolt in the middle.
put(turned([(-0.03, 0.058), (0.010, 0.066), (0.014, 0.069), (0.030, 0.069), (0.036, 0.063), (0.036, 0.046), (0.028, 0.043), (0.028, 0.026), (0.040, 0.023), (0.044, 0.016)], (0.128, 1.705, -0.010), (1, 0.06, 0), 36), DARK, HD, 'helmet', True, bevel=0, smooth=30)
put(turned([(0.0298, 0.0700), (0.0225, 0.0700)], (0.128, 1.705, -0.010), (1, 0.06, 0), 36), ORANGE, HD, 'helmet', True, bevel=0)
put(turned([(0, 0.013), (0.004, 0.012), (0.004, 0.006), (0.001, 0.005)], (0.171, 1.7076, -0.010), (1, 0.06, 0), 6), BRASS, HD, 'helmet', True, bevel=0)
put(rod((-0.150, 1.745, -0.045), (-0.156, 1.945, -0.075), 0.0028, 8), DARK, HD, bevel=0, **HE)
put(rod((-0.149, 1.735, -0.042), (-0.151, 1.790, -0.051), 0.006, 10), METAL, HD, bevel=0.001, **HE)
# What one breathes through: a block at the chin and two canisters.
put(loft([[V((x * k, y, z)) for x, y in ((0.070, 1.555 + e), (0.095, 1.590), (0.095, 1.628), (0.070, 1.648), (-0.070, 1.648), (-0.095, 1.628), (-0.095, 1.590), (-0.070, 1.555 + e))] for z, k, e in ((0.055, 1.12, 0.015), (0.125, 1.08, 0.0), (0.172, 0.88, 0.006), (0.200, 0.60, 0.02))]), DARK, HD, bevel=0.005, **HE)
for i in range(4): put(box((-0.026, 1.585 + i * 0.011, 0.190), (0.026, 1.590 + i * 0.011, 0.206)), METAL, HD, bevel=0.0015, **HE)
d = V((0.55, -0.16, 0.82)).normalized()
c = V((0.082, 1.598, 0.130))
put(turned([(0, 0.030), (0.014, 0.034), (0.020, 0.034), (0.022, 0.031), (0.060, 0.031), (0.062, 0.035), (0.074, 0.035), (0.078, 0.030), (0.078, 0.024), (0.072, 0.022)], c, d, 28), DARK, HD, 'helmet', True, bevel=0, smooth=30, where=lambda m, n: (METAL if 0.023 < (m - c).dot(d) < 0.059 else DARK, HD))
put(turned([(0.0605, 0.0356), (0.0665, 0.0356)], c, d, 28), ORANGE, HD, 'helmet', True, bevel=0)
hose([(0.112, 1.625, 0.075), (0.150, 1.610, 0.040), (0.142, 1.620, -0.050), (0.095, 1.64, -0.105)], 0.011, HD, 'helmet', True, round_=0.04)
put(beam((0.0, 1.900, -0.085), (0.0, 1.905, 0.110), 0.034, 0.014, (0, 1, 0)), DARK, HD, bevel=0.005, **HE)
put(box((-0.050, 1.700, -0.150), (0.050, 1.775, -0.120)), DARK, HD, bevel=0.008, **HE)
label('YD-01', 0.026, (-0.1405, 1.795, 0.070), (0, 0, 1), (0.22, 1, 0), HD, 'helmet', REDMARK)
label('YD-01', 0.026, (0.1405, 1.795, 0.070), (0, 0, -1), (-0.22, 1, 0), HD, 'helmet', REDMARK)

# ---- write

def pack8(values): return bytes(int(round(max(0, min(1, v)) * 255)) for v in values)
swapped = lambda b: b[:-2] + {'_l': '_r', '_r': '_l'}.get(b[-2:], b[-2:])
everything = [t for p in PIECES for t in out[p]]
light = openness(everything)
heads, verts, index, seen, known, n0 = [], [], [], {}, {}, 0
for piece in PIECES:
    first = len(index)
    for (ps, ns, m, mark), ls in zip(out[piece], light[n0:n0 + len(out[piece])]):
        if None in ls: continue
        for p, n, l in zip(ps, ns, ls):
            key = (round(p.x, 5), round(p.y, 5), round(p.z, 5), mark)
            if key not in known:
                q = V((-p.x, p.y, p.z)) if mark >= MIRROR else p
                w, f = skins[mark % MIRROR][0](q), skins[mark % MIRROR][1](q)
                if mark >= MIRROR: w, f = {swapped(b): x for b, x in w.items()}, (f[0], f[1] + 4, f[2])
                best = sorted(((x, BONES.index(b)) for b, x in w.items() if x > 0.002), reverse=True)[:4]
                total = sum(x for x, _ in best)
                best = [(x / total, b) for x, b in best] + [(0, 0)] * (4 - len(best))
                known[key] = (bytes(b for _, b in best) + pack8(x for x, _ in best), f)
            w, (fold, number, way) = known[key]
            v = struct.pack('<3fIIf', p.x, p.y, p.z, pack(n), m | int(l * 255) << 8 | int(max(0, min(1, fold)) * 255) << 16 | int(number) << 24, way) + w
            if v not in seen: seen[v] = len(verts); verts.append(v)
            index.append(seen[v])
    n0 += len(out[piece])
    heads.append((first, len(index) - first))
    print(piece, (len(index) - first) // 3, 'triangles')
# The resting skeleton: for each bone its parent, place and turn, then where fingers point and the back of the left hand.
data = struct.pack('<4I', 0x54495553, len(PIECES), len(verts), len(index)) + b''.join(struct.pack('<2I', *h) for h in heads)
for b in BONES: data += struct.pack('<7f', *at(b), *(REST[b][1].x, REST[b][1].y, REST[b][1].z, REST[b][1].w))
data += struct.pack('<6f', *along_h, *back_h)
with open(os.path.join(HERE, 'suit.mesh'), 'wb') as f: f.write(data + b''.join(verts) + struct.pack('<%dI' % len(index), *index))
print('wrote suit.mesh,', len(verts), 'corners,', os.path.getsize(os.path.join(HERE, 'suit.mesh')) // 1024, 'kB')
