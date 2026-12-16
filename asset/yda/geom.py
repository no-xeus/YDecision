"""yda.geom: parametric shapes and operations. Every shape returns a yda.mesh.Mesh with natural metric UVs.

Lengths are in metres, angles in degrees, y is up. Shapes sit centred on the origin unless said otherwise.
  box(size, div=1)                              plain box
  rounded_box(size, radius, seg=4, div=1)       box with exactly round edges and corners: the cheap, clean bevel
  cylinder(radius, height, seg=24, caps=True)   standing on y = 0
  lathe(profile, seg=24, start=0, sweep=360, step=None)  profile [(radius, y)] turned about y; radius 0 closes it;
                                                step: longest profile segment (rows for dents and LODs)
  loft(sections, caps=True, closed=True)        sections: list of equal-length point rings
  sweep(path, profile, closed=True, scale=None, up=(0,1,0))   2D profile [(x, y)] carried along a 3D path
  tube(path, radius, seg=12)                    round sweep, for pipes, handles and cables
  icosphere(radius, subdiv=3)                   even triangles, for rocks and organic shapes
  plane(size=(1, 1), div=(1, 1))                xz plane facing +y
  corrugated(width, height, pitch, depth, seg_per_pitch=8)   sine-corrugated sheet in xy facing +z
Operations (return new meshes):
  subdivide(m, levels=1), relax(m, iterations=3, amount=0.5), displace(m, amp, scale, kind='fbm', seed=0, octaves=5,
  axis=None), dent(m, center, radius, depth), flatten(m, below=0.0, axis='y'), taper(m, top=1.0, axis='y'),
  array(m, count, step), radial(m, count, axis='y', start=0), bend(m, angle, axis='y')
"""
import numpy as np
from .mesh import Mesh, merge, transform, matrix, weld, point_normals
from . import noise


def _faces_grid(nv, nu, wrap=False):
    cols = nu if wrap else nu - 1
    i, j = np.meshgrid(np.arange(nv - 1), np.arange(cols), indexing='ij')
    i, j = i.ravel(), j.ravel()
    j1 = (j + 1) % nu
    a, b, c, d = i * nu + j, i * nu + j1, (i + 1) * nu + j1, (i + 1) * nu + j
    return np.concatenate([np.stack([a, b, c], 1), np.stack([a, c, d], 1)])


def surface(G, wrap_u=False, smooth=35.0):
    """Mesh from a grid of points G (rows, cols, 3); rows run along v, columns along u. UVs are arc lengths in metres."""
    G = np.asarray(G, float)
    nv, nu = G.shape[:2]
    if wrap_u: G = np.concatenate([G, G[:, :1]], 1); nu += 1
    du = np.linalg.norm(np.diff(G, axis=1), axis=2)
    U = np.concatenate([np.zeros((nv, 1)), np.cumsum(du, 1)], 1)
    U = np.repeat(U.mean(0, keepdims=True), nv, 0)              # one u per column keeps the columns straight in UV
    dv = np.linalg.norm(np.diff(G, axis=0), axis=2)
    Vv = np.concatenate([np.zeros((1, nu)), np.cumsum(dv, 0)], 0)
    Vv = np.repeat(Vv.mean(1, keepdims=True), nu, 1)
    T = _faces_grid(nv, nu)
    uv = np.stack([U.ravel(), Vv.ravel()], 1)[T]
    m = Mesh(G.reshape(-1, 3), T, uv=uv, smooth=smooth)
    return _orient(weld(m))


def _orient(m):
    """Natural UVs face the same way as the surface: flip u where the uv area is negative."""
    if m.uv is None or not len(m.T): return m
    d1, d2 = m.uv[:, 1] - m.uv[:, 0], m.uv[:, 2] - m.uv[:, 0]
    s = d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]
    uv = m.uv.copy()
    uv[s < 0, :, 0] *= -1
    return m.copy(uv=uv)


def _cap(ring, flip, smooth=35.0):
    ring = np.asarray(ring, float)
    c = ring.mean(0)
    n = len(ring)
    P = np.vstack([ring, c])
    T = np.array([(n, i, (i + 1) % n) for i in range(n)])
    if flip: T = T[:, [0, 2, 1]]
    m = Mesh(P, T, smooth=smooth)
    from .uv import planar_uv
    return planar_uv(m)


def plane(size=(1, 1), div=(1, 1)):
    xs = np.linspace(-size[0] / 2, size[0] / 2, div[0] + 1)
    zs = np.linspace(size[1] / 2, -size[1] / 2, div[1] + 1)
    G = np.stack(np.meshgrid(xs, [0.0], zs, indexing='ij'), -1)[:, 0].transpose(1, 0, 2)
    return surface(G)


def _box_axis(h, r, seg, div):
    """Grid coordinates along one axis of a rounded box face: arcs at both ends, flat in the middle."""
    if r <= 0: return np.linspace(-h, h, div + 1)
    k = max(seg // 2, 1)
    phi = np.radians(np.linspace(45, 0, k + 1))
    arc = -h + r - r * np.tan(phi)
    flat = np.linspace(-h + r, h - r, div + 1)[1:-1]
    return np.concatenate([arc, flat, -arc[::-1]])


def rounded_box(size, radius=0.0, seg=4, div=1):
    h = np.asarray(size, float) / 2
    r = float(min(radius, h.min() * 0.999))
    faces = []
    for axis in range(3):
        for sgn in (1, -1):
            a, b = [(axis + 1) % 3, (axis + 2) % 3] if sgn > 0 else [(axis + 2) % 3, (axis + 1) % 3]
            ca, cb = _box_axis(h[a], r, seg, div), _box_axis(h[b], r, seg, div)
            A, B = np.meshgrid(ca, cb, indexing='ij')
            G = np.zeros(A.shape + (3,))
            G[..., a], G[..., b], G[..., axis] = A, B, sgn * h[axis]
            if r > 0:
                q = np.clip(G, -h + r, h - r)
                d = G - q
                G = q + r * d / np.maximum(np.linalg.norm(d, axis=-1, keepdims=True), 1e-30)
            G = G.transpose(1, 0, 2)    # rows along b, columns along a: counter-clockwise seen from outside
            # Box mapping: each face projects flat, so a decal or a trim reads straight across it.
            T = _faces_grid(*G.shape[:2])
            P = G.reshape(-1, 3)
            uv = np.stack([P[:, a] * (1 if sgn > 0 else 1), P[:, b]], 1)[T]
            faces.append(Mesh(P, T, uv=uv, smooth=35.0))
    m = merge(faces)
    m = weld(m)
    return _orient(m)


def box(size, div=1): return rounded_box(size, 0.0, div=div)


def resample(points, step):
    """Insert points so no segment is longer than step."""
    p = np.asarray(points, float)
    out = [p[0]]
    for a, b in zip(p[:-1], p[1:]):
        k = max(int(np.ceil(np.linalg.norm(b - a) / step)), 1)
        out += [a + (b - a) * (i / k) for i in range(1, k + 1)]
    return np.array(out)


def lathe(profile, seg=24, start=0.0, sweep=360.0, smooth=35.0, step=None):
    prof = np.asarray(profile, float)
    if step: prof = resample(prof, step)
    full = abs(sweep - 360.0) < 1e-9
    ang = np.radians(start + np.linspace(0, sweep, seg + (0 if full else 1), endpoint=not full))
    G = np.stack([prof[:, 0:1] * np.cos(ang)[None], np.repeat(prof[:, 1:2], len(ang), 1), -prof[:, 0:1] * np.sin(ang)[None]], -1)
    m = surface(G, wrap_u=full, smooth=smooth)
    # Faces lying flat across the axis (lids, bottoms) take a flat projection; a turned UV pinches there.
    from .uv import reproject_flat
    return reproject_flat(m, axis=1)


def cylinder(radius, height, seg=24, caps=True, rings=1):
    ys = np.linspace(0, height, rings + 1)
    prof = [(radius, y) for y in ys]
    if caps: prof = [(0, 0)] + prof + [(0, height)]
    return lathe(prof, seg)


def loft(sections, caps=True, closed=True, smooth=35.0):
    S = np.asarray(sections, float)
    m = surface(S, wrap_u=closed, smooth=smooth)
    if closed:   # walls face away from the middle of their rings
        from .mesh import face_normals
        n, a = face_normals(m.P, m.T)
        mids = S.mean(1)
        c = m.P[m.T].mean(1)
        near = mids[np.argmin(np.linalg.norm(c[:, None] - mids[None], axis=2), 1)]
        if ((n * (c - near)).sum(1) * a).sum() < 0: m = m.copy(T=m.T[:, [0, 2, 1]], uv=m.uv[:, [0, 2, 1]])
    if caps and closed:
        a, b = _cap(S[0], flip=False), _cap(S[-1], flip=True)
        # The caps face away from the loft: test against its middle.
        mid = S.reshape(-1, 3).mean(0)
        caps_ = []
        for c, ring in ((a, S[0]), (b, S[-1])):
            from .mesh import face_normals
            n, _ = face_normals(c.P, c.T)
            if (n.mean(0) @ (ring.mean(0) - mid)) < 0: c = c.copy(T=c.T[:, [0, 2, 1]], uv=c.uv[:, [0, 2, 1]])
            caps_.append(c)
        m = weld(merge([m] + caps_))
        m = _orient(m)
    return m


def _frames(path, up):
    path = np.asarray(path, float)
    t = np.gradient(path, axis=0)
    t /= np.linalg.norm(t, axis=1, keepdims=True)
    up = np.asarray(up, float)
    n = np.cross(up if abs(t[0] @ up) < 0.99 else np.array([1.0, 0, 0]), t[0]); n /= np.linalg.norm(n)
    N = [n]
    for i in range(1, len(t)):   # parallel transport: no twist
        n = N[-1] - t[i] * (N[-1] @ t[i]); n /= np.linalg.norm(n); N.append(n)
    N = np.array(N)
    return t, N, np.cross(t, N)


def sweep(path, profile, closed=True, scale=None, up=(0, 1, 0), caps=True, smooth=35.0):
    path = np.asarray(path, float)
    prof = np.asarray(profile, float)
    t, X, Y = _frames(path, up)
    s = np.ones(len(path)) if scale is None else np.interp(np.linspace(0, 1, len(path)), np.linspace(0, 1, len(scale)), scale)
    G = path[:, None] + s[:, None, None] * (prof[None, :, 0:1] * X[:, None] + prof[None, :, 1:2] * Y[:, None])
    if closed and caps: return loft(G, caps=True, closed=True, smooth=smooth)
    return surface(G, wrap_u=closed, smooth=smooth)


def tube(path, radius, seg=12, caps=True):
    a = np.linspace(0, 2 * np.pi, seg, endpoint=False)
    return sweep(path, np.stack([np.cos(a), np.sin(a)], 1) * radius, closed=True, caps=caps, smooth=60.0)


def bezier(points, n=16):
    """Points along a cubic Bezier given by 4 control points."""
    p = np.asarray(points, float)
    t = np.linspace(0, 1, n)[:, None]
    return (1 - t) ** 3 * p[0] + 3 * (1 - t) ** 2 * t * p[1] + 3 * (1 - t) * t ** 2 * p[2] + t ** 3 * p[3]


def icosphere(radius=1.0, subdiv=3):
    g = (1 + 5 ** 0.5) / 2
    P = np.array([(-1, g, 0), (1, g, 0), (-1, -g, 0), (1, -g, 0), (0, -1, g), (0, 1, g), (0, -1, -g), (0, 1, -g),
                  (g, 0, -1), (g, 0, 1), (-g, 0, -1), (-g, 0, 1)], float)
    T = np.array([(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6),
                  (7, 1, 8), (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)])
    m = Mesh(P / np.linalg.norm(P, axis=1, keepdims=True), T, smooth=80.0)
    for _ in range(subdiv):
        m = subdivide(m)
        m = m.copy(P=m.P / np.linalg.norm(m.P, axis=1, keepdims=True))
    return m.copy(P=m.P * radius)


def corrugated(width, height, pitch=0.076, depth=0.018, seg_per_pitch=8):
    n = max(int(round(width / pitch * seg_per_pitch)), 2)
    x = np.linspace(-width / 2, width / 2, n + 1)
    z = depth / 2 * np.sin(2 * np.pi * x / pitch)
    G = np.stack([np.stack([x, np.full_like(x, y), z], 1) for y in (0.0, height)])
    return surface(G, smooth=60.0)


# ---- operations

def subdivide(m, levels=1):
    for _ in range(levels):
        T = m.T
        e = np.sort(T[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), 1)
        u, inv = np.unique(e, axis=0, return_inverse=True)
        mid = len(m.P) + inv.ravel().reshape(-1, 3)
        P = np.vstack([m.P, (m.P[u[:, 0]] + m.P[u[:, 1]]) / 2])
        a, b, c = T[:, 0], T[:, 1], T[:, 2]
        ab, bc, ca = mid[:, 0], mid[:, 1], mid[:, 2]
        T2 = np.concatenate([np.stack(x, 1) for x in ((a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca))])
        uv = None
        if m.uv is not None:
            A, B, C = m.uv[:, 0], m.uv[:, 1], m.uv[:, 2]
            AB, BC, CA = (A + B) / 2, (B + C) / 2, (C + A) / 2
            uv = np.concatenate([np.stack(x, 1) for x in ((A, AB, CA), (AB, B, BC), (CA, BC, C), (AB, BC, CA))])
        r = lambda x: np.tile(x, 4)
        m = Mesh(P, T2, r(m.mat), uv, r(m.chart), r(m.smooth))
    return m


def _neighbours(m):
    e = np.sort(m.T[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), 1)
    e = np.unique(e, axis=0)
    return np.concatenate([e, e[:, ::-1]])


def relax(m, iterations=3, amount=0.5):
    """Laplacian smoothing; open borders stay where they are."""
    e = _neighbours(m)
    from .mesh import edges
    u, count = edges(m.T)
    border = np.zeros(len(m.P), bool); border[u[count == 1].ravel()] = True
    deg = np.bincount(e[:, 0], minlength=len(m.P))
    P = m.P.copy()
    for _ in range(iterations):
        acc = np.zeros_like(P); np.add.at(acc, e[:, 0], P[e[:, 1]])
        avg = acc / np.maximum(deg, 1)[:, None]
        P = np.where(border[:, None], P, P + amount * (avg - P))
    return m.copy(P=P)


def displace(m, amp=0.05, scale=1.0, kind='fbm', seed=0, octaves=5, axis=None, bias=0.0):
    """Move points along their normals (or along axis 'x'/'y'/'z') by amp * noise(point / scale)."""
    q = m.P / scale
    f = {'fbm': lambda: noise.fbm(q, octaves, seed=seed), 'ridged': lambda: noise.ridged(q, octaves, seed=seed) * 2 - 1,
         'cells': lambda: noise.cells(q, seed=seed) * 2 - 1}[kind]()
    d = point_normals(m) if axis is None else np.eye(3)['xyz'.index(axis)][None]
    return m.copy(P=m.P + d * (amp * (f + bias))[:, None])


def dent(m, center, radius, depth):
    c = np.asarray(center, float)
    r = np.linalg.norm(m.P - c, axis=1) / radius
    w = np.where(r < 1, (1 - r * r) ** 2, 0)
    return m.copy(P=m.P - point_normals(m) * (depth * w)[:, None])


def flatten(m, below=0.0, axis='y'):
    a = 'xyz'.index(axis)
    P = m.P.copy(); P[:, a] = np.maximum(P[:, a], below)
    return m.copy(P=P)


def taper(m, top=1.0, axis='y'):
    a = 'xyz'.index(axis)
    lo, hi = m.P[:, a].min(), m.P[:, a].max()
    t = (m.P[:, a] - lo) / max(hi - lo, 1e-12)
    s = 1 + (top - 1) * t
    P = m.P.copy()
    for k in range(3):
        if k != a: P[:, k] *= s
    return m.copy(P=P)


def bend(m, angle, axis='y'):
    """Bend about z: points along `axis` turn through `angle` degrees over the mesh's length."""
    a = 'xyz'.index(axis)
    lo, hi = m.P[:, a].min(), m.P[:, a].max()
    L = max(hi - lo, 1e-12)
    th = np.radians(angle) * (m.P[:, a] - lo) / L
    R = L / max(np.radians(angle), 1e-9)
    P = m.P.copy()
    other = (a + 1) % 3
    x = P[:, other]
    P[:, other] = (R + x) * np.cos(th) - R
    P[:, a] = lo + (R + x) * np.sin(th)
    return m.copy(P=P)


def array(m, count, step):
    return merge([transform(m, matrix(at=np.asarray(step, float) * i)) for i in range(int(count))])


def radial(m, count, axis='y', start=0.0):
    rot = lambda i: [0, 0, 0][:'xyz'.index(axis)] + [start + 360.0 * i / count] + [0, 0, 0]['xyz'.index(axis) + 1:]
    return merge([transform(m, matrix(rot=rot(i)[:3])) for i in range(int(count))])
