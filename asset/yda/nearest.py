"""yda.nearest: the closest point of a triangle mesh to many points, in NumPy, through a uniform grid.

closest(points, P, T, reach, normals=None) -> (face (n,) int, -1 where nothing lies within reach; bary (n, 3); distance (n,))
With `normals` (n, 3), triangles facing away (under 0 against the point's normal) are not taken, and of those within
reach the one that faces most alike wins over one barely nearer: at an edge, a point takes its own side.
Triangles are binned by their bounds into cells of about `reach`; each point looks in its own cell and the 26 around,
so anything within `reach` is found. Used to carry imported textures onto the new atlas (yda.transfer) and for the
CPU high-to-low normal bake when Blender is absent.
"""
import numpy as np


def _point_triangle(p, a, b, c):
    """Closest point on triangles (a, b, c) to points p, all (k, 3): -> (barycentric (k, 3), squared distance (k,))."""
    ab, ac, ap = b - a, c - a, p - a
    d1, d2 = (ab * ap).sum(1), (ac * ap).sum(1)
    bp = p - b
    d3, d4 = (ab * bp).sum(1), (ac * bp).sum(1)
    cp = p - c
    d5, d6 = (ab * cp).sum(1), (ac * cp).sum(1)
    va, vb, vc = d3 * d6 - d5 * d4, d5 * d2 - d1 * d6, d1 * d4 - d3 * d2
    k = len(p)
    w = np.zeros((k, 3))
    done = np.zeros(k, bool)
    def put(mask, bary):
        nonlocal done
        m = mask & ~done
        w[m] = bary[m]
        done |= m
    one = np.ones(k); zero = np.zeros(k)
    put((d1 <= 0) & (d2 <= 0), np.column_stack([one, zero, zero]))
    put((d3 >= 0) & (d4 <= d3), np.column_stack([zero, one, zero]))
    put((d6 >= 0) & (d5 <= d6), np.column_stack([zero, zero, one]))
    with np.errstate(divide='ignore', invalid='ignore'):
        v = d1 / (d1 - d3)
        put((vc <= 0) & (d1 >= 0) & (d3 <= 0), np.column_stack([1 - v, v, zero]))
        v = d2 / (d2 - d6)
        put((vb <= 0) & (d2 >= 0) & (d6 <= 0), np.column_stack([1 - v, zero, v]))
        v = (d4 - d3) / ((d4 - d3) + (d5 - d6))
        put((va <= 0) & (d4 - d3 >= 0) & (d5 - d6 >= 0), np.column_stack([zero, 1 - v, v]))
        den = 1 / (va + vb + vc)
        put(np.ones(k, bool), np.column_stack([1 - (vb + vc) * den, vb * den, vc * den]))
    w = np.nan_to_num(w, nan=1 / 3)
    q = w[:, :1] * a + w[:, 1:2] * b + w[:, 2:] * c
    return w, ((p - q) ** 2).sum(1)


def closest(points, P, T, reach, batch=200000, normals=None):
    points = np.asarray(points, float).reshape(-1, 3)
    P = np.asarray(P, float); T = np.asarray(T, np.int64)
    if normals is not None:
        normals = np.asarray(normals, float).reshape(-1, 3)
        fn = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
        fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-30)
    n = len(points)
    face = np.full(n, -1, np.int64); bary = np.zeros((n, 3)); dist = np.full(n, np.inf)
    if not len(T) or not n: return face, bary, dist
    tri = P[T]
    lo_all = np.minimum(tri.min((0, 1)), points.min(0)) - reach
    # Cells no smaller than reach, and few enough that a large mesh is not one cell per triangle.
    span = np.maximum(tri.max((0, 1)), points.max(0)) + reach - lo_all
    cell = max(reach, float(span.max()) / 256)
    dims = np.maximum(np.ceil(span / cell).astype(np.int64), 1)
    key = lambda ijk: (ijk[..., 0] * dims[1] + ijk[..., 1]) * dims[2] + ijk[..., 2]
    tlo = np.floor((tri.min(1) - lo_all) / cell).astype(np.int64)
    thi = np.floor((tri.max(1) - lo_all) / cell).astype(np.int64)
    # Each triangle into every cell its bounds touch.
    ext = thi - tlo + 1
    count = ext.prod(1)
    owner = np.repeat(np.arange(len(T)), count)
    first = np.repeat(np.cumsum(count) - count, count)
    local = np.arange(len(owner)) - first
    e = ext[owner]
    ijk = tlo[owner] + np.column_stack([local // (e[:, 1] * e[:, 2]), (local // e[:, 2]) % e[:, 1], local % e[:, 2]])
    cells = key(ijk)
    order = np.argsort(cells, kind='stable')
    cells, owner = cells[order], owner[order]
    starts = np.searchsorted(cells, np.arange(dims.prod() + 1)) if dims.prod() < 20_000_000 else None
    near = np.array([(i, j, k) for i in (-1, 0, 1) for j in (-1, 0, 1) for k in (-1, 0, 1)])
    for b0 in range(0, n, batch):
        p = points[b0:b0 + batch]
        pc = np.floor((p - lo_all) / cell).astype(np.int64)
        # Candidate (point, triangle) pairs from the 27 cells round each point.
        pi, ti = [], []
        for d in near:
            c = pc + d
            ok = ((c >= 0) & (c < dims)).all(1)
            idx = np.flatnonzero(ok)
            kk = key(c[ok])
            if starts is not None: s, t = starts[kk], starts[kk + 1]
            else: s, t = np.searchsorted(cells, kk), np.searchsorted(cells, kk, 'right')
            m = t - s
            if not m.sum(): continue
            rep = np.repeat(idx, m)
            off = np.repeat(s - (np.cumsum(m) - m), m) + np.arange(m.sum())
            pi.append(rep); ti.append(owner[off])
        if not pi: continue
        pi = np.concatenate(pi); ti = np.concatenate(ti)
        pair = np.unique(pi * len(T) + ti)
        pi, ti = pair // len(T), pair % len(T)
        best_s = np.full(len(p), np.inf); best_d = np.full(len(p), np.inf); best_f = np.full(len(p), -1); best_w = np.zeros((len(p), 3))
        for c0 in range(0, len(pi), 2_000_000):
            a, f = pi[c0:c0 + 2_000_000], ti[c0:c0 + 2_000_000]
            w, d2 = _point_triangle(p[a], tri[f, 0], tri[f, 1], tri[f, 2])
            score = d2
            if normals is not None:
                agree = (normals[b0 + a] * fn[f]).sum(1)
                score = np.where(agree > 0, d2 + (reach * reach) * (1 - agree), np.inf)
                d2 = np.where(agree > 0, d2, np.inf)
            # The smallest per point: sort by (point, distance) and keep the first of each point.
            o = np.lexsort((score, a))
            a, f, w, d2, score = a[o], f[o], w[o], d2[o], score[o]
            head = np.r_[True, a[1:] != a[:-1]]
            a, f, w, d2, score = a[head], f[head], w[head], d2[head], score[head]
            better = score < best_s[a]
            best_s[a[better]], best_d[a[better]], best_f[a[better]], best_w[a[better]] = score[better], d2[better], f[better], w[better]
        within = best_d <= reach * reach
        sl = slice(b0, b0 + len(p))
        face[sl] = np.where(within, best_f, -1)
        bary[sl] = best_w
        dist[sl] = np.where(within, np.sqrt(best_d), np.inf)
    return face, bary, dist
