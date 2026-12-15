"""yda.mesh: the working mesh every yda tool passes around.

Mesh(P, T, mat, uv, chart, smooth)
  P      (V, 3) float64 positions in metres. Asset space: +y up, -z front, origin on the ground at the pivot.
  T      (F, 3) int64 triangles, counter-clockwise seen from outside.
  mat    (F,)   material index into the recipe's material list.
  uv     (F, 3, 2) per-corner UVs, or None. In metres before packing (yda.uv), in [0, 1] after packing.
  chart  (F,)   UV chart id. Faces of one chart share continuous UVs.
  smooth (F,)   the smoothing angle in degrees. Neighbours within it share a normal at a corner.
Functions return new meshes and never change their argument.

merge(meshes), transform(m, M), matrix(at, rot, scale), mirror(m, axis), weld(m, eps)
face_normals(P, T) -> (unit normals, areas)
corner_normals(m) -> (F, 3, 3): area-weighted, big faces win at a corner, so a flat side stays flat.
edges(T) -> (unique undirected edges (E, 2), number of faces on each edge)
to_render(m, uv0, uv1) -> dict of vertex streams with welded corners and MikkTSpace-style tangents, grouped by material.
"""
import numpy as np


class Mesh:
    __slots__ = ('P', 'T', 'mat', 'uv', 'chart', 'smooth')

    def __init__(self, P, T, mat=0, uv=None, chart=0, smooth=35.0):
        self.P = np.asarray(P, float).reshape(-1, 3)
        self.T = np.asarray(T, np.int64).reshape(-1, 3)
        F = len(self.T)
        self.mat = np.broadcast_to(np.asarray(mat, np.int32), (F,)).copy()
        self.uv = None if uv is None else np.asarray(uv, float).reshape(F, 3, -1).copy()   # (F, 3, 2), or (F, 3, 4): uv0 and uv1
        self.chart = np.broadcast_to(np.asarray(chart, np.int32), (F,)).copy()
        self.smooth = np.broadcast_to(np.asarray(smooth, float), (F,)).copy()

    def copy(self, **k):
        d = dict(P=self.P, T=self.T, mat=self.mat, uv=self.uv, chart=self.chart, smooth=self.smooth)
        d.update(k)
        return Mesh(**d)

    def select(self, faces):
        """The mesh made of the given faces (bool mask or indices), unused points dropped."""
        faces = np.asarray(faces)
        if faces.dtype == bool: faces = np.flatnonzero(faces)
        T = self.T[faces]
        used, inv = np.unique(T, return_inverse=True)
        return Mesh(self.P[used], inv.reshape(-1, 3), self.mat[faces], None if self.uv is None else self.uv[faces],
                    self.chart[faces], self.smooth[faces])

    @property
    def bounds(self): return self.P.min(0), self.P.max(0)

    def __repr__(self): return 'Mesh(%d points, %d triangles)' % (len(self.P), len(self.T))


def face_normals(P, T):
    c = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
    a = np.linalg.norm(c, axis=1)
    return c / np.maximum(a, 1e-30)[:, None], a / 2


def merge(meshes):
    meshes = [m for m in meshes if len(m.T)]
    if not meshes: return Mesh(np.zeros((0, 3)), np.zeros((0, 3)))
    off, chart_off, T, ch = 0, 0, [], []
    has_uv = any(m.uv is not None for m in meshes)
    for m in meshes:
        T.append(m.T + off); off += len(m.P)
        ch.append(m.chart + chart_off); chart_off += int(m.chart.max()) + 1
    uv = np.concatenate([m.uv if m.uv is not None else np.zeros((len(m.T), 3, 2)) for m in meshes]) if has_uv else None
    return Mesh(np.concatenate([m.P for m in meshes]), np.concatenate(T), np.concatenate([m.mat for m in meshes]), uv,
                np.concatenate(ch), np.concatenate([m.smooth for m in meshes]))


def matrix(at=(0, 0, 0), rot=(0, 0, 0), scale=(1, 1, 1)):
    """4x4 matrix: scale, then rotate about x, y, z (degrees, in that order), then move."""
    rx, ry, rz = np.radians(rot)
    X = np.array([[1, 0, 0], [0, np.cos(rx), -np.sin(rx)], [0, np.sin(rx), np.cos(rx)]])
    Y = np.array([[np.cos(ry), 0, np.sin(ry)], [0, 1, 0], [-np.sin(ry), 0, np.cos(ry)]])
    Z = np.array([[np.cos(rz), -np.sin(rz), 0], [np.sin(rz), np.cos(rz), 0], [0, 0, 1]])
    M = np.eye(4)
    M[:3, :3] = Z @ Y @ X @ np.diag(np.broadcast_to(np.asarray(scale, float), (3,)))
    M[:3, 3] = at
    return M


def transform(m, M):
    M = np.asarray(M, float)
    P = m.P @ M[:3, :3].T + M[:3, 3]
    if np.linalg.det(M[:3, :3]) < 0:   # a reflection turns the triangles inside out unless their order turns too
        return m.copy(P=P, T=m.T[:, [0, 2, 1]], uv=None if m.uv is None else m.uv[:, [0, 2, 1]])
    return m.copy(P=P)


def mirror(m, axis='x'):
    s = np.ones(3); s['xyz'.index(axis)] = -1
    return transform(m, matrix(scale=s))


def weld(m, eps=1e-5):
    """Join points closer than eps and drop triangles that collapse. Per-corner UVs keep their seams."""
    key = np.round(m.P / eps).astype(np.int64)
    _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    T = inv.ravel()[m.T]
    ok = (T[:, 0] != T[:, 1]) & (T[:, 1] != T[:, 2]) & (T[:, 0] != T[:, 2])
    P = m.P[first]
    _, area = face_normals(P, T)
    ok &= area > 1e-14
    return Mesh(P, T[ok], m.mat[ok], None if m.uv is None else m.uv[ok], m.chart[ok], m.smooth[ok])


def edges(T):
    e = np.sort(T[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), 1)
    u, count = np.unique(e, axis=0, return_counts=True)
    return u, count


def edge_faces(T):
    """For each of the 3F face edges: the undirected edge id, and pairs (face a, face b) that share an edge."""
    e = np.sort(T[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), 1)
    u, eid = np.unique(e, axis=0, return_inverse=True)
    eid = eid.ravel()
    order = np.argsort(eid, kind='stable')
    se = eid[order]
    same = se[1:] == se[:-1]
    a, b = order[:-1][same], order[1:][same]   # consecutive corners on the same edge (pairs, also for fans of 3+)
    return u, eid, a // 3, b // 3, a % 3, b % 3


def _corner_pairs(T):
    """All pairs (corner c, corner d) whose points are the same; c and d run over the 3F corners."""
    cv = T.ravel()
    order = np.argsort(cv, kind='stable')
    sv = cv[order]
    starts = np.r_[0, np.flatnonzero(np.diff(sv)) + 1]
    counts = np.diff(np.r_[starts, len(sv)])
    grp = np.repeat(np.arange(len(starts)), counts)
    rep = counts[grp]
    a = np.repeat(order, rep)
    offs = np.arange(rep.sum()) - np.repeat(np.cumsum(rep) - rep, rep)
    b = order[np.repeat(starts[grp], rep) + offs]
    return a, b


def corner_normals(m):
    n, area = face_normals(m.P, m.T)
    a, b = _corner_pairs(m.T)
    fa, fb = a // 3, b // 3
    keep = (n[fa] * n[fb]).sum(1) > np.cos(np.radians(m.smooth[fa])) - 1e-9
    acc = np.zeros((len(m.T) * 3, 3))
    np.add.at(acc, a[keep], n[fb[keep]] * area[fb[keep], None])
    length = np.linalg.norm(acc, axis=1)
    acc = np.where(length[:, None] > 1e-20, acc / np.maximum(length, 1e-30)[:, None], np.repeat(n, 3, 0))
    return acc.reshape(-1, 3, 3)


def point_normals(m):
    """Area-weighted normal at each point, ignoring smoothing (for displacement)."""
    n, area = face_normals(m.P, m.T)
    acc = np.zeros_like(m.P)
    for k in range(3): np.add.at(acc, m.T[:, k], n * area[:, None])
    return acc / np.maximum(np.linalg.norm(acc, axis=1), 1e-30)[:, None]


def tangents(P, N, UV, I):
    """Per-vertex tangent (x, y, z, sign) from positions, normals, uv and triangles: bitangent = sign * cross(N, T), along +v."""
    e1, e2 = P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]]
    d1, d2 = UV[I[:, 1]] - UV[I[:, 0]], UV[I[:, 2]] - UV[I[:, 0]]
    det = d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]
    r = np.where(np.abs(det) > 1e-20, 1 / np.where(det == 0, 1, det), 0)[:, None]
    tu = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) * r
    tv = (e2 * d1[:, :1] - e1 * d2[:, :1]) * r
    T, B = np.zeros_like(P), np.zeros_like(P)
    for k in range(3): np.add.at(T, I[:, k], tu); np.add.at(B, I[:, k], tv)
    T = T - N * (T * N).sum(1, keepdims=True)
    bad = np.linalg.norm(T, axis=1) < 1e-12
    if bad.any():   # no uv gradient: any vector across the normal
        alt = np.where(np.abs(N[bad, 1:2]) < 0.9, [[0, 1, 0]], [[1, 0, 0]])
        T[bad] = np.cross(alt, N[bad])
    T /= np.linalg.norm(T, axis=1, keepdims=True)
    sign = np.where((np.cross(N, T) * B).sum(1) < 0, -1.0, 1.0)
    return np.column_stack([T, sign])


def to_render(m, uv0, uv1=None, normals=None):
    """Welded vertex streams for the GPU. uv0/uv1 are (F, 3, 2). Triangles are sorted by material.

    Returns dict: P (n,3), N (n,3), Tn (n,4), UV0 (n,2), UV1 (n,2), I (F,3) uint32, mat (F,), source (n,) point index,
    ranges [(material, first index, index count)].
    """
    if uv1 is None: uv1 = uv0
    N = corner_normals(m) if normals is None else normals
    order = np.argsort(m.mat, kind='stable')
    pid = m.T[order].ravel()
    n = N[order].reshape(-1, 3); a = uv0[order].reshape(-1, 2); b = uv1[order].reshape(-1, 2)
    key = np.column_stack([pid, np.round(n * 4096), np.round(a * 65536), np.round(b * 65536)]).astype(np.int64)
    _, first, inv = np.unique(key, axis=0, return_index=True, return_inverse=True)
    I = inv.ravel().reshape(-1, 3).astype(np.uint32)
    P = m.P[pid[first]]
    Nv = n[first] / np.linalg.norm(n[first], axis=1, keepdims=True)
    UV0, UV1 = a[first], b[first]
    Tn = tangents(P, Nv, UV0, I)
    mats = m.mat[order]
    ranges = []
    for mt in np.unique(mats):
        idx = np.flatnonzero(mats == mt)
        ranges.append((int(mt), int(idx[0] * 3), int(len(idx) * 3)))
    return dict(P=P, N=Nv, Tn=Tn, UV0=UV0, UV1=UV1, I=I, mat=mats, source=pid[first], ranges=ranges)
