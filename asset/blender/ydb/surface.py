"""Bespoke surfaces from explicit cross-sections, for visually important manufactured shapes.

A Section is a row of K key points at one station (a distance along the loft axis), each with a sharpness 0..1:
  0  the curve passes smoothly (centripetal Catmull-Rom tangent)
  1  a crease: the tangent vanishes at the key, so the curve turns a corner there
  between: a partly rounded edge (the tangent is scaled by 1 - sharpness)
Every section of a loft has the same K, and each span between keys gets the same number of samples, so rows line up
key to key and a crease runs along the whole loft. Sharpness is interpolated along the stations, which is how an
angular chine fades into a curved surface without a seam.

  Section(points, sharp=0, closed=False)            points: (K, 3) in the loft's local frame (u, v, station)
  Guide(key, points)                                 a curve [(station, u, v), ...] that a key follows exactly between sections
  loft(name, sections, stations=None, span_samples=6, between=4, axis='y', mirror_x=False, tip=None, guides=(),
       interpolate='smooth', cap_end=False, collection=None) -> bpy object
      sections sorted by station; `between` rows are interpolated between neighbouring sections (Catmull-Rom across
      stations, or 'linear'). mirror_x: sections give the x >= 0 half from the bottom centre-line to the top one; the
      mirror is made and welded on x = 0. tip=(u, v, station) closes the first row to a point (a nose).
      The object gets vertex groups key.<k> for every key line, edge creases (crease_edge attribute) and sharp edges
      where sharpness > 0.5, and the custom property yd_loft with the input, so it can be rebuilt or inspected.
  sweep(name, profile, path, closed_profile=True, up=(0, 0, 1)) -> bpy object     a profile (M, 2) along a path (N, 3)
  coons(name, bottom, top, left, right) -> bpy object                               a bilinear Coons patch from four curves
  grid_mesh(name, rows, closed=False, collection=None) -> bpy object                 any (R, C, 3) grid, quads

Local frame for loft: axis 'y' (default) means u = x, v = z, station = y in Blender, i.e. a fuselage along +Y.
"""
import json
import numpy as np


class Section:
    def __init__(self, points, sharp=0.0, station=None):
        p = np.asarray(points, float)
        if p.ndim != 2 or p.shape[1] not in (2, 3): raise ValueError('section points: (K, 2) or (K, 3)')
        if p.shape[1] == 2:
            if station is None: raise ValueError('2-D section points need a station')
            p = np.column_stack([p, np.full(len(p), float(station))])
        self.p = p
        self.sharp = np.broadcast_to(np.asarray(sharp, float), (len(p),)).copy()
        self.station = float(p[:, 2].mean() if station is None else station)

    def to_json(self): return dict(points=self.p.round(6).tolist(), sharp=self.sharp.round(4).tolist(), station=self.station)


class Guide:
    def __init__(self, key, points):
        self.key = int(key)
        self.pts = np.asarray(points, float)            # (station, u, v)
        if self.pts.ndim != 2 or self.pts.shape[1] != 3: raise ValueError('guide points: [(station, u, v), ...]')
        self.pts = self.pts[np.argsort(self.pts[:, 0])]

    def at(self, s):
        return np.array([_cr1(self.pts[:, 0], self.pts[:, i], s) for i in (1, 2)])


def _cr1(xs, ys, x):
    """Catmull-Rom through (xs, ys) at x (monotone xs), clamped at the ends."""
    if x <= xs[0]: return ys[0]
    if x >= xs[-1]: return ys[-1]
    i = int(np.searchsorted(xs, x) - 1)
    t = (x - xs[i]) / (xs[i + 1] - xs[i])
    p0 = ys[i - 1] if i > 0 else 2 * ys[i] - ys[i + 1]
    p3 = ys[i + 2] if i + 2 < len(ys) else 2 * ys[i + 1] - ys[i]
    p1, p2 = ys[i], ys[i + 1]
    return 0.5 * (2 * p1 + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (-p0 + 3 * p1 - 3 * p2 + p3) * t ** 3)


def _hermite(p0, p1, m0, m1, t):
    t = t[:, None]
    h00, h10, h01, h11 = 2 * t ** 3 - 3 * t ** 2 + 1, t ** 3 - 2 * t ** 2 + t, -2 * t ** 3 + 3 * t ** 2, t ** 3 - t ** 2
    return h00 * p0 + h10 * m0 + h01 * p1 + h11 * m1


def curve(keys, sharp, n, closed=False):
    """Keys (K, D) with sharpness (K,) -> (spans * n + (0 if closed else 1), D) samples, keys exactly on samples."""
    K = len(keys)
    spans = K if closed else K - 1
    tang = np.zeros_like(keys)
    for i in range(K):
        a = keys[(i - 1) % K] if (closed or i > 0) else keys[i]
        b = keys[(i + 1) % K] if (closed or i < K - 1) else keys[i]
        tang[i] = 0.5 * (b - a) * (1 - sharp[i])
    t = np.arange(n) / n
    rows = [_hermite(keys[i], keys[(i + 1) % K], tang[i], tang[(i + 1) % K], t) for i in range(spans)]
    out = np.concatenate(rows)
    return out if closed else np.vstack([out, keys[-1:]])


def _row_at(sections, guides, s, interpolate):
    """Key points and sharpness at station s, from the sections (and guides that override keys)."""
    st = np.array([x.station for x in sections])
    K = len(sections[0].p)
    keys = np.zeros((K, 3)); sh = np.zeros(K)
    for k in range(K):
        for c in (0, 1):
            ys = np.array([x.p[k, c] for x in sections])
            keys[k, c] = _cr1(st, ys, s) if interpolate == 'smooth' else np.interp(s, st, ys)
        sh[k] = np.clip(np.interp(s, st, [x.sharp[k] for x in sections]), 0, 1)
    keys[:, 2] = s
    for g in guides: keys[g.key, :2] = g.at(s)
    return keys, sh


def _bpy():
    import bpy, bmesh
    return bpy, bmesh


def grid_mesh(name, rows, closed=False, collection=None, tip=None, crease=None, sharp_cols=(), groups=None, outward=True):
    """rows (R, C, 3) Blender coordinates -> mesh object of quads (and a fan to `tip` before row 0)."""
    bpy, bmesh = _bpy()
    R, C = rows.shape[:2]
    verts = rows.reshape(-1, 3).tolist()
    faces = []
    cols = C if closed else C - 1
    for r in range(R - 1):
        for c in range(cols):
            a, b = r * C + c, r * C + (c + 1) % C
            faces.append((a, b, b + C, a + C))
    if tip is not None:
        # the tip closes whichever end row it is nearer to
        t = np.asarray(tip, float)
        r0 = 0 if np.linalg.norm(rows[0].mean(0) - t) <= np.linalg.norm(rows[-1].mean(0) - t) else R - 1
        ti = len(verts); verts.append(list(tip))
        for c in range(cols):
            a, b = r0 * C + c, r0 * C + (c + 1) % C
            faces.append((ti, b, a) if r0 == 0 else (ti, a, b))
    if closed and outward:
        # Wind every face so its normal points away from the loft's axis line (each row's centre), the outside.
        P = np.asarray(verts, float)
        centre = rows.reshape(R, C, 3).mean(1)
        score = 0.0
        for f in faces[:cols * (R - 1)]:
            q = P[list(f)]
            n = np.cross(q[1] - q[0], q[3] - q[0])
            r = f[0] // C
            score += float(n @ (q.mean(0) - centre[min(r, R - 1)]))
        if score < 0: faces = [tuple(reversed(f)) for f in faces]
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    me.validate(); me.update()
    ob = bpy.data.objects.new(name, me)
    (collection or bpy.context.scene.collection).objects.link(ob)
    for p in me.polygons: p.use_smooth = True
    if crease is not None or sharp_cols:
        bm = bmesh.new(); bm.from_mesh(me)
        bm.verts.ensure_lookup_table()
        layer = bm.edges.layers.float.get('crease_edge') or bm.edges.layers.float.new('crease_edge')
        for e in bm.edges:
            a, b = e.verts[0].index, e.verts[1].index
            if a >= R * C or b >= R * C: continue
            ca, cb = a % C, b % C
            if ca == cb and crease is not None:          # an edge along the loft, on key column ca
                v = float(max(crease[a // C, ca], crease[b // C, cb]))
                e[layer] = v
                if v > 0.5: e.smooth = False
        bm.to_mesh(me); bm.free()
    if groups:
        for gname, col in groups.items():
            vg = ob.vertex_groups.new(name=gname)
            vg.add([r * C + col for r in range(R)], 1.0, 'REPLACE')
    return ob


def loft(name, sections, stations=None, span_samples=6, between=4, axis='y', mirror_x=False, tip=None, guides=(),
         interpolate='smooth', closed=False, collection=None, flip=False):
    sections = sorted(sections, key=lambda x: x.station)
    K = len(sections[0].p)
    if any(len(x.p) != K for x in sections): raise ValueError('every section needs the same number of keys (%d)' % K)
    st = [x.station for x in sections]
    if stations is None:
        stations = []
        for i in range(len(st) - 1):
            stations += list(np.linspace(st[i], st[i + 1], between + 1, endpoint=False))
        stations.append(st[-1])
    rows, sharp = [], []
    for s in stations:
        keys, sh = _row_at(sections, guides, s, interpolate)
        pts = curve(keys, sh, span_samples, closed=closed)
        rows.append(pts)
        sharp.append(_per_sample(sh, span_samples, closed))
    rows = np.array(rows); sharp = np.array(sharp)
    key_cols = {k: k * span_samples for k in range(K)}
    if mirror_x:
        # the half runs bottom centre-line (key 0) to top centre-line (key K-1): mirror and close the ring
        half = rows.shape[1]
        m = rows[:, -2:0:-1].copy(); m[..., 0] *= -1
        rows = np.concatenate([rows, m], 1)
        sharp = np.concatenate([sharp, sharp[:, -2:0:-1]], 1)
        rows[:, 0, 0] = 0; rows[:, half - 1, 0] = 0
        closed = True
        for k in range(1, K - 1): key_cols['%d_m' % k] = rows.shape[1] - k * span_samples
    if flip: rows = rows[:, ::-1]; sharp = sharp[:, ::-1]
    order = {'y': (0, 2, 1), 'x': (2, 0, 1), 'z': (0, 1, 2)}[axis]        # local (u, v, s) -> Blender xyz positions
    B = np.zeros_like(rows)
    B[..., order[0]], B[..., order[1]], B[..., order[2]] = rows[..., 0], rows[..., 1], rows[..., 2]
    tipB = None
    if tip is not None:
        t = np.zeros(3); t[order[0]], t[order[1]], t[order[2]] = tip
        tipB = t
    ob = grid_mesh(name, B, closed=closed, collection=collection, tip=tipB, crease=sharp,
                   groups={'key.%s' % k: c for k, c in key_cols.items() if c < B.shape[1]})
    ob['yd_loft'] = json.dumps(dict(sections=[x.to_json() for x in sections], guides=[dict(key=g.key, points=g.pts.tolist()) for g in guides],
                                    span_samples=span_samples, between=between, axis=axis, mirror_x=mirror_x, tip=tip, interpolate=interpolate))
    return ob


def _per_sample(sh, n, closed):
    """Sharpness of each sample: the key's own value on key samples, 0 on samples between keys."""
    K = len(sh)
    spans = K if closed else K - 1
    out = np.zeros(spans * n + (0 if closed else 1))
    for k in range(K):
        i = k * n
        if i < len(out): out[i] = sh[k]
    return out


def sweep(name, profile, path, closed_profile=True, up=(0, 0, 1), collection=None, cap=False):
    """profile (M, 2) in the plane normal to the path (x: side, y: up); path (N, 3). Parallel-transport frames."""
    prof = np.asarray(profile, float); path = np.asarray(path, float)
    T = np.gradient(path, axis=0); T /= np.linalg.norm(T, axis=1, keepdims=True)
    u = np.asarray(up, float)
    if abs(T[0] @ u) > 0.95: u = np.array([1.0, 0, 0])
    side = np.cross(T[0], u); side /= np.linalg.norm(side)
    rows = []
    for i in range(len(path)):
        if i:
            side = side - T[i] * (side @ T[i]); side /= np.linalg.norm(side)
        upv = np.cross(side, T[i])
        rows.append(path[i] + prof[:, :1] * side + prof[:, 1:2] * upv)
    ob = grid_mesh(name, np.array(rows), closed=closed_profile, collection=collection)
    if cap and closed_profile:
        bpy, bmesh = _bpy()
        bm = bmesh.new(); bm.from_mesh(ob.data)
        bmesh.ops.holes_fill(bm, edges=[e for e in bm.edges if e.is_boundary])
        bm.to_mesh(ob.data); bm.free()
    return ob


def coons(name, bottom, top, left, right, collection=None):
    """Curves (C,3), (C,3), (R,3), (R,3) meeting at the corners -> (R, C) patch."""
    b, t, l, r = (np.asarray(x, float) for x in (bottom, top, left, right))
    R, C = len(l), len(b)
    s = np.linspace(0, 1, C)[None, :, None]; v = np.linspace(0, 1, R)[:, None, None]
    lc = (1 - v) * b[None] + v * t[None]
    ld = (1 - s) * l[:, None] + s * r[:, None]
    corners = ((1 - s) * (1 - v) * b[0] + s * (1 - v) * b[-1] + (1 - s) * v * t[0] + s * v * t[-1])
    return grid_mesh(name, lc + ld - corners, collection=collection)
