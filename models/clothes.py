# Clothes for models/person.py, read by that script. Each is cut from the surface of the body, made larger than it, and then falls
# onto it (Blender's cloth), so folds lie where cloth of that cut has them. It keeps the shares of the bones below it.

SLATE, OCHRE, CREAM, TAN = (0.072, 0.105, 0.135), (0.50, 0.24, 0.035), (0.46, 0.42, 0.34), (0.27, 0.185, 0.085)
import federation
NAVY, SILVER = (srgb(np.array(rgb) / 255) for rgb in (federation.NAVY, federation.SILVER))
GREEN, STITCH = (0.150, 0.190, 0.115), (0.44, 0.035, 0.025)
BROWN, BLACK = (0.085, 0.048, 0.027), (0.016, 0.016, 0.018)

unit = lambda v: np.asarray(v, float) / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)
ease = lambda a, b, x: (lambda t: t * t * (3 - 2 * t))(np.clip((np.asarray(x, float) - a) / (b - a), 0, 1))
back = lambda a: np.stack([a[..., 0], -a[..., 2], a[..., 1]], -1)      # to Blender's axes

fan = lambda F: np.array([[f[0], f[i], f[i + 1]] for f in F for i in range(1, len(f) - 1)])

class Sheet:
    """Cloth while it is made: points in our axes, faces of three or four, shares of the bones."""
    def __init__(s, P, F, W): s.P, s.F, s.W = P, F, W
    def object(s, name='cloth'):
        me = bpy.data.meshes.new(name)
        me.from_pydata(back(s.P).tolist(), [], s.F)
        me.validate()
        o = bpy.data.objects.new(name, me)
        bpy.context.collection.objects.link(o)
        return o
    def normals(s):
        N = np.zeros_like(s.P)
        for f in s.F:
            n = np.cross(s.P[f[2]] - s.P[f[0]], s.P[f[-1]] - s.P[f[1]])
            N[f] += n
        return unit(N)
    def links(s):
        e = {tuple(sorted((f[i], f[(i + 1) % len(f)]))) for f in s.F for i in range(len(f))}
        return np.array(sorted(e))
    def smooth(s, values, times, on=1.0, by=0.5):
        e = s.links()
        n = np.bincount(e.ravel(), minlength=len(s.P))[:, None]
        v = values.copy()
        for _ in range(times):
            a = np.zeros_like(v)
            np.add.at(a, e[:, 0], v[e[:, 1]])
            np.add.at(a, e[:, 1], v[e[:, 0]])
            v += (a / np.maximum(n, 1) - v) * by * on
        return v
    def edge(s):
        """Points on the rim of the cloth."""
        k = {}
        for f in s.F:
            for i in range(len(f)): k[tuple(sorted((f[i], f[(i + 1) % len(f)])))] = k.get(tuple(sorted((f[i], f[(i + 1) % len(f)]))), 0) + 1
        return np.array(sorted({i for e, n in k.items() if n == 1 for i in e}))
    def rims(s):
        """The rims as closed lines."""
        k = {}
        for f in s.F:
            for i in range(len(f)):
                a, b = f[i], f[(i + 1) % len(f)]
                if (b, a) in k: del k[(b, a)]
                else: k[(a, b)] = 1
        next_ = dict(k.keys())
        out = []
        while next_:
            a, b = next_.popitem()
            line = [a, b]
            while b in next_:
                b = next_.pop(b)
                line.append(b)
            if line[0] == line[-1] and len(line) > 12: out.append(line[:-1])
        return out

def body_sheet():
    """The body with closed hands as one sheet, once made finer."""
    tidy()
    o, rig = human({}, 1.80)
    settle(o)
    closed_hands(o, rig)
    g = o.vertex_groups['body'].index
    m = o.modifiers.new('fine', 'SUBSURF')
    m.levels = 1
    me = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    P = np.empty(len(me.vertices) * 3)
    me.vertices.foreach_get('co', P)
    names = {x.index: x.name for x in o.vertex_groups}
    W, on = np.zeros((len(me.vertices), len(BONES))), np.zeros(len(me.vertices), bool)
    for v in me.vertices:
        for x in v.groups:
            n = names[x.group]
            if x.group == g and x.weight > 0.5: on[v.index] = True
            elif n in BONES: W[v.index, BONES.index(n)] += x.weight
            elif n.split('_')[0] in ('thumb', 'index', 'middle', 'ring', 'pinky') and n[-2:] in ('_l', '_r'): W[v.index, BONES.index('hand' + n[-2:])] += x.weight
    F = [list(p.vertices) for p in me.polygons if all(on[i] for i in p.vertices)]
    s = only(Sheet(flip(P.reshape(-1, 3)), F, W / np.maximum(W.sum(1, keepdims=True), 1e-9)), None)
    tidy()
    return s

def only(s, keep):
    F = s.F if keep is None else [f for f in s.F if keep[f].all()]
    used = np.unique([i for f in F for i in f])
    new = np.full(len(s.P), -1)
    new[used] = np.arange(len(used))
    return Sheet(s.P[used], [[int(new[i]) for i in f] for f in F], s.W[used])

def fall(s, over, larger, hold=None, frames=70, heavy=0.35, stiff=12, bend=0.4, gravity=1.0, gap=0.004, itself=True):
    """The cloth as it lies after a while. larger: how much it is cut larger than it starts; hold: 0..1 per point, how firmly it is kept in place."""
    for o in list(bpy.data.objects): bpy.data.objects.remove(o, do_unlink=True)
    b = over.object('body')
    b.modifiers.new('hit', 'COLLISION')
    b.collision.thickness_outer, b.collision.cloth_friction = gap, 12
    o = s.object()
    for p in o.data.polygons: p.use_smooth = True
    m = o.modifiers.new('cloth', 'CLOTH')
    c, k = m.settings, m.collision_settings
    c.quality, c.mass, c.air_damping = 8, heavy, 2
    c.tension_stiffness = c.compression_stiffness = stiff
    c.shear_stiffness, c.bending_stiffness = stiff * 0.5, bend
    c.effector_weights.gravity = gravity
    c.shrink_min = c.shrink_max = -larger
    if hold is not None:
        g = o.vertex_groups.new(name='pin')
        for i, w in enumerate(hold):
            if w > 0.01: g.add([i], float(w), 'ADD')
        c.vertex_group_mass, c.pin_stiffness = 'pin', 4
    k.collision_quality, k.distance_min, k.use_self_collision, k.self_distance_min = 4, gap, itself, 0.003
    sc = bpy.context.scene
    sc.frame_start, sc.frame_end = 1, frames
    m.point_cache.frame_start, m.point_cache.frame_end = 1, frames
    for f in range(1, frames + 1): sc.frame_set(f)
    P = np.empty(len(o.data.vertices) * 3)
    o.evaluated_get(bpy.context.evaluated_depsgraph_get()).data.vertices.foreach_get('co', P)
    P = flip(P.reshape(-1, 3))
    if not np.isfinite(P).all() or np.abs(P - s.P).max() > 1.2: raise SystemExit('the cloth flew away')
    return Sheet(P, s.F, s.W)

def finer(s, tags, times=1):
    """Rounds it off. tags: values per point that go along."""
    o = s.object()
    m = o.modifiers.new('fine', 'SUBSURF')
    m.levels = times
    for j in range(s.W.shape[1]):
        g = o.vertex_groups.new(name=str(j))
        for i in np.nonzero(s.W[:, j] > 1e-4)[0]: g.add([int(i)], float(s.W[i, j]), 'ADD')
    for j in range(tags.shape[1]):
        o.data.attributes.new('t%d' % j, 'FLOAT', 'POINT').data.foreach_set('value', tags[:, j].astype(np.float32))
    me = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    n = len(me.vertices)
    P = np.empty(n * 3)
    me.vertices.foreach_get('co', P)
    W = np.zeros((n, s.W.shape[1]))
    for v in me.vertices:
        for g in v.groups: W[v.index, g.group] = g.weight
    T = np.empty((n, tags.shape[1]))
    for j in range(tags.shape[1]):
        a = np.empty(n, np.float32)
        me.attributes['t%d' % j].data.foreach_get('value', a)
        T[:, j] = a
    out = Sheet(flip(P.reshape(-1, 3)), [list(p.vertices) for p in me.polygons], W / np.maximum(W.sum(1, keepdims=True), 1e-9))
    bpy.data.objects.remove(o, do_unlink=True)
    return out, T

def triangles(s, colour, on=None, wear=None):
    """Into a Cut. colour: one, or one per point (as light, not as the eye sees it)."""
    T = fan(s.F)
    if on is not None: T = T[on[T].all(1)]
    c = np.broadcast_to(np.asarray(colour, float), s.P.shape)
    C = np.concatenate([encode(np.clip(c, 0, 1)), (np.ones(len(s.P)) if wear is None else wear)[:, None]], 1)
    return Cut(s.P, s.normals(), T, C[T], s.W)

def bent(s):
    """How much the cloth folds outwards (+) or inwards (-) at each point: folds wear pale, creases keep dark."""
    N = s.normals()
    m = s.smooth(s.P, 2)
    return np.clip(((s.P - m) * N).sum(1) / 0.0022, -1, 1)
def worn(s, colour, pale=0.28):
    b = s.smooth(bent(s)[:, None], 1)[:, 0]
    g = np.array([noise.noise(V(p * 7)) for p in s.P])
    return np.asarray(colour) * (1 + pale * b + 0.10 * g)[:, None] + np.maximum(b, 0)[:, None] * pale * 0.03

class Skin:
    """What lies on a piece of cloth: follows it and bends with it."""
    def __init__(s, sheet):
        s.s, s.N = sheet, sheet.normals()
        s.tris = fan(sheet.F)
        s.tree = BVHTree.FromPolygons([V(p) for p in sheet.P], [tuple(map(int, t)) for t in s.tris])
    def drop(s, p, way=None):
        """The place on the cloth next to p, or first met from p along `way`: place, normal, shares."""
        hit = s.tree.ray_cast(V(p), V(way)) if way is not None else s.tree.find_nearest(V(p))
        if hit[0] is None: hit = s.tree.find_nearest(V(p))
        q, t = np.array(hit[0]), s.tris[hit[2]]
        a, b, c = s.s.P[t]
        M = np.stack([b - a, c - a], 1)
        uv = np.linalg.lstsq(M, q - a, rcond=None)[0]
        w = np.clip([1 - uv.sum(), uv[0], uv[1]], 0, 1)
        w /= w.sum()
        return q, unit(w @ s.N[t]), w @ s.s.W[t]
    def strip(s, name, points, wide, thick, colour, mat=FABRIC, step=0.008, lift=0.0, way=None, flat=True):
        """A band along a line on the cloth."""
        pts = np.array(points, float)
        l = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(pts, axis=0), axis=1))])
        k = max(3, int(l[-1] / step) + 1)
        t = np.linspace(0, l[-1], k)
        on = [s.drop(p, way) for p in np.stack([np.interp(t, l, pts[:, j]) for j in range(3)], 1)]
        q, n, w = (np.array([x[i] for x in on]) for i in range(3))
        d = unit(np.gradient(q, axis=0))
        n = unit(n - d * (n * d).sum(1, keepdims=True))
        x = np.cross(d, n)
        rows = []
        W_ = []
        for a, b in ((-1, 0), (-0.85, 1), (0.85, 1), (1, 0)):                       # across: edge, top, top, edge
            rows.append(q + x * a * wide / 2 + n * (lift + thick * b - 0.0015 * (b == 0)))
            W_.append(w)
        P, W = np.stack(rows, 1).reshape(-1, 3), np.stack(W_, 1).reshape(-1, w.shape[1])
        F = [[i * 4 + j, i * 4 + j + 1, i * 4 + j + 5, i * 4 + j + 4] for i in range(k - 1) for j in range(3)] + [[0, 1, 2, 3][::-1], [4 * k - 4 + j for j in range(4)]]
        sh = Sheet(P, F, W)
        g = sh.normals()
        if (g.reshape(k, 4, 3)[:, 1:3] * n[:, None]).sum() < 0: sh.F = [f[::-1] for f in sh.F]
        give(name, mat, hard(sh, colour))
    def patch(s, name, inside, thick, colour, mat=FABRIC, rim=0.004):
        """A piece of the same cloth once more on top, as pockets and patches are. inside: for points, how far they are within its outline (metres)."""
        d = inside(s.s.P)
        P, N, W, D, T, cut_ = list(s.s.P), list(s.N), list(s.s.W), list(d), [], {}
        def between(i, j):                                              # where the outline crosses an edge
            k = (min(i, j), max(i, j))
            if k not in cut_:
                t = D[i] / (D[i] - D[j])
                cut_[k] = len(P)
                for q in (P, N, W): q.append(q[i] * (1 - t) + q[j] * t)
                D.append(0.0)
            return cut_[k]
        for t in s.tris[(d[s.tris] > 0).any(1)]:
            ring = []
            for i, j in zip(t, np.roll(t, -1)):
                if D[i] > 0: ring.append(int(i))
                if (D[i] > 0) != (D[j] > 0): ring.append(between(int(i), int(j)))
            T += [[ring[0], ring[i], ring[i + 1]] for i in range(1, len(ring) - 1)]
        if not T: raise SystemExit('a patch of %s lies beside the cloth' % name)
        used, T = np.unique(np.array(T), return_inverse=True)
        T = T.reshape(-1, 3)
        P, N, W, d = np.array(P)[used], unit(np.array(N)[used]), np.array(W)[used], np.array(D)[used]
        sh = Sheet(P, T.tolist(), W)
        P = sh.smooth(P, 4, ease(0, rim * 2, d)[:, None])
        sh.P = P + N * (thick * ease(-rim * 0.2, rim, d) - 0.002 * (d < 1e-6))[:, None]
        give(name, mat, triangles(sh, worn(sh, colour, 0.2) * (1 - 0.35 * ease(rim * 2.2, rim * 1.2, d))[:, None]))

def hard(s, colour):
    """Flat faces with their own normals, for small hard things."""
    c = triangles(s, colour)
    g = unit(np.cross(c.P[c.T[:, 1]] - c.P[c.T[:, 0]], c.P[c.T[:, 2]] - c.P[c.T[:, 0]]))
    n = len(c.T)
    return Cut(c.P[c.T].reshape(-1, 3), np.repeat(g, 3, 0), np.arange(n * 3).reshape(-1, 3), c.C, c.W[c.T].reshape(n * 3, -1))

def block(name, where, x, y, size, colour, w, mat=FABRIC, soft=0.25):
    """A small bag or buckle at a place: x, y its axes, size its half sizes, w its shares."""
    x = unit(x)
    y = unit(np.asarray(y) - x * np.dot(x, y))
    z = np.cross(x, y)
    k = np.array([[a, b, c] for c in (-1, 1) for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1))], float)
    o = Sheet(k * np.asarray(size), [[0, 3, 2, 1], [4, 5, 6, 7], [0, 1, 5, 4], [1, 2, 6, 5], [2, 3, 7, 6], [3, 0, 4, 7]], np.ones((8, 1))).object()
    m = o.modifiers.new('b', 'BEVEL')
    m.width, m.segments = min(size) * soft * 2, 3
    me = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    P = np.empty(len(me.vertices) * 3)
    me.vertices.foreach_get('co', P)
    P = flip(P.reshape(-1, 3))
    P = np.asarray(where) + P[:, :1] * x + P[:, 1:2] * y + P[:, 2:] * z
    s = Sheet(P, [list(p.vertices) for p in me.polygons], np.repeat(np.asarray(w)[None], len(P), 0))
    bpy.data.objects.remove(o, do_unlink=True)
    give(name, mat, triangles_any(s, colour))

def triangles_any(s, colour):
    T = fan(s.F)
    return Cut(s.P, s.normals(), T, np.broadcast_to(np.array([*encode(colour), 1.0]), (*T.shape, 4)), s.W)

def round_the(line, around, rows, colour, name, mat=FABRIC, w=None, jitter=0.0):
    """Rings that follow a rim of the cloth: rows of (along, out). line: points in order; around: the axis the rim goes round."""
    c = line.mean(0)
    axis = unit(around)
    out_ = unit((line - c) - axis * ((line - c) @ axis)[:, None])
    P, W = [], []
    n = len(line)
    for j, (a, o) in enumerate(rows):
        wob = np.array([noise.noise(V(p * 30 + j * 5)) for p in line]) * jitter
        P.append(line + axis * (a + wob * 0.6)[:, None] + out_ * (o + wob)[:, None] if jitter else line + axis * a + out_ * o)
        W.append(w)
    F = [[j * n + i, j * n + (i + 1) % n, (j + 1) * n + (i + 1) % n, (j + 1) * n + i] for j in range(len(rows) - 1) for i in range(n)]
    s = Sheet(np.concatenate(P), F, np.concatenate(W))
    if (s.normals() * np.tile(out_, (len(rows), 1))).sum() < 0: s.F = [f[::-1] for f in s.F]
    give(name, mat, triangles(s, worn(s, colour, 0.15)))

SIDE = (('L', 1, '_l'), ('R', -1, '_r'))
def along_limb(P, a, b):
    """How far along from joint a to joint b, 0..1 and beyond."""
    d = at(b) - at(a)
    return (P - at(a)) @ d / d.dot(d)
def limb(s, bones): return s.W[:, [BONES.index(b) for b in bones]].sum(1)

body_ = body_sheet()
hands_ = limb(body_, ['hand_l', 'hand_r'])
arms_ = limb(body_, ['upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r'])
legs_ = limb(body_, ['thigh_l', 'calf_l', 'foot_l', 'ball_l', 'thigh_r', 'calf_r', 'foot_r', 'ball_r'])

def neckline(P, wide, deep):
    """Inside of the line where a collar begins: a round hole for the neck, drawn down in front."""
    return (P[:, 1] > np.interp(P[:, 2], [-0.03, 0.05], [1.478, 1.43])) & (np.hypot(P[:, 0], (P[:, 2] + 0.005) * 0.95) < wide) | (P[:, 2] > 0) & (P[:, 1] > 1.36) & (np.abs(P[:, 0]) < wide * 0.75 * ease(deep, 1.50, P[:, 1]))

def top(kind, colour, loose, larger, low, front, behind, pale, gravity=1.0):
    print(kind)
    P = body_.P
    wrist = np.maximum(along_limb(P, 'lowerarm_l', 'hand_l') * (P[:, 0] > 0), along_limb(P, 'lowerarm_r', 'hand_r') * (P[:, 0] < 0))
    s = only(body_, (P[:, 1] > np.where(arms_ > 0.5, -9, low)) & (legs_ < 0.97) & (hands_ < 0.6) & ~((arms_ > 0.5) & (wrist > 0.93)) & ~neckline(P, front, behind) & (limb(body_, ['head', 'neck_01']) < 0.9))
    arm = limb(s, ['upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r'])
    N = unit(s.smooth(s.normals(), 12))
    s.P = s.smooth(s.P, 3)
    for x in (1, -1):                                                   # the mesh of the body is knotted there; cloth is not
        s.P = s.smooth(s.P, 60, ease(0.065, 0.02, np.linalg.norm(s.P - [0.105 * x, 1.305, 0.10], axis=1))[:, None])
    s.P = s.P + N * (loose(s.P, arm) + 0.004)[:, None]
    hold = np.zeros(len(s.P))
    for r in s.rims(): hold[r] = 1
    hold = np.maximum(hold, s.smooth(hold[:, None], 3)[:, 0])
    f = fall(s, body_, larger, hold, gravity=gravity)
    f.W = f.smooth(f.W, 6)
    tag = np.stack([arm, along_limb(s.P, 'upperarm_l', 'lowerarm_l'), along_limb(s.P, 'upperarm_r', 'lowerarm_r'), along_limb(s.P, 'lowerarm_l', 'hand_l'), along_limb(s.P, 'lowerarm_r', 'hand_r')], 1)
    f, tag = finer(f, tag)
    return f, tag

def sleeves(s, tag, piece, colour, pale, rolled=None, cuff=None):
    """Cuts the sleeves off at the shoulder; another pair ends above the elbow, rolled up."""
    col = worn(s, colour, pale)
    in_arm = [(tag[:, 0] > 0.5) & (s.P[:, 0] * x > 0) for _, x, _ in SIDE]
    T = triangles(s, col)
    side = np.where(in_arm[0][T.T].sum(1) >= 2, 1, np.where(in_arm[1][T.T].sum(1) >= 2, 2, 0))
    give('Top:' + piece, FABRIC, T.keep(side == 0))
    skin = Skin(s)
    for i, (L, x, l) in enumerate(SIDE):
        give('Sleeve%s:%s' % (L, piece), FABRIC, T.keep(side == i + 1))
        along = at('lowerarm' + l) - at('upperarm' + l)
        if cuff:
            r = max((r for r in s.rims() if in_arm[i][r].all()), key=len)
            round_the(s.P[r], at('hand' + l) - at('lowerarm' + l), cuff, colour, 'Sleeve%s:%s' % (L, piece), w=s.W[r])
        if rolled:
            t = tag[:, 1 + i]
            end = 0.70
            on = t[T.T].max(1) < end
            give('Sleeve%s:%s' % (L, rolled), FABRIC, T.keep((side == i + 1) & on))
            # A ring where the sleeve is cut, and the roll over it.
            c, d = at('upperarm' + l) + along * (end - 0.03), unit(along)
            u = unit(np.cross(d, [0, 0, 1]))
            v = np.cross(d, u)
            ring, w = [], []
            for a in np.arange(44) * math.tau / 44:
                way = u * math.cos(a) + v * math.sin(a)
                q, _, ws = skin.drop(c + way * 0.14, -way)
                ring.append(q), w.append(ws)
            ring, w = np.array(ring), np.array(w)
            ring = c + unit(ring - c) * np.minimum(np.linalg.norm(ring - c, axis=1), 0.078)[:, None]
            rows = []
            for k in range(3):                                          # three turns, each over the last
                a0, o0 = 0.030 - k * 0.021, 0.003 + k * 0.0016
                rows += [(a0 - 0.002, o0 - 0.003), (a0, o0 + 0.004), (a0 - 0.006, o0 + 0.0072), (a0 - 0.014, o0 + 0.0068), (a0 - 0.0195, o0 + 0.003)]
            rows = [(0.024, -0.016)] + rows + [(-0.034, -0.002)]
            round_the(ring, d, rows, np.asarray(colour) * 1.25, 'Sleeve%s:%s' % (L, rolled), w=w, jitter=0.0035)
    return skin

# ---- a coverall for work: washed slate, patched, its sleeves long or rolled up

def collar(piece, skin, colour, high, flare, fold, gap, lining=None):
    """A collar that stands up from the neckline and falls over, open in front by `gap` radians."""
    n = 64
    a = np.linspace(gap, math.tau - gap, n)
    d = np.stack([np.sin(a), np.zeros(n), np.cos(a)], 1)
    rim = max((x for x in skin.s.rims() if skin.s.P[x][:, 1].mean() > 1.38 and np.ptp(skin.s.P[x][:, 0]) < 0.4), key=len)
    middle = skin.s.P[rim].mean(0)
    ring = []
    w = []
    for q in d:
        j = rim[(unit((skin.s.P[rim] - middle) * [1, 0, 1]) @ q).argmax()]
        ring.append(skin.s.P[j]), w.append(skin.s.W[j])
    ring = np.array(ring)
    for _ in range(6): ring[1:-1] = ring[1:-1] * 0.5 + (ring[:-2] + ring[2:]) * 0.25
    rows = [ring - d * 0.004 - [0, 0.006, 0], ring + [0, high * 0.5, 0] + d * flare * 0.4, ring + [0, high * 0.92, 0] + d * flare, ring + [0, high, 0] + d * (flare + 0.003)]
    wide = 0.75 + 0.5 * (np.cos(a) * 0.5 + 0.5) ** 2                     # longer points in front
    if fold:
        rows += [ring + [0, high * 0.97, 0] + d * (flare + 0.008), ring + np.stack([0 * a, high - fold * 0.5 * wide, 0 * a], 1) + d * (flare + 0.013), ring + np.stack([0 * a, high - fold * wide, 0 * a], 1) + d * (flare + 0.017 + 0.006 * np.cos(a)[:, None]),
                 ring + np.stack([0 * a, high - fold * wide + 0.002, 0 * a], 1) + d * (flare + 0.011)]
    else: rows += [ring + [0, high * 0.98, 0] + d * (flare + 0.007), ring + [0, high * 0.5, 0] + d * (flare * 0.4 + 0.007), ring - [0, 0.004, 0] + d * 0.005]
    k = len(rows)
    P = np.concatenate(rows)
    P += np.stack([np.zeros(len(P)), [0.0016 * noise.noise(V(p * 25)) for p in P], np.zeros(len(P))], 1)
    F = [[j * n + i, (j + 1) * n + i, (j + 1) * n + i + 1, j * n + i + 1] for j in range(k - 1) for i in range(n - 1)]
    F += [[j * n + e for j in range(k)][::1 if e else -1] for e in (0, n - 1)]
    W = np.tile(np.array(w), (k, 1))
    W[:, BONES.index('neck_01')] += 0.25 * np.repeat(np.minimum(np.arange(k) / 3, 1), n)
    W /= W.sum(1, keepdims=True)
    s = Sheet(P, F[:-2], W)
    if fold: s, _ = finer(s, np.zeros((len(P), 1)))
    give('Top:' + piece, FABRIC, triangles(s, worn(s, colour, 0.12)))

def oval(c, r, power=4):
    """For `patch`: inside a rounded rectangle; c its middle, r half sizes in x, y; only on the side z of the middle looks to."""
    c = np.asarray(c, float)
    def f(P):
        q = np.abs(P[:, :2] - c[:2]) / np.asarray(r)
        d = (1 - (q ** power).sum(1) ** (1 / power)) * min(r)
        return np.where((P[:, 2] - c[2]) * np.sign(c[2]) > 0, d, -1)
    return f
def on_limb(a, b, t, half, turn, wide, power=5):
    """The same on an arm or leg: t its middle along it, half its half length in metres, turn the side (from +x to +z, radians), wide in radians."""
    A, d = at(a), at(b) - at(a)
    l = np.linalg.norm(d)
    d = d / l
    x = unit(np.array([1.0, 0, 0]) - d * d[0])
    z = np.cross(x, d)
    if z[2] < 0: z = -z
    def f(P):
        q = P - A
        h, an = q @ d - t * l, np.arctan2(q @ z, q @ x) - turn
        an = (an + math.pi) % math.tau - math.pi
        far = np.linalg.norm(q - (q @ d)[:, None] * d, axis=1)
        return np.where(far < 0.16, (1 - ((np.abs(h) / half) ** power + (np.abs(an) / wide) ** power) ** (1 / power)) * min(half, wide * 0.08), -1)
    return f

def coverall():
    loose = lambda P, arm: 0.011 + 0.008 * arm + 0.010 * ease(1.25, 1.10, P[:, 1]) * (1 - arm)
    s, tag = top('work', SLATE, loose, 0.12, 1.015, 0.088, 1.425, 0.3)
    skin = sleeves(s, tag, 'work', SLATE, 0.34, rolled='work rolled', cuff=[(-0.030, 0.001), (-0.028, 0.005), (0.004, 0.004), (0.006, 0.0)])
    collar('work', skin, np.array(SLATE) * 1.05, 0.030, 0.010, 0.046, 0.30)
    skin.strip('Top:work', [(0, 1.415, 0.3), (0, 1.02, 0.3)], 0.026, 0.0022, np.array(SLATE) * 0.8, way=(0, 0, -1))
    skin.strip('Top:work', [(0, 1.412, 0.3), (0, 1.02, 0.3)], 0.005, 0.0016, (0.20, 0.18, 0.14), mat=LEATHER, lift=0.0022, way=(0, 0, -1), step=0.004)
    for x in (1, -1):
        skin.patch('Top:work', oval((0.088 * x, 1.335, 0.02), (0.050, 0.056), 8), 0.0045, np.array(SLATE) * 1.08)
        skin.patch('Top:work', oval((0.088 * x, 1.378, 0.02), (0.054, 0.021), 7), 0.0085, np.array(SLATE) * 0.92)
        q, n, w = skin.drop((0.088 * x, 1.368, 0.3), (0, 0, -1))
        block('Top:work', q + n * 0.009, (1, 0, 0), np.cross(n, (1, 0, 0)), (0.0055, 0.0055, 0.0015), (0.35, 0.30, 0.2), w, LEATHER, 0.4)
        skin.strip('Top:work', [(0.165 * x, 1.470, 0.03), (0.125 * x, 1.455, 0.09), (0.085 * x, 1.425, 0.15)], 0.004, 0.0022, np.array(SLATE) * 0.6, step=0.004)
    skin.strip('Top:work', [(-0.17, 1.415, -0.3), (0.17, 1.415, -0.3)], 0.004, 0.0022, np.array(SLATE) * 0.6, way=(0, 0, 1), step=0.006)
    # Her own marks: an ochre band on the right upper arm, a name strip.
    skin.strip('Top:work', [(-0.122, 1.412, 0.3), (-0.056, 1.412, 0.3)], 0.016, 0.0016, CREAM, way=(0, 0, -1))
    trousers('work', SLATE, 0.11, pale=0.34, cut='work cut')

def trousers(piece, colour, larger, pale, cut=None, stripe=None, slim=0.0):
    print(piece, 'trousers')
    P = body_.P
    s = only(body_, (P[:, 1] < 1.075) & (arms_ < 0.3) & (P[:, 1] > 0.235) & (hands_ < 0.1) & (limb(body_, ['foot_l', 'foot_r']) < 0.5))
    N = unit(s.smooth(s.normals(), 10))
    y = s.P[:, 1]
    out_ = (0.006 + 0.014 * ease(1.0, 0.85, y) + 0.010 * ease(0.62, 0.42, y) - 0.016 * ease(0.31, 0.25, y)) * (1 - slim) + 0.004
    s.P = s.smooth(s.P, 3) + N * out_[:, None]
    hold = np.zeros(len(y))
    for r in s.rims(): hold[r] = 1
    hold = np.maximum(hold, s.smooth(hold[:, None], 2)[:, 0])
    f = fall(s, body_, larger, hold, frames=80)
    f.W = f.smooth(f.W, 8)
    f, tag = finer(f, np.stack([y, along_limb(s.P, 'thigh_l', 'calf_l'), along_limb(s.P, 'thigh_r', 'calf_r')], 1))
    col = worn(f, colour, pale)
    mud = ease(0.46, 0.24, f.P[:, 1])[:, None] * np.array([0.5 + 0.5 * noise.noise(V(p * 12)) for p in f.P])[:, None]
    col = col * (1 - mud * 0.55) + np.array((0.17, 0.125, 0.085)) * mud * 0.55
    T = triangles(f, col)
    mid = f.P[T.T].mean(1)
    side = np.where(tag[T.T, 0].mean(1) > 0.86, 0, np.where(mid[:, 0] > 0, 1, 2))
    give('Trousers:' + piece, FABRIC, T.keep(side == 0))
    skin = Skin(f)
    for i, (L, x, l) in enumerate(SIDE):
        give('Leg%s:%s' % (L, piece), FABRIC, T.keep(side == i + 1))
        names = ['Leg%s:%s' % (L, piece)]
        if cut:
            end = 0.80
            give('Leg%s:%s' % (L, cut), FABRIC, T.keep((side == i + 1) & (tag[T.T, 1 + i].max(1) < end)))
            d = unit(at('calf' + l) - at('thigh' + l))
            c = at('thigh' + l) + d * np.linalg.norm(at('calf' + l) - at('thigh' + l)) * (end - 0.02)
            u = unit(np.cross(d, [0, 0, 1])); v = np.cross(d, u)
            on = [skin.drop(c + (u * math.cos(a) + v * math.sin(a)) * 0.118, -(u * math.cos(a) + v * math.sin(a))) for a in np.arange(52) * math.tau / 52]
            ring, w = np.array([o[0] for o in on]), np.array([o[2] for o in on])
            ring = c + unit(ring - c) * np.clip(np.linalg.norm(ring - c, axis=1), 0.06, 0.102)[:, None]
            round_the(ring, d, [(0.028, -0.014), (0.030, -0.003), (0.027, 0.006), (0.012, 0.0085), (-0.006, 0.0075), (-0.013, 0.004), (-0.014, -0.003)], np.asarray(colour) * 1.2, 'Leg%s:%s' % (L, cut), w=w, jitter=0.003)
            names.append('Leg%s:%s' % (L, cut))
        for n in names:
            if piece == 'work':                                         # a pocket on the thigh, a pad on the knee: the left one was torn once
                turn = 0.25 if x > 0 else math.pi - 0.25
                skin.patch(n, on_limb('thigh' + l, 'calf' + l, 0.42, 0.070, turn, 0.62), 0.008, np.array(colour) * 1.05)
                skin.patch(n, on_limb('thigh' + l, 'calf' + l, 0.28, 0.022, turn, 0.66), 0.012, np.array(colour) * 0.9)
                if n == names[0]: skin.patch(n, on_limb('thigh' + l, 'calf' + l, 1.03, 0.085, math.pi / 2, 0.85, 3), 0.007, TAN if x > 0 else np.array(colour) * 0.62, LEATHER if x > 0 else FABRIC)
            if stripe is not None and n == names[0]:
                a, b, c = at('thigh' + l), at('calf' + l), at('foot' + l)
                o = np.array([0.2 * x, 0, 0])
                skin.strip(n, [a + o + [0, 0.02, 0], a + (b - a) * 0.5 + o, b + o, b + (c - b) * 0.45 + o], 0.013, 0.0012, stripe, way=(-x, 0, 0))
    if piece == 'work': belt('Trousers:work', skin, BROWN, True)

def belt(name, skin, colour, bags):
    a = np.linspace(0, math.tau, 61)
    y = 1.048
    pts = []
    for t in a:
        d = np.array([math.sin(t), 0, math.cos(t)])
        pts.append(skin.drop(np.array([0, y - 0.008 * math.cos(t), -0.01]) + d * 0.30, -d)[0])
    pts = np.array(pts)
    for _ in range(3): pts[1:-1] = pts[1:-1] * 0.5 + (pts[:-2] + pts[2:]) * 0.25
    skin.strip(name, pts, 0.042, 0.0125, colour, LEATHER)
    q, n, w = skin.drop((0, y, 0.3), (0, 0, -1))
    block(name, q + n * 0.014, (1, 0, 0), (0, 1, 0), (0.027, 0.023, 0.004), SILVER * 0.8, w, LEATHER, 0.3)
    if not bags: return
    for t, size, c in ((1.15, (0.034, 0.046, 0.019), BROWN), (1.95, (0.040, 0.050, 0.022), np.array(TAN) * 0.55), (-1.75, (0.045, 0.058, 0.024), BROWN), (-2.5, (0.030, 0.040, 0.018), np.array(TAN) * 0.55)):
        d = np.array([math.sin(t), 0, math.cos(t)])
        q, n, w = skin.drop(np.array([0, y - 0.035, -0.01]) + d * 0.32, -d)
        n = unit(n * [1, 0, 1])
        x = np.cross((0, 1, 0), n)
        block(name, q + n * (size[2] + 0.010), x, (0, 1, 0), size, c, w, LEATHER, 0.3)
        block(name, q + n * (size[2] + 0.013) + [0, size[1] * 0.55, 0], x, (0, 1, 0), (size[0] * 1.06, size[1] * 0.46, size[2] * 1.06), np.asarray(c) * 1.25, w, LEATHER, 0.3)
        block(name, q + n * (size[2] * 2 + 0.016) + [0, size[1] * 0.22, 0], x, (0, 1, 0), (0.006, 0.009, 0.002), SILVER * 0.7, w, LEATHER, 0.4)
    # A rag out of a back pocket.
    d = unit(np.array([-0.45, 0, -1.0]))
    q, n, w = skin.drop(np.array([0, 0.985, -0.01]) + d * 0.32, -d)
    x = np.cross((0, 1, 0), unit(n * [1, 0, 1]))
    g = []
    for j in range(13):
        for i in range(9):
            u_, v_ = i / 8 - 0.5, j / 12
            g.append(q + n * (0.010 + 0.007 * math.sin(i * 1.9 + j * 0.25) + 0.010 * v_) + x * u_ * (0.045 + 0.030 * v_) + np.array([0, 0.018 - 0.135 * v_ - 0.016 * abs(u_), 0]))
    s = Sheet(np.array(g), [[j * 9 + i, (j + 1) * 9 + i, (j + 1) * 9 + i + 1, j * 9 + i + 1] for j in range(12) for i in range(8)], np.repeat(w[None], len(g), 0))
    give(name, FABRIC, triangles(s, worn(s, (0.42, 0.13, 0.07), 0.15)))

# ---- the Federation: navy cloth, silver yoke, the mark of three arcs on the shoulder

def arcs(name, skin, middle, way, up, r, colour):
    """Three equal arcs round an open middle: the three worlds."""
    way = unit(way)
    x = unit(np.cross(up, way)); y = np.cross(way, x)
    for k in range(3):
        a = np.linspace(0.16, math.tau / 3 - 0.16, 12) + k * math.tau / 3 + math.pi / 2
        skin.strip(name, [np.asarray(middle) + (x * math.cos(t) + y * math.sin(t)) * r for t in a], r * 0.30, 0.0016, colour, LEATHER, way=-way, step=0.004, lift=0.0015)

def uniform():
    loose = lambda P, arm: 0.013 + 0.003 * arm + 0.010 * ease(1.15, 0.95, P[:, 1]) * (1 - arm)
    s, tag = top('uniform', NAVY, loose, 0.030, 0.925, 0.080, 1.475, 0.14)
    skin = sleeves(s, tag, 'uniform', NAVY, 0.16, cuff=[(-0.004, 0.0), (-0.004, 0.004), (0.004, 0.004), (0.005, 0.0)])
    collar('uniform', skin, NAVY, 0.050, 0.006, 0, 0.10)
    # A yoke over the shoulders: one line for the police, the cloth above it paler.
    for z, w_ in ((0.3, (0, 0, -1)), (-0.3, (0, 0, 1))):
        y = 1.405 if z > 0 else 1.415
        skin.strip('Top:uniform', [(-0.165, y + 0.030, z), (-0.10, y, z), (0, y - 0.016, z), (0.10, y, z), (0.165, y + 0.030, z)], 0.011, 0.0018, SILVER, LEATHER, way=w_)
    skin.strip('Top:uniform', [(0.030, 1.455, 0.3), (0.030, 0.94, 0.3)], 0.008, 0.0016, SILVER * 0.8, LEATHER, way=(0, 0, -1))
    for x in (1, -1):
        skin.patch('Top:uniform', oval((0.085 * x, 1.030, 0.02), (0.050, 0.016), 8), 0.005, NAVY * 0.85)
        skin.patch('Top:uniform', oval((0.090 * x, 1.330, 0.02), (0.044, 0.013), 8), 0.004, NAVY * 0.85)
    skin.strip('Top:uniform', [(-0.118, 1.352, 0.3), (-0.058, 1.352, 0.3)], 0.014, 0.0022, SILVER, LEATHER, way=(0, 0, -1))
    belt('Top:uniform', skin, BLACK, False)
    for i, (L, x, l) in enumerate(SIDE):
        a, b, c = at('upperarm' + l), at('lowerarm' + l), at('hand' + l)
        d = unit(b - a)
        o = unit(np.array([x, 0.75, 0]) - d * np.dot(d, [x, 0.75, 0]))
        arcs('Sleeve%s:uniform' % L, skin, a + (b - a) * 0.36 + o * 0.15, o, -d, 0.027, SILVER)
        e = unit(c - b)
        u = unit(np.cross(e, [0, 1, 0])); v = np.cross(e, u)
        for t in (0.80,):
            m = b + (c - b) * t
            skin.strip('Sleeve%s:uniform' % L, [skin.drop(m + (u * math.cos(q) + v * math.sin(q)) * 0.10, -(u * math.cos(q) + v * math.sin(q)))[0] for q in np.linspace(0, math.tau, 37)], 0.008, 0.0016, SILVER, LEATHER)
    trousers('uniform', NAVY, 0.035, pale=0.14, stripe=SILVER * 0.9, slim=0.35)

# ---- a wrap: a faded square with a red border, thrown over the shoulders; it falls on a body whose arms hang down

def wrap():
    print('wrap')
    turn = {}
    R = lambda a: np.array([[math.cos(a), -math.sin(a), 0], [math.sin(a), math.cos(a), 0], [0, 0, 1.0]])
    def move(bones_W, P, undo=False):
        M = np.zeros((len(BONES), 3, 4))
        for i, b in enumerate(BONES):
            r = np.eye(3)
            side = b[-2:]
            if b.split('_')[0] in ('upperarm', 'lowerarm', 'hand') and side in ('_l', '_r'): r = R(-0.58 if side == '_l' else 0.58)
            o = at('upperarm' + side) if side in ('_l', '_r') and r[0, 1] else np.zeros(3)
            M[i, :, :3], M[i, :, 3] = r, o - r @ o
        m = np.einsum('nb,bij->nij', bones_W, M)
        if undo: return np.linalg.solve(m[:, :, :3], (P - m[:, :, 3])[..., None])[..., 0]
        return np.einsum('nij,nj->ni', m[:, :, :3], P) + m[:, :, 3]
    low = Sheet(move(body_.W, body_.P), body_.F, body_.W)
    thick = Sheet(low.P + unit(low.smooth(low.normals(), 4)) * 0.022 * (limb(low, ['head', 'neck_01'])[:, None] < 0.5), low.F, low.W)      # room for what is worn below
    thick = only(thick, (limb(low, ['head']) < 0.5))
    n, half = 92, 0.70
    g = np.linspace(-half, half, n)
    X, Z = np.meshgrid(g, g, indexing='ij')
    a = math.radians(38)                                                # a corner hangs in front of the left leg
    q = np.stack([X * math.cos(a) - Z * math.sin(a), X * math.sin(a) + Z * math.cos(a)], -1).reshape(-1, 2) + [0.03, 0.05]
    far = np.hypot(q[:, 0] / 0.100, (q[:, 1] - 0.002) / 0.105)                  # the hole for the head
    push = np.maximum(1, 1 + 0.55 * np.exp(-((far - 1) / 0.5) ** 2))
    keep = far > 1
    P = np.stack([q[:, 0], 1.515 - 0.35 * np.maximum(np.hypot(q[:, 0], q[:, 1]) - 0.1, 0), q[:, 1]], 1)
    F = [[i * n + j, i * n + j + 1, (i + 1) * n + j + 1, (i + 1) * n + j] for i in range(n - 1) for j in range(n - 1)]
    flat = np.stack([X.ravel(), Z.ravel()], 1)
    s = Sheet(np.concatenate([P, flat, np.zeros((len(P), 1))], 1), F, np.zeros((len(P), 1)))
    s = only(s, keep)
    flat = s.P[:, 3:5]
    s = Sheet(s.P[:, :3], s.F, np.zeros((len(s.P), len(BONES))))
    if s.normals()[:, 1].mean() < 0: s.F = [f[::-1] for f in s.F]
    hold = np.zeros(len(s.P))
    near = min(s.rims(), key=len)                                       # the hole: it lies round the neck and does not slide
    hold[near] = 1
    f = fall(s, thick, 0.0, hold, frames=130, heavy=0.45, stiff=20, bend=0.9, gap=0.006)
    # It goes with what is below it; what hangs free goes with the hips and the back.
    tree = BVHTree.FromPolygons([V(p) for p in low.P], low.F)
    W = np.zeros((len(f.P), len(BONES)))
    for i, p in enumerate(f.P):
        hit, _, j, dist = tree.find_nearest(V(p))
        w = low.W[low.F[j]].mean(0)
        free = ease(0.03, 0.16, dist)
        hang = np.zeros(len(BONES)); hang[BONES.index('spine_02')] = 0.5; hang[BONES.index('spine_01')] = 0.5
        for b in ('hand_l', 'hand_r'): w[BONES.index('lowerarm' + b[-2:])] += w[BONES.index(b)]; w[BONES.index(b)] = 0
        for b in ('thigh', 'calf'):
            for l in ('_l', '_r'): w[BONES.index('pelvis')] += w[BONES.index(b + l)] * 0.65; w[BONES.index(b + l)] *= 0.35
        W[i] = w * (1 - 0.6 * free) + hang * 0.6 * free
    f.W = W
    f.W = f.smooth(W, 25)
    f.W /= f.W.sum(1, keepdims=True)
    f, tag = finer(f, flat)
    edge = half - np.abs(tag).max(1)
    col = worn(f, GREEN, 0.22)
    col = np.where(((edge > 0.028) & (edge < 0.052))[:, None], np.array(STITCH), col)
    f.P = move(f.W, f.P, True)
    thread = ((edge > 0.066) & (edge < 0.072)) & (np.sin((tag[:, 0] + tag[:, 1]) * 330) > 0)
    col = np.where(thread[:, None], np.array(STITCH), col)
    give('Wrap:grower', FABRIC, triangles(f, col))
    # Its neck: the cloth rolled over itself, as a scarf lies.
    skin = Skin(f)
    r = max((r for r in f.rims() if f.P[r][:, 1].mean() > 1.35 and np.ptp(f.P[r][:, 0]) < 0.35), key=len)
    line = f.P[r]
    for _ in range(6): line = line * 0.5 + (np.roll(line, 1, 0) + np.roll(line, -1, 0)) * 0.25
    round_the(line, (0, 1, 0.15), [(-0.012, 0.004), (-0.012, 0.020), (0.004, 0.030), (0.024, 0.024), (0.034, 0.008), (0.030, -0.008), (0.012, -0.012), (-0.006, -0.008)], np.array(GREEN) * 0.95, 'Wrap:grower', w=f.W[r], jitter=0.010)
    q, n_, w = skin.drop((0.13, 1.42, 0.3), (0, 0, -1))                 # a pin holds it on the left
    block('Wrap:grower', q + n_ * 0.006, (1, 0.3, 0), np.cross(n_, (1, 0.3, 0)), (0.026, 0.006, 0.004), (0.50, 0.34, 0.12), w, LEATHER, 0.45)

# ---- boots, laced

def boots():
    print('boots')
    for L, x, l in SIDE:
        P = body_.P
        s = only(body_, (limb(body_, ['calf' + l, 'foot' + l, 'ball' + l]) > 0.6) & (P[:, 1] < 0.285))
        N = unit(s.smooth(s.normals(), 8))
        s.P = s.P + N * 0.006
        o = s.object()
        m = o.modifiers.new('solid', 'SOLIDIFY'); m.thickness, m.offset = 0.022, -1
        m = o.modifiers.new('one', 'REMESH'); m.mode, m.voxel_size = 'VOXEL', 0.0052
        me = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
        Q = np.empty(len(me.vertices) * 3)
        me.vertices.foreach_get('co', Q)
        tree = BVHTree.FromPolygons([V(p) for p in s.P], s.F)
        Q = flip(Q.reshape(-1, 3))
        w = np.zeros((len(Q), len(BONES)))
        for i, q in enumerate(Q):
            _, _, j, _ = tree.find_nearest(V(q))
            w[i] = s.W[s.F[j]].mean(0)
        b = Sheet(Q, [list(p.vertices) for p in me.polygons], w)
        bpy.data.objects.remove(o, do_unlink=True)
        toe = ease(0.05, 0.11, b.P[:, 2])[:, None]
        b.P = b.smooth(b.P, 26, 0.25 + 0.75 * toe)
        b.W = b.smooth(b.W, 10)
        b.P = b.P + b.normals() * (0.003 + 0.006 * toe)
        b.P[:, 1] = np.maximum(b.P[:, 1], 0.012)
        y, z = b.P[:, 1], b.P[:, 2]
        crease = np.array([noise.noise(V((p[0] * 9, p[1] * 26, p[2] * 9))) for p in b.P]) * ease(0.07, 0.13, y) * 0.0035
        b.P += b.normals() * crease[:, None]
        cap = (z > 0.115 + 0.4 * np.maximum(y - 0.05, 0)) | (y < 0.030) | ((z < -0.028) & (y < 0.085))
        for kind, col in (('boot', BROWN), ('uniform boot', BLACK)):
            c = worn(b, col, 0.3)
            c = np.where(cap[:, None], np.array(BLACK) * 1.1, c)
            c = np.where((y > 0.262)[:, None], np.array(OCHRE if kind == 'boot' else BLACK) * (0.8 if kind == 'boot' else 1.4), c)       # the sock over its rim
            dust = (ease(0.16, 0.0, y) * (0.6 + 0.6 * np.array([noise.noise(V(p * 15)) for p in b.P])) * (0.6 if kind == 'boot' else 0.2))[:, None]
            c = c * (1 - dust) + np.array((0.17, 0.125, 0.085)) * dust
            name = 'Foot%s:%s' % (L, kind)
            give(name, LEATHER, triangles(b, c))
            skin = Skin(b)
            m = at('foot' + l)
            for k in range(9):                                          # laces up the front
                h = 0.085 + k * 0.0185
                f = 0.2 if h > 0.11 else 0.3
                pts = []
                for t in (-1, -0.5, 0, 0.5, 1):
                    o_ = np.array([m[0] + t * 0.019, h + (0.006 * t if k % 2 else -0.006 * t), f])
                    way = unit([0, -0.75 if h < 0.11 else 0, -1])
                    pts.append(skin.drop(o_ - way * 0.0 + (np.array([0, 0.22, 0]) if h < 0.11 else 0), way)[0])
                skin.strip(name, pts, 0.0048, 0.003, CREAM if kind == 'boot' else np.array(BLACK) * 1.8, FABRIC, step=0.006)
            # The sole: the outline of the foot, drawn out downwards.
            low = b.P[y < 0.045]
            c2 = np.array([m[0], 0, 0.07])
            flat_ = [(q[0] - c2[0], q[2] - c2[2]) for q in low]
            from mathutils.geometry import convex_hull_2d
            h_ = np.array([flat_[i] for i in convex_hull_2d(flat_)])
            a = np.arange(56) * math.tau / 56
            D = np.stack([np.sin(a), 0 * a, np.cos(a)], 1)
            line = []
            for d in D[:, [0, 2]]:                                      # how far the outline is in every direction
                far = 0
                for p, q in zip(h_, np.roll(h_, -1, 0)):
                    M = np.array([d, p - q]).T
                    if abs(np.linalg.det(M)) < 1e-9: continue
                    t, u = np.linalg.solve(M, p)
                    if t > 0 and -1e-6 <= u <= 1 + 1e-6: far = max(far, t)
                line.append(far)
            line = np.array(line)
            rows, W_ = [], []
            for h, g in ((0.030, -0.004), (0.029, 0.002), (0.015, 0.003), (0.0145, 0.0005), (0.002, 0.0015), (0.0, -0.004)):
                rows.append(c2 + D * (line + g)[:, None] + [0, h, 0])
            R_ = np.concatenate(rows)
            F = [[j * 56 + i, (j + 1) * 56 + i, (j + 1) * 56 + (i + 1) % 56, j * 56 + (i + 1) % 56] for j in range(5) for i in range(56)] + [[5 * 56 + i for i in range(56)][::-1]]
            ball = ease(at('ball' + l)[2] - 0.02, at('ball' + l)[2] + 0.02, R_[:, 2])
            w = np.zeros((len(R_), len(BONES)))
            w[:, BONES.index('foot' + l)], w[:, BONES.index('ball' + l)] = 1 - ball, ball
            sh = Sheet(R_, F, w)
            if (sh.normals()[:56 * 5] * np.tile(D, (5, 1))).sum() < 0: sh.F = [f[::-1] for f in sh.F]
            give(name, LEATHER, triangles_any(sh, (0.020, 0.019, 0.018)))

coverall()
uniform()
wrap()
boots()
