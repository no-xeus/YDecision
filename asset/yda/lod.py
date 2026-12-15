"""yda.lod: level-of-detail chains by quadric-error edge collapse, and the distances to switch them at.

decimate(m, target_faces, max_error=inf) -> Mesh
  Half-edge collapses ordered by quadric error. UV seams, material borders, open borders and creases sharper than the
  face's smoothing angle are kept: a point on one such line only slides along it, and corners where lines meet stay put.
  Collapses that flip a triangle in space or in UV, or break manifold topology, are refused.
chain(m, ratios=(1, .5, .25, .1), screen_px=1.0, fov_deg=60, screen_h=1080) -> [dict(mesh, faces, error_m, distance_m)]
  ratios are fractions of the source's triangles; a first ratio under 1 reduces LOD 0 too.
  error_m: 99th percentile distance of LOD0 points to this LOD. distance_m: from this camera distance on, the error
  projects to under screen_px pixels; switch to this LOD there.
surface_distance(points, P, T) -> distance of each point to the nearest triangle
"""
import heapq
import numpy as np
from .mesh import Mesh, face_normals


def _plane_quadrics(P, T):
    n, area = face_normals(P, T)
    d = -(n * P[T[:, 0]]).sum(1)
    p = np.column_stack([n, d])
    return np.einsum('fi,fj->fij', p, p) * area[:, None, None]


def _constrained_edges(m):
    """Edges that must survive: open, UV seam, material border, crease."""
    T = m.T
    e = np.sort(T[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), 1)
    _, eid, cnt = np.unique(e, axis=0, return_inverse=True, return_counts=True)
    eid = eid.ravel()
    n, _ = face_normals(m.P, T)
    out = set()
    by = {}
    for c, k in enumerate(eid): by.setdefault(k, []).append(c)
    for k, cs in by.items():
        a, b = e[cs[0]]
        if len(cs) != 2: out.add((a, b)); continue
        f, g = cs[0] // 3, cs[1] // 3
        if m.mat[f] != m.mat[g] or n[f] @ n[g] < np.cos(np.radians(min(m.smooth[f], m.smooth[g]))):
            out.add((a, b)); continue
        if m.uv is not None:
            uf = {int(T[f, i]): m.uv[f, i] for i in range(3)}
            ug = {int(T[g, i]): m.uv[g, i] for i in range(3)}
            if np.abs(uf[a] - ug[a]).max() > 1e-7 or np.abs(uf[b] - ug[b]).max() > 1e-7: out.add((a, b))
    return out


def decimate(m, target_faces, max_error=np.inf):
    P = m.P.copy()
    T = m.T.copy()
    uv = None if m.uv is None else m.uv.copy()
    F = len(T)
    alive = np.ones(F, bool)
    vf = [set() for _ in range(len(P))]
    for f, t in enumerate(T):
        for v in t: vf[v].add(f)
    Q = np.zeros((len(P), 4, 4))
    fq = _plane_quadrics(P, T)
    for k in range(3): np.add.at(Q, T[:, k], fq)
    cons = {}
    scale = (np.ptp(P, 0).max() or 1.0) ** 2
    for a, b in _constrained_edges(m):
        a, b = int(a), int(b)
        cons.setdefault(a, set()).add(b); cons.setdefault(b, set()).add(a)
        # A plane through the edge, across the faces, holds the line in place under the quadric.
        f = next(iter(vf[a] & vf[b]))
        n = np.cross(P[b] - P[a], face_normals(P, T[f:f + 1])[0][0])
        if np.linalg.norm(n) > 1e-12:
            n /= np.linalg.norm(n)
            p = np.r_[n, -n @ P[a]]
            K = np.outer(p, p) * float((P[b] - P[a]) @ (P[b] - P[a])) * 4
            Q[a] += K; Q[b] += K
    version = np.zeros(len(P), np.int64)
    heap = []

    def movable(u, v):
        c = cons.get(u)
        if not c: return True
        return len(c) == 2 and v in c

    def cost(u, v):
        x = np.r_[P[v], 1.0]
        return float(x @ (Q[u] + Q[v]) @ x)

    def push(u):
        nb = set()
        for f in vf[u]: nb.update(T[f])
        nb.discard(u)
        for v in nb:
            if movable(u, v): heapq.heappush(heap, (cost(u, v), u, v, version[u], version[v]))
            if movable(v, u): heapq.heappush(heap, (cost(v, u), v, u, version[v], version[u]))

    for u in range(len(P)):
        if vf[u]: push(u)
    count = F
    while count > target_faces and heap:
        c, u, v, vu, vv = heapq.heappop(heap)
        if vu != version[u] or vv != version[v] or not vf[u] or not vf[v]: continue
        if c > max_error ** 2: break
        shared = vf[u] & vf[v]
        if not shared: continue
        nu = set(); nv = set()
        for f in vf[u]: nu.update(T[f])
        for f in vf[v]: nv.update(T[f])
        if len((nu & nv) - {u, v}) != len(shared): continue        # link condition: stays manifold
        moved = [f for f in vf[u] if f not in shared]
        ok, newuv = True, {}
        for f in moved:
            t = T[f]
            k = int(np.flatnonzero(t == u)[0])
            q = t.copy(); q[k] = v
            n0 = np.cross(P[t[1]] - P[t[0]], P[t[2]] - P[t[0]])
            n1 = np.cross(P[q[1]] - P[q[0]], P[q[2]] - P[q[0]])
            if np.linalg.norm(n1) < 1e-14 or n0 @ n1 <= 0.2 * np.linalg.norm(n0) * np.linalg.norm(n1): ok = False; break
            if uv is not None:
                mine = uv[f, k]
                src = None
                for s in shared:
                    ks = int(np.flatnonzero(T[s] == u)[0])
                    if np.abs(uv[s, ks] - mine).max() < 1e-9:
                        src = uv[s, int(np.flatnonzero(T[s] == v)[0])]; break
                if src is None: ok = False; break
                w = uv[f].copy(); w[k] = src
                a0 = (uv[f, 1, 0] - uv[f, 0, 0]) * (uv[f, 2, 1] - uv[f, 0, 1]) - (uv[f, 1, 1] - uv[f, 0, 1]) * (uv[f, 2, 0] - uv[f, 0, 0])
                a1 = (w[1, 0] - w[0, 0]) * (w[2, 1] - w[0, 1]) - (w[1, 1] - w[0, 1]) * (w[2, 0] - w[0, 0])
                if a0 * a1 <= 0 or abs(a1) < 1e-14: ok = False; break
                newuv[f] = (k, src)
        if not ok: continue
        for f in shared:
            alive[f] = False
            for x in T[f]: vf[x].discard(f)
            count -= 1
        for f in moved:
            k = int(np.flatnonzero(T[f] == u)[0])
            T[f, k] = v
            if uv is not None: uv[f, k] = newuv[f][1]
            vf[v].add(f)
        vf[u] = set()
        Q[v] += Q[u]
        if u in cons:
            for w in cons.pop(u):
                cons[w].discard(u)
                if w != v: cons[w].add(v); cons.setdefault(v, set()).add(w)
            if v in cons: cons[v].discard(u)
        version[v] += 1; version[u] += 1
        push(v)
    keep = np.flatnonzero(alive)
    return Mesh(P, T[keep], m.mat[keep], None if uv is None else uv[keep], m.chart[keep], m.smooth[keep]).select(np.arange(len(keep)))


def surface_distance(points, P, T, chunk=256):
    """Unsigned distance from each point to the nearest triangle of (P, T)."""
    A, B, C = P[T[:, 0]], P[T[:, 1]], P[T[:, 2]]
    out = np.empty(len(points))
    for s in range(0, len(points), chunk):
        p = points[s:s + chunk, None]
        ab, ac, ap = B - A, C - A, p - A
        d1, d2 = (ab * ap).sum(-1), (ac * ap).sum(-1)
        bp = p - B; d3, d4 = (ab * bp).sum(-1), (ac * bp).sum(-1)
        cp = p - C; d5, d6 = (ab * cp).sum(-1), (ac * cp).sum(-1)
        va = d3 * d6 - d5 * d4; vb = d5 * d2 - d1 * d6; vc = d1 * d4 - d3 * d2
        den = np.where(np.abs(va + vb + vc) < 1e-30, 1e-30, va + vb + vc)
        v = vb / den; w = vc / den
        q = A + ab * v[..., None] + ac * w[..., None]   # inside the face
        def seg(a, b):
            e = b - a
            t = np.clip(((p - a) * e).sum(-1) / np.maximum((e * e).sum(-1), 1e-30), 0, 1)
            return a + e * t[..., None]
        inside = (va >= 0) & (vb >= 0) & (vc >= 0)
        best = np.where(inside, np.linalg.norm(p - q, axis=-1), np.inf)
        for a, b in ((A, B), (B, C), (C, A)):
            best = np.minimum(best, np.linalg.norm(p - seg(a, b), axis=-1))
        out[s:s + chunk] = best.min(1)
    return out


def _error(ref, m, samples=1500, seed=0):
    rng = np.random.default_rng(seed)
    pts = ref.P[np.unique(ref.T)]
    if len(pts) > samples: pts = pts[rng.choice(len(pts), samples, replace=False)]
    return float(np.percentile(surface_distance(pts, m.P, m.T), 99))


def switch_distance(error_m, screen_px=1.0, fov_deg=60.0, screen_h=1080):
    return error_m * screen_h / (2 * np.tan(np.radians(fov_deg) / 2) * screen_px)


def chain(m, ratios=(1, 0.5, 0.25, 0.1), screen_px=1.0, fov_deg=60.0, screen_h=1080):
    out, cur = [], m
    for i, r in enumerate(ratios):
        if r < 1:   # LOD 0 may itself be a reduction of a dense source (a sculpt or scan)
            cur = decimate(cur, max(int(len(m.T) * r), 12))
        err = 0.0 if cur is m else _error(m, cur)
        d = 0.0 if i == 0 else float(switch_distance(err, screen_px, fov_deg, screen_h))
        out.append(dict(mesh=cur, faces=len(cur.T), error_m=err, distance_m=d))
    for i in range(1, len(out)):   # never earlier than the previous level
        out[i]['distance_m'] = max(out[i]['distance_m'], out[i - 1]['distance_m'] * 1.25, 1.0 if i == 1 else 0)
    return out
