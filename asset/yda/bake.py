"""yda.bake: what the surface is like at each texel, from the render streams (yda.mesh.to_render).

surface_maps(R, size) -> dict: fid (S, S) triangle or -1, mask, P world position, N shading normal, T tangent, B bitangent,
                         uv (S, S, 2) texel centres
curvature(maps, texel_m, blur=2, radius=0.01) -> (S, S) -1 (concave) .. +1 (convex): tanh(curvature * radius)
Voxels(R, res=96): solid voxel model of the mesh (surface plus filled inside)
  .ao(points, normals, reach, rays=32) -> (n,) 1 open .. 0 enclosed
texture_ao(R, maps, size, reach) -> (S, S) ambient occlusion at a quarter of the resolution, filled and upsampled
vertex_ao(R, reach) -> (n,) per render vertex (goes into vertex colour for trims and LODs)
height_normal(h, texel_m, mask) -> (S, S, 3) tangent-space normal from a height map in metres
blend_normals(base, detail) -> whiteout blend of two tangent-space normal maps
"""
import numpy as np
from .raster import raster, dilate


def surface_maps(R, size):
    I = R['I'].astype(np.int64)
    tri = R['UV0'][I] * size
    fid, w = raster(tri, size, size)
    mask = fid >= 0
    f = np.where(mask, fid, 0)
    def interp(A):
        return np.einsum('hwk,hwkc->hwc', w, A[I[f]])
    unit = lambda x: x / np.maximum(np.linalg.norm(x, axis=-1, keepdims=True), 1e-12)
    N = unit(interp(R['N']))
    T = unit(interp(R['Tn'][:, :3]))
    T = unit(T - N * (T * N).sum(-1, keepdims=True))
    sign = R['Tn'][I[f][..., 0], 3][..., None]
    B = np.cross(N, T) * sign
    ys, xs = np.mgrid[0:size, 0:size]
    uv = np.stack([(xs + 0.5) / size, (ys + 0.5) / size], -1)
    return dict(fid=fid, mask=mask, P=interp(R['P']), N=N, T=T, B=B, uv=uv)


def curvature(maps, texel_m, blur=2, radius=0.01):
    P, N, mask = maps['P'], maps['N'], maps['mask']
    acc = np.zeros(mask.shape); cnt = np.zeros(mask.shape)
    for axis in (0, 1):
        dP = np.roll(P, -1, axis) - P
        dN = np.roll(N, -1, axis) - N
        both = mask & np.roll(mask, -1, axis)
        dist = np.linalg.norm(dP, axis=-1)
        near = both & (dist < 3 * texel_m) & (dist > 1e-9)       # neighbours across a seam are elsewhere in space
        k = np.where(near, (dN * dP).sum(-1) / np.maximum(dist * dist, 1e-12), 0)
        acc += k; cnt += near
    c = np.where(cnt > 0, acc / np.maximum(cnt, 1), 0)
    c = np.tanh(c * radius)     # curvature 1/radius gives 0.76: rounded edges of a few cm and less, not broad curves
    c = dilate(c, cnt > 0, 4)
    for _ in range(blur):
        c = (c + np.roll(c, 1, 0) + np.roll(c, -1, 0) + np.roll(c, 1, 1) + np.roll(c, -1, 1)) / 5
    return np.where(mask, c, 0)


def _hemisphere(k):
    i = np.arange(k) + 0.5
    u = i / k
    a = i * 2.39996323
    return np.stack([np.sqrt(u) * np.cos(a), np.sqrt(u) * np.sin(a), np.sqrt(1 - u)], 1)   # cosine weighted


class Voxels:
    def __init__(self, R, res=96, seed=0):
        P, I = R['P'], R['I'].astype(np.int64)
        lo, hi = P.min(0), P.max(0)
        ext = (hi - lo).max()
        self.h = ext / (res - 8)
        self.lo = lo - 4.377 * self.h      # off the grid of round numbers: flat sides never lie on a voxel boundary
        dims = np.ceil((hi - lo) / self.h).astype(int) + 9
        solid = np.zeros(dims, bool)
        a, b, c = P[I[:, 0]], P[I[:, 1]], P[I[:, 2]]
        # A regular barycentric grid finer than half a voxel: no gaps for the flood below to leak through.
        longest = np.maximum(np.maximum(np.linalg.norm(b - a, axis=1), np.linalg.norm(c - b, axis=1)), np.linalg.norm(a - c, axis=1))
        ks = np.clip(np.ceil(longest / (0.4 * self.h)).astype(int), 1, 400)
        pts = []
        for k in np.unique(ks):
            f = np.flatnonzero(ks == k)
            i, j = np.meshgrid(np.arange(k + 1), np.arange(k + 1), indexing='ij')
            keep = i + j <= k
            u, w = (i[keep] / k), (j[keep] / k)
            pts.append((a[f, None] * (1 - u - w)[None, :, None] + b[f, None] * u[None, :, None] + c[f, None] * w[None, :, None]).reshape(-1, 3))
        pts = np.concatenate(pts)
        pts = np.vstack([pts, P])
        q = np.clip(((pts - self.lo) / self.h).astype(int), 0, dims - 1)
        solid[q[:, 0], q[:, 1], q[:, 2]] = True
        # Inside: whatever the outside cannot reach. Flood the empty voxels from the border.
        out = np.zeros(dims, bool)
        out[0], out[-1], out[:, 0], out[:, -1], out[:, :, 0], out[:, :, -1] = True, True, True, True, True, True
        out &= ~solid
        while True:
            grow = out.copy()
            grow[1:] |= out[:-1]; grow[:-1] |= out[1:]
            grow[:, 1:] |= out[:, :-1]; grow[:, :-1] |= out[:, 1:]
            grow[:, :, 1:] |= out[:, :, :-1]; grow[:, :, :-1] |= out[:, :, 1:]
            grow &= ~solid
            if grow.sum() == out.sum(): break
            out = grow
        self.solid = ~out
        self.dims = dims

    def occupied(self, p):
        q = np.floor((p - self.lo) / self.h).astype(int)
        inside = ((q >= 0) & (q < self.dims)).all(-1)
        q = np.clip(q, 0, self.dims - 1)
        return self.solid[q[..., 0], q[..., 1], q[..., 2]] & inside

    def ao(self, points, normals, reach, rays=32, steps=14):
        H = _hemisphere(rays)
        out = np.ones(len(points))
        # Rays start 1.5 voxels off the surface. On a mesh so large that a voxel is a third of the reach or more, the
        # reach cannot be resolved: measure at the grid's own scale instead (otherwise the march runs backwards,
        # occlusion exceeds 1 and powers of 1 - ao go NaN). Meshes up to about 44 m are unchanged.
        reach = max(reach, 3 * self.h)
        t = self.h * 1.5 + (reach - self.h * 1.5) * (np.linspace(0, 1, steps) ** 1.6)
        for s in range(0, len(points), 4096):
            p, n = points[s:s + 4096], normals[s:s + 4096]
            ref = np.where(np.abs(n[:, 1:2]) < 0.9, [[0, 1, 0]], [[1, 0, 0]])
            e = np.cross(ref, n); e /= np.linalg.norm(e, axis=1, keepdims=True)
            g = np.cross(n, e)
            d = H[None, :, 0:1] * e[:, None] + H[None, :, 1:2] * g[:, None] + H[None, :, 2:3] * n[:, None]   # (m, rays, 3)
            start = p + n * self.h * 1.5
            hit = np.full(d.shape[:2], np.inf)
            for tk in t:
                occ = self.occupied(start[:, None] + d * tk)
                hit = np.where(occ & np.isinf(hit), tk, hit)
            vis = np.where(np.isinf(hit), 1.0, np.clip(hit / reach, 0, 1) ** 0.6)
            out[s:s + 4096] = vis.mean(1)
        return out


def default_reach(R):
    ext = np.ptp(R['P'], 0).max()
    return float(np.clip(ext * 0.3, 0.05, 1.5))


def texture_ao(R, maps, size, reach=None, vox=None):
    reach = default_reach(R) if reach is None else reach
    vox = vox or Voxels(R)
    small = max(size // 4, 64)
    m = surface_maps(R, small)
    ao = np.ones(m['mask'].shape)
    ao[m['mask']] = vox.ao(m['P'][m['mask']], m['N'][m['mask']], reach)
    ao = dilate(ao, m['mask'], 6)
    # Bilinear lookup at the full-resolution texel centres.
    x = maps['uv'][..., 0] * small - 0.5; y = maps['uv'][..., 1] * small - 0.5
    x0, y0 = np.clip(np.floor(x).astype(int), 0, small - 1), np.clip(np.floor(y).astype(int), 0, small - 1)
    x1, y1 = np.minimum(x0 + 1, small - 1), np.minimum(y0 + 1, small - 1)
    fx, fy = np.clip(x - x0, 0, 1), np.clip(y - y0, 0, 1)
    v = (ao[y0, x0] * (1 - fx) + ao[y0, x1] * fx) * (1 - fy) + (ao[y1, x0] * (1 - fx) + ao[y1, x1] * fx) * fy
    return np.where(maps['mask'], v, 1.0)


def vertex_ao(R, reach=None, vox=None):
    reach = default_reach(R) if reach is None else reach
    return (vox or Voxels(R)).ao(R['P'], R['N'], reach)


def height_normal(h, texel_m, mask):
    hx = np.zeros_like(h); hy = np.zeros_like(h)
    for axis, out in ((1, hx), (0, hy)):
        fwd, back = np.roll(h, -1, axis), np.roll(h, 1, axis)
        mf, mb = np.roll(mask, -1, axis), np.roll(mask, 1, axis)
        d = np.where(mf & mb, (fwd - back) / 2, np.where(mf, fwd - h, np.where(mb, h - back, 0)))
        out[:] = d / texel_m
    n = np.stack([-hx, -hy, np.ones_like(h)], -1)
    return n / np.linalg.norm(n, axis=-1, keepdims=True)


def blend_normals(base, detail):
    n = np.concatenate([base[..., :2] + detail[..., :2], (base[..., 2] * detail[..., 2])[..., None]], -1)
    return n / np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9)
