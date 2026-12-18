"""yda.uv: projection, charts and packing. UVs stay metric (metres) until pack() or trim() makes them texture UVs.

  planar_uv(m, axis=None)       one flat projection (axis: 'x'/'y'/'z' or a vector; default the mean normal)
  box_uv(m)                     each face takes the closest of six axis projections
  cluster_uv(m, k=14, relax=12) like box_uv with k even directions, chosen on a relaxed copy: rocks and organic shapes
  cylinder_uv(m, axis='y')      unrolled about an axis through the mesh centre; flat lids get their own projection
  reproject_flat(m, axis=1)     faces lying across an axis get a planar projection (lids of turned shapes)
  charts(m) -> m with chart ids from UV continuity across shared edges
  pack(m, density, max_size, padding=4, min_size=64) -> (m with uv in [0,1], texture size, achieved px/m)
  trim(m, v0, v1, density, size) -> m with uv in a horizontal trim strip [v0, v1]: u repeats, v fits the strip
Inspection of built streams (positions P, triangles I, uv per vertex; Documentation/ProductionAuthoringSDK.md, UV):
  stretch_stats(P, I, uv)        anisotropy of the uv map per triangle (1 = square texels), area-weighted quantiles
  frame_errors(P, N, Tn, uv, I)  share of surface whose stored tangent frame disagrees with its uv (mirrored or flipped)
  chart_ids(P, I, uv)            uv charts as connected triangles (shared position and uv)
  padding(P, I, uv, size)        smallest gap in texels between different charts, and the mip levels it keeps clean
Texture rows run along +v: pixel row = v * size. Packing puts charts whose long side is u on shelves.
"""
import numpy as np
from .mesh import face_normals, edge_faces

_AXES = {'x': (1, 0, 0), 'y': (0, 1, 0), 'z': (0, 0, 1)}


def _basis(d):
    d = np.asarray(d, float); d = d / np.linalg.norm(d)
    ref = np.array([0, 1, 0.0]) if abs(d[1]) < 0.9 else np.array([0, 0, -1.0])
    s = np.cross(ref, d); s /= np.linalg.norm(s)
    return s, np.cross(d, s)          # cross(s, t) = d, so faces toward d keep positive uv area


def _project(m, dirs, which):
    uv = np.zeros((len(m.T), 3, 2))
    for k, d in enumerate(dirs):
        f = which == k
        if not f.any(): continue
        s, t = _basis(d)
        p = m.P[m.T[f]]
        uv[f] = np.stack([p @ s, p @ t], -1)
    return m.copy(uv=uv, chart=which.astype(np.int32))


def planar_uv(m, axis=None):
    if axis is None:
        n, a = face_normals(m.P, m.T)
        axis = (n * a[:, None]).sum(0)
        if np.linalg.norm(axis) < 1e-12: axis = (0, 1, 0)
    elif isinstance(axis, str): axis = _AXES[axis]
    return _project(m, [axis], np.zeros(len(m.T), int))


def _dirs_project(m, dirs, rounds=12, relax=0):
    n, _ = face_normals(m.P, m.T)
    D = np.asarray(dirs, float)
    fit = n @ D.T
    if relax:
        # Rough surfaces (rock, bark) choose their projection from a smoothed copy: a few big charts, not hundreds,
        # except where a face would fold over (faces away from the chosen direction).
        from .geom import relax as _relax
        ns, _ = face_normals(_relax(m, relax, 0.6).P, m.T)
        fs = ns @ D.T
        fit = np.where(fit > 0.15, fs, fit - 2)
    which = np.argmax(fit, 1)
    # Majority vote among edge neighbours straightens zigzag chart borders and absorbs islands,
    # as long as the face still faces its new direction well enough (no more than ~63 degrees off).
    _, _, fa, fb, _, _ = edge_faces(m.T)
    for _ in range(rounds):
        votes = np.zeros((len(m.T), len(D)))
        np.add.at(votes, (fa, which[fb]), 1); np.add.at(votes, (fb, which[fa]), 1)
        votes[np.arange(len(m.T)), which] += 0.5
        votes[fit < 0.45] = -1
        new = np.argmax(votes, 1)
        if (new == which).all(): break
        which = new
    return _project(m, dirs, which)


def box_uv(m): return _dirs_project(m, [(1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1)])


def fibonacci(k):
    i = np.arange(k) + 0.5
    y = 1 - 2 * i / k
    r = np.sqrt(1 - y * y)
    a = i * np.pi * (3 - 5 ** 0.5)
    return np.stack([r * np.cos(a), y, r * np.sin(a)], 1)


def cluster_uv(m, k=14, relax=12): return _dirs_project(m, fibonacci(k), relax=relax)


def reproject_flat(m, axis=1, cos=0.9):
    n, _ = face_normals(m.P, m.T)
    a = np.eye(3)[axis]
    d = n @ a
    uv = (m.uv if m.uv is not None else np.zeros((len(m.T), 3, 2))).copy()
    chart = m.chart.copy()
    for sgn in (1, -1):
        f = d * sgn > cos
        if not f.any(): continue
        s, t = _basis(a * sgn)
        p = m.P[m.T[f]]
        uv[f] = np.stack([p @ s, p @ t], -1) + 1000.0 * (sgn + 2)   # far away: never continuous with the side
        chart[f] = chart.max() + 1
    return m.copy(uv=uv, chart=chart)


def cylinder_uv(m, axis='y'):
    a = np.asarray(_AXES[axis] if isinstance(axis, str) else axis, float)
    s, t = _basis(a)
    c = m.P.mean(0)
    q = m.P - c
    R = np.linalg.norm(q - np.outer(q @ a, a), axis=1).mean()
    th = np.arctan2(q @ t, q @ s)[m.T]
    th = th[:, :1] + (th - th[:, :1] + np.pi) % (2 * np.pi) - np.pi   # no face straddles the seam
    uv = np.stack([-th * R, (m.P @ a)[m.T]], -1)
    return reproject_flat(m.copy(uv=uv), axis=int(np.argmax(np.abs(a))))


def charts(m, eps=1e-6):
    """Chart ids: faces joined across an edge where both sides agree on the UV of both edge points."""
    F = len(m.T)
    _, _, fa, fb, ka, kb = edge_faces(m.T)
    ka1 = (ka + 1) % 3
    pa0 = m.T[fa, ka]
    kb1 = (kb + 1) % 3
    same = m.T[fb, kb] == pa0
    cb0, cb1 = np.where(same, kb, kb1), np.where(same, kb1, kb)
    ok = (np.abs(m.uv[fa, ka] - m.uv[fb, cb0]).max(1) < eps) & (np.abs(m.uv[fa, ka1] - m.uv[fb, cb1]).max(1) < eps)
    a, b = fa[ok], fb[ok]
    lab = np.arange(F)
    while True:
        lo = np.minimum(lab[a], lab[b])
        new = lab.copy()
        np.minimum.at(new, a, lo); np.minimum.at(new, b, lo)
        new = new[new]
        if (new == lab).all(): break
        lab = new
    _, ids = np.unique(lab, return_inverse=True)
    return m.copy(chart=ids.astype(np.int32))


def _cross2(a, b): return a[0] * b[1] - a[1] * b[0]


def _hull2(p):
    p = np.unique(np.round(p, 9), axis=0)
    if len(p) < 3: return p
    p = p[np.lexsort((p[:, 1], p[:, 0]))]
    def half(pts):
        h = []
        for q in pts:
            while len(h) >= 2 and _cross2(h[-1] - h[-2], q - h[-2]) <= 0: h.pop()
            h.append(q)
        return h
    lo, hi = half(p), half(p[::-1])
    return np.array(lo[:-1] + hi[:-1])


def _align(pts):
    """Rotation (2x2) giving the smallest bounding rectangle, long side along u."""
    h = _hull2(pts)
    best, R = None, np.eye(2)
    if len(h) >= 3:
        for i in range(len(h)):
            e = h[(i + 1) % len(h)] - h[i]
            L = np.linalg.norm(e)
            if L < 1e-12: continue
            c, s = e / L
            M = np.array([[c, s], [-s, c]])
            q = h @ M.T
            ext = np.ptp(q, 0)
            area = ext[0] * ext[1]
            if best is None or area < best - 1e-12: best, R = area, M
    ext = np.ptp(pts @ R.T, 0)
    if ext[1] > ext[0]: R = np.array([[0, 1], [-1, 0]]) @ R
    return R


def _norm_charts(m):
    """Each chart: oriented with positive area, turned to its smallest rectangle, moved to the origin."""
    uv = m.uv.copy()
    d1, d2 = uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
    sarea = d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]
    out, ext = [], []
    order = np.argsort(m.chart, kind='stable')
    bounds = np.r_[0, np.flatnonzero(np.diff(m.chart[order])) + 1, len(order)]
    for i in range(len(bounds) - 1):
        f = order[bounds[i]:bounds[i + 1]]
        q = uv[f].reshape(-1, 2)
        if sarea[f].sum() < 0: q[:, 0] *= -1
        q = q @ _align(q).T
        q -= q.min(0)
        uv[f] = q.reshape(-1, 3, 2)
        out.append(f); ext.append(q.max(0))
    return uv, out, np.array(ext)


def _shelves(ext_px, size, pad):
    order = np.argsort(-ext_px[:, 1], kind='stable')
    at = np.zeros((len(ext_px), 2))
    x = y = shelf = pad
    for i in order:
        w, h = ext_px[i]
        if x + w + pad > size and x > pad:
            y += shelf + pad; x = pad; shelf = 0
        at[i] = (x, y)
        x += w + pad
        shelf = max(shelf, h)
    return at, y + shelf + pad


def pack(m, density, max_size=2048, padding=4, min_size=64, size=None):
    """Pack the charts at `density` px per metre into the smallest square power-of-two texture up to max_size.
    If they do not fit, the density drops until they do; the achieved density is returned."""
    uv, faces, ext = _norm_charts(m)
    area = ((ext * density + padding) ** 2).sum() if len(ext) else 1
    if size is None:
        size = int(min(max(min_size, 2 ** np.ceil(np.log2(np.sqrt(area / 0.72)))), max_size))
    d = float(density)
    while True:
        e = np.ceil(ext * d) + 1
        if e.max(initial=0) + 2 * padding <= size:
            at, used = _shelves(e, size, padding)
            if used <= size: break
        d *= 0.95
        if d < density * 1e-3:   # padding alone fills the texture: no density fits
            raise ValueError('%d charts with %d px padding do not fit a %d px texture; raise the texture size or lower the padding'
                             % (len(ext), padding, size))
    out = np.zeros_like(uv)
    for f, a in zip(faces, at):
        out[f] = (uv[f] * d + a + 0.5) / size
    return m.copy(uv=out), size, d


def trim(m, v0, v1, density, size, seed=0):
    """Map each chart into the horizontal strip v0..v1 (texture fractions). u repeats; the chart's short side fits the strip."""
    uv, faces, ext = _norm_charts(m)
    out = np.zeros_like(uv)
    rng = np.random.default_rng(seed)
    strip = (v1 - v0) * size
    for f, e in zip(faces, ext):
        d = min(float(density), strip * 0.98 / max(e[1], 1e-9))
        q = uv[f] * d / size
        q[..., 1] += v0 + ((v1 - v0) - e[1] * d / size) / 2
        q[..., 0] += rng.random()          # a different stretch of the strip for each chart
        out[f] = q
    return m.copy(uv=out)


def density_stats(P, T, uv, size):
    """Texel density per triangle, px per metre: sqrt(uv area in px / surface area)."""
    _, area = face_normals(P, T)
    d1, d2 = uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
    a_uv = np.abs(d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]) / 2 * size * size
    ok = area > 1e-12
    dens = np.sqrt(a_uv[ok] / area[ok])
    w = area[ok]
    if not len(dens): return dict(median=0.0, p5=0.0, p95=0.0)
    o = np.argsort(dens); c = np.cumsum(w[o]) / w.sum()
    q = lambda x: float(dens[o][min(np.searchsorted(c, x), len(o) - 1)])
    return dict(median=q(0.5), p5=q(0.05), p95=q(0.95))


def _uv_frame(P, I, uv):
    """Per triangle: dP/du, dP/dv (metres per uv unit), signed uv area and surface area."""
    e1, e2 = P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]]
    d1, d2 = uv[I[:, 1]] - uv[I[:, 0]], uv[I[:, 2]] - uv[I[:, 0]]
    det = d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]
    r = np.where(np.abs(det) > 1e-20, 1 / np.where(det == 0, 1, det), 0)[:, None]
    tu = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) * r
    tv = (e2 * d1[:, :1] - e1 * d2[:, :1]) * r
    area = np.linalg.norm(np.cross(e1, e2), axis=1) / 2
    return tu, tv, det / 2, area


def _wq(v, w, qs):
    if not len(v): return [0.0] * len(qs)
    o = np.argsort(v); c = np.cumsum(w[o]) / w.sum()
    return [float(v[o][min(np.searchsorted(c, q), len(o) - 1)]) for q in qs]


def stretch_stats(P, I, uv):
    """Anisotropy sigma_max / sigma_min of the uv map on each triangle with uv area (1 means square texels; 2 means
    texels twice as long one way). -> dict(median, p95, max, share_over_2), area-weighted."""
    tu, tv, a_uv, area = _uv_frame(P, I, uv)
    ok = (np.abs(a_uv) > 1e-14) & (area > 1e-12)
    if not ok.any(): return dict(median=1.0, p95=1.0, max=1.0, share_over_2=0.0)
    g11 = (tu[ok] * tu[ok]).sum(1); g22 = (tv[ok] * tv[ok]).sum(1); g12 = (tu[ok] * tv[ok]).sum(1)
    tr, dt = g11 + g22, np.maximum(g11 * g22 - g12 * g12, 0)
    disc = np.sqrt(np.maximum(tr * tr / 4 - dt, 0))
    l1, l2 = tr / 2 + disc, np.maximum(tr / 2 - disc, 1e-30)
    an = np.sqrt(l1 / l2); w = area[ok]
    med, p95 = _wq(an, w, (0.5, 0.95))
    return dict(median=med, p95=p95, max=float(an.max()), share_over_2=float(w[an > 2].sum() / w.sum()))


def frame_errors(P, N, Tn, uv, I):
    """Share of surface (by area, triangles with uv area only) where a corner's stored tangent points against the
    triangle's +u direction, or its sign (bitangent = sign * cross(N, T)) disagrees with the triangle's uv winding:
    a normal map there is drawn mirrored or inverted. Where mirrored and unmirrored triangles share a vertex the
    averaged tangent is wrong for one side, which this finds."""
    tu, tv, a_uv, area = _uv_frame(P, I, uv)
    ok = (np.abs(a_uv) > 1e-14) & (area > 1e-12)
    bad = np.zeros(len(I), bool)
    for k in range(3):
        v = I[:, k]; n = N[v]; t = Tn[v, :3]
        u = tu - n * (tu * n).sum(1, keepdims=True)
        along = (t * u).sum(1) > 0
        hand = np.where((np.cross(n, u) * tv).sum(1) < 0, -1.0, 1.0)
        bad |= ~along | (np.sign(Tn[v, 3]) != hand)
    w = area[ok]
    return float(w[bad[ok]].sum() / max(w.sum(), 1e-30))


def chart_ids(P, I, uv, eps=1e-5):
    """Chart index per triangle: triangles are joined where they share a corner with the same position and uv."""
    key = np.round(np.column_stack([P / eps, uv / 1e-6])).astype(np.int64)
    _, vid = np.unique(key, axis=0, return_inverse=True)
    vid = vid.ravel()[I]                                   # (F, 3) welded corner ids
    nv = int(vid.max()) + 1 if len(vid) else 0
    lab = np.arange(len(I))
    for _ in range(64):
        vmin = np.full(nv, len(I)); np.minimum.at(vmin, vid.ravel(), np.repeat(lab, 3))
        new = vmin[vid].min(1)
        new = np.minimum(new, lab)
        new = new[new]                                     # pointer jumping
        if (new == lab).all(): break
        lab = new
    return np.unique(lab, return_inverse=True)[1]


def padding(P, I, uv, size, max_px=16, res=None):
    """Smallest gap, in texels of the full-size texture, between two different charts (atlas mode), measured on a
    raster of `res` (default min(size, 2048)) pixels. A gap of g texels keeps mip levels 0..floor(log2(g)) free of
    bleeding between charts. -> dict(gap_px, clean_mips, charts)."""
    from .raster import _each
    n = res or min(size, 2048); k = size / n
    ch = chart_ids(P, I, uv)
    lab = np.full((n, n), -1, np.int64)
    for f, sl, inside, w in _each(uv[I] * n, n, n):
        sub = lab[sl]; sub[inside] = ch[f]; lab[sl] = sub
    gap = None
    for d in range(1, int(max_px / k) + 1):
        hit = False
        for dy in range(-d, d + 1):
            for dx in (range(-d, d + 1) if abs(dy) == d else (-d, d)):
                a = lab[max(dy, 0):n + min(dy, 0), max(dx, 0):n + min(dx, 0)]
                b = lab[max(-dy, 0):n + min(-dy, 0), max(-dx, 0):n + min(-dx, 0)]
                if ((a >= 0) & (b >= 0) & (a != b)).any(): hit = True; break
            if hit: break
        if hit: gap = (d - 1) * k; break
    if gap is None: gap = float(max_px)
    return dict(gap_px=float(gap), clean_mips=int(np.floor(np.log2(gap))) + 1 if gap >= 1 else 0, charts=int(ch.max()) + 1 if len(ch) else 0)
