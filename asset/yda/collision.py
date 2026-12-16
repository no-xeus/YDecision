"""yda.collision: physics proxies, as shapes Jolt builds directly (BoxShape, ConvexHullShape, MeshShape).

Shapes are dicts:
  {"type": "box", "center": [x,y,z], "half": [hx,hy,hz], "rot": [x,y,z,w]}
  {"type": "hull", "points": [[x,y,z], ...]}                  at most max_points (Jolt allows 256; keep it small)
  {"type": "mesh", "points": [...], "tris": [[a,b,c], ...]}    static only
aabb(P), obb(P), hull(P, max_points=48) -> shape
convex_hull(P) -> (points, triangles) counter-clockwise from outside
decompose(R, max_hulls=8, concavity=0.04, res=40) -> [hull shapes]   a light voxel-split decomposition
coverage(shapes, points, tol) -> fraction of points inside or within tol of a shape
volume(shape) -> m^3
"""
import numpy as np
from .bake import Voxels


def _quat(R):
    t = np.trace(R)
    if t > 0:
        s = np.sqrt(t + 1) * 2
        return [(R[2, 1] - R[1, 2]) / s, (R[0, 2] - R[2, 0]) / s, (R[1, 0] - R[0, 1]) / s, s / 4]
    i = int(np.argmax(np.diag(R)))
    j, k = (i + 1) % 3, (i + 2) % 3
    s = np.sqrt(1 + R[i, i] - R[j, j] - R[k, k]) * 2
    q = [0.0] * 4
    q[i] = s / 4; q[j] = (R[j, i] + R[i, j]) / s; q[k] = (R[k, i] + R[i, k]) / s; q[3] = (R[k, j] - R[j, k]) / s
    return q


def _rot(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def aabb(P):
    lo, hi = P.min(0), P.max(0)
    return dict(type='box', center=((lo + hi) / 2).tolist(), half=((hi - lo) / 2).tolist(), rot=[0, 0, 0, 1])


def obb(P):
    """Smallest of the axis-aligned box and boxes on the principal axes, each also turned about its axes."""
    best = aabb(P); best_v = np.prod(best['half'])
    c = P - P.mean(0)
    _, V = np.linalg.eigh(c.T @ c)
    for base in (np.eye(3), V):
        for ax in range(3):
            for a in np.radians(np.arange(0, 90, 7.5)):
                k = np.eye(3)[ax]
                K = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
                R = base @ (np.eye(3) + np.sin(a) * K + (1 - np.cos(a)) * K @ K)
                if np.linalg.det(R) < 0: R[:, 2] *= -1
                q = P @ R
                lo, hi = q.min(0), q.max(0)
                v = np.prod((hi - lo) / 2)
                if v < best_v * 0.999:
                    best_v = v
                    best = dict(type='box', center=(R @ ((lo + hi) / 2)).tolist(), half=((hi - lo) / 2).tolist(), rot=_quat(R))
    return best


def convex_hull(P, eps=1e-9, _reduce=True):
    P = np.unique(np.round(np.asarray(P, float), 9), axis=0)
    if len(P) < 4: raise ValueError('a hull needs 4 points')
    if len(P) > 400 and _reduce:
        # Exact, and fast: a hull of the points extreme in many directions, then only the points still outside it.
        from .uv import fibonacci
        ext = P[np.unique(np.argmax(P @ fibonacci(600).T, 0))]
        if len(ext) >= 4:
            try:
                hp, ht = convex_hull(ext, eps, _reduce=False)   # once: ext can itself be over 400 points
                n = np.cross(hp[ht[:, 1]] - hp[ht[:, 0]], hp[ht[:, 2]] - hp[ht[:, 0]])
                n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-30)
                d = np.zeros(len(P))
                for s in range(0, len(P), 8192):
                    d[s:s + 8192] = np.einsum('pfk,fk->pf', P[s:s + 8192, None] - hp[ht[:, 0]][None], n).max(1)
                P = np.vstack([hp, P[d > 1e-3 * np.ptp(P, 0).max()]])   # within a mm per metre is inside enough
            except ValueError:
                pass
    # Start from a large tetrahedron.
    i0 = int(np.argmin(P[:, 0])); i1 = int(np.argmax(np.linalg.norm(P - P[i0], axis=1)))
    d = P[i1] - P[i0]
    i2 = int(np.argmax(np.linalg.norm(np.cross(P - P[i0], d), axis=1)))
    n = np.cross(d, P[i2] - P[i0])
    i3 = int(np.argmax(np.abs((P - P[i0]) @ n)))
    if abs((P[i3] - P[i0]) @ n) < eps: raise ValueError('flat point set')
    faces = [(i0, i1, i2), (i0, i2, i3), (i0, i3, i1), (i1, i3, i2)]
    inner = P[[i0, i1, i2, i3]].mean(0)
    def orient(f):
        a, b, c = f
        return f if np.cross(P[b] - P[a], P[c] - P[a]) @ (P[a] - inner) > 0 else (a, c, b)
    faces = [orient(f) for f in faces]
    scale = np.ptp(P, 0).max()
    order = np.random.default_rng(0).permutation(len(P))
    for i in order:
        if i in (i0, i1, i2, i3): continue
        F = np.array(faces)
        A, B, C = P[F[:, 0]], P[F[:, 1]], P[F[:, 2]]
        nn = np.cross(B - A, C - A)
        nn /= np.maximum(np.linalg.norm(nn, axis=1, keepdims=True), 1e-30)
        vis = ((P[i] - A) * nn).sum(1) > eps * scale
        if not vis.any(): continue
        edges = {}
        for f in F[vis]:
            for e in ((f[0], f[1]), (f[1], f[2]), (f[2], f[0])):
                if (e[1], e[0]) in edges: del edges[(e[1], e[0])]
                else: edges[e] = True
        faces = [tuple(f) for f in F[~vis]] + [(a, b, i) for a, b in edges]
    F = np.array(faces)
    used, inv = np.unique(F, return_inverse=True)
    return P[used], inv.reshape(-1, 3)


def _volume(points, tris):
    p = points[tris]
    return float(np.einsum('ij,ij->i', p[:, 0], np.cross(p[:, 1], p[:, 2])).sum() / 6)


def hull(P, max_points=48):
    pts, tris = convex_hull(P)
    if len(pts) > max_points:
        # Keep the points that leave least outside: start from the extremes, then add whichever of the full hull's points
        # lies furthest outside the hull so far. Then grow it by half of what is still left out.
        full, scale = pts, np.ptp(pts, 0).max()
        keep = list(dict.fromkeys(int(i) for i in np.concatenate([np.argmin(full, 0), np.argmax(full, 0)])))
        while len(keep) < 4:
            keep.append(int(np.argmax(np.linalg.norm(full - full[keep].mean(0), axis=1) - np.isin(np.arange(len(full)), keep) * 1e9)))
        while True:
            try:
                pts, tris = convex_hull(full[keep])
            except ValueError:   # flat start: add the point furthest from the plane of the others
                keep.append(int(np.argmax(np.abs((full - full[keep[0]]) @ np.cross(full[keep[1]] - full[keep[0]], full[keep[2]] - full[keep[0]])))))
                continue
            n, d = _planes(pts, tris)
            out = (full @ n.T - d[None]).max(1)
            if len(keep) >= max_points or out.max() <= 1e-4 * scale: break
            keep.append(int(np.argmax(out)))
        pts, tris = _grow(pts, tris, full)
    return dict(type='hull', points=pts.tolist(), tris=tris.tolist())


def _planes(pts, tris):
    n = np.cross(pts[tris[:, 1]] - pts[tris[:, 0]], pts[tris[:, 2]] - pts[tris[:, 0]])
    n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-30)
    return n, (pts[tris[:, 0]] * n).sum(1)


def _grow(pts, tris, full):
    """A reduced hull leaves points outside its faces. Each face moves out by half of what is furthest outside it, so
    the proxy is off the surface by at most that half either way (validate.py allows 3 % of the radius), and a face
    nothing pokes through, such as a flat bottom, stays where it is. Growing about the middle until everything was
    inside put a drum's bottom 9 cm below the ground and its sides 4 cm out."""
    n, d = _planes(pts, tris)
    push = np.maximum((full @ n.T - d[None]).max(0), 0) / 2
    if push.max() <= 0: return pts, tris
    out = pts.copy()
    for v in range(len(pts)):   # each corner to where its faces, moved out, meet (least squares)
        f = np.flatnonzero((tris == v).any(1))
        out[v] = pts[v] + np.linalg.lstsq(n[f], push[f], rcond=None)[0]
    try:
        q, t = convex_hull(out)
        if len(q) <= len(pts): return q, t
    except ValueError:
        pass
    return pts, tris


def volume(s):
    if s['type'] == 'box': return float(8 * np.prod(s['half']))
    if s['type'] == 'hull': return _volume(np.asarray(s['points']), np.asarray(s['tris']))
    return 0.0


def decompose(R, max_hulls=8, concavity=0.04, res=40, max_points=32):
    vox = Voxels(R, res=res)
    idx = np.argwhere(vox.solid)
    centres = vox.lo + (idx + 0.5) * vox.h
    verts = R['P']
    vq = np.clip(np.floor((verts - vox.lo) / vox.h).astype(int), 0, vox.dims - 1)
    # Voxel centres next to the outside lie up to half a voxel beyond the surface (5 cm on a 2 m boulder): a part's hull
    # is of its own surface points and of the centres of voxels inside, all six neighbours solid, only.
    s = vox.solid
    inner = s.copy()
    inner[1:-1, 1:-1, 1:-1] &= s[:-2, 1:-1, 1:-1] & s[2:, 1:-1, 1:-1] & s[1:-1, :-2, 1:-1] & s[1:-1, 2:, 1:-1] & s[1:-1, 1:-1, :-2] & s[1:-1, 1:-1, 2:]
    deep = inner[tuple(idx.T)]
    def part_points(sel):
        own = np.zeros(vox.dims, bool); own[tuple(idx[sel].T)] = True
        mine = verts[own[vq[:, 0], vq[:, 1], vq[:, 2]]]
        if len(mine) < 8: return np.vstack([centres[sel], mine])   # a part with hardly a surface of its own
        return np.vstack([centres[sel & deep], mine])
    rng = np.random.default_rng(0)
    def score(sel):
        pts = part_points(sel)
        if len(pts) > 2500: pts = pts[rng.choice(len(pts), 2500, replace=False)]   # volumes for choosing a split need no more
        try:
            pts, tris = convex_hull(pts)
        except ValueError:
            return 0.0, 0.0
        hv = _volume(pts, tris)
        return hv, (hv - sel.sum() * vox.h ** 3) / max(hv, 1e-12)
    parts = [np.ones(len(idx), bool)]
    while len(parts) < max_hulls:
        info = [score(p) for p in parts]
        worst = int(np.argmax([c * hv for hv, c in info]))
        if info[worst][1] < concavity: break
        sel = parts[worst]
        best = None
        for ax in range(3):
            vals = idx[sel, ax]
            for q in np.unique(np.percentile(vals, [25, 37.5, 50, 62.5, 75]).astype(int)):
                a = sel & (idx[:, ax] <= q); b = sel & (idx[:, ax] > q)
                if a.sum() < 8 or b.sum() < 8: continue
                v = score(a)[0] + score(b)[0]
                if best is None or v < best[0]: best = (v, a, b)
        if best is None: break
        parts[worst:worst + 1] = [best[1], best[2]]
    return [hull(part_points(p), max_points) for p in parts if p.sum() >= 4]


def coverage(shapes, points, tol=0.01):
    inside = np.zeros(len(points), bool)
    for s in shapes:
        if s['type'] == 'box':
            q = (points - s['center']) @ _rot(s['rot'])
            inside |= (np.abs(q) <= np.asarray(s['half']) + tol).all(1)
        elif s['type'] == 'hull':
            P, T = np.asarray(s['points']), np.asarray(s['tris'])
            n = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
            n /= np.linalg.norm(n, axis=1, keepdims=True)
            d = np.einsum('pfk,fk->pf', points[:, None] - P[T[:, 0]][None], n)
            inside |= (d <= tol).all(1)
        elif s['type'] == 'mesh':
            from .lod import surface_distance
            inside |= surface_distance(points, np.asarray(s['points']), np.asarray(s['tris'])) <= tol
    return float(inside.mean())
