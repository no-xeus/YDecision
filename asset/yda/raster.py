"""yda.raster: triangle rasterisation in NumPy, for texture-space bakes, UV checks and previews.

raster(tri, W, H, z=None) -> (face id (H, W) int, -1 where empty; barycentrics (H, W, 3))
  tri: (F, 3, 2) pixel coordinates; pixel (x, y) has its centre at (x + 0.5, y + 0.5).
  z:   optional (F, 3) depths; the nearest wins. Without z, the last triangle wins and `count` says how many covered.
coverage(tri, W, H) -> (H, W) int number of triangles covering each pixel centre (UV overlap checks).
dilate(img, mask, steps) -> img with empty texels filled from their neighbours (texture padding against mip bleeding).
"""
import numpy as np


def _each(tri, W, H):
    lo = np.floor(tri.min(1)).astype(int)
    hi = np.ceil(tri.max(1)).astype(int)
    lo = np.clip(lo, 0, [W, H]); hi = np.clip(hi, 0, [W, H])
    for f in np.flatnonzero((hi[:, 0] > lo[:, 0]) & (hi[:, 1] > lo[:, 1])):
        (x0, y0), (x1, y1) = lo[f], hi[f]
        X, Y = np.meshgrid(np.arange(x0, x1) + 0.5, np.arange(y0, y1) + 0.5)
        a, b, c = tri[f]
        den = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1])
        if abs(den) < 1e-14: continue
        w0 = ((b[1] - c[1]) * (X - c[0]) + (c[0] - b[0]) * (Y - c[1])) / den
        w1 = ((c[1] - a[1]) * (X - c[0]) + (a[0] - c[0]) * (Y - c[1])) / den
        w2 = 1 - w0 - w1
        inside = (w0 >= -1e-9) & (w1 >= -1e-9) & (w2 >= -1e-9)
        if inside.any(): yield f, (slice(y0, y1), slice(x0, x1)), inside, np.stack([w0, w1, w2], -1)


def raster(tri, W, H, z=None):
    tri = np.asarray(tri, float)
    fid = np.full((H, W), -1, np.int64)
    bary = np.zeros((H, W, 3))
    depth = np.full((H, W), np.inf) if z is not None else None
    for f, sl, inside, w in _each(tri, W, H):
        if z is not None:
            # Screen-space barycentrics are linear in 1/z, not in z: interpolating z itself let long triangles (a 4 m
            # wall cap) show through what stands in front of them.
            d = 1 / (w @ (1 / np.asarray(z[f], float)))
            inside = inside & (d < depth[sl])
            depth[sl][inside] = d[inside]
        fid[sl][inside] = f
        bary[sl][inside] = w[inside]
    return fid, bary


def coverage(tri, W, H, strict=1e-4):
    cnt = np.zeros((H, W), np.int32)
    for f, sl, inside, w in _each(np.asarray(tri, float), W, H):
        cnt[sl] += (w > strict).all(-1)
    return cnt


def dilate(img, mask, steps=8):
    img = img.copy(); mask = mask.copy()
    sh = img.shape[:2]
    for _ in range(steps):
        if mask.all(): break
        acc = np.zeros(img.shape); n = np.zeros(sh)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (1, 1), (-1, 1), (1, -1)):
            m = np.roll(mask, (dy, dx), (0, 1))
            acc += np.roll(img * (mask[..., None] if img.ndim == 3 else mask), (dy, dx), (0, 1)); n += m
        new = ~mask & (n > 0)
        div = np.maximum(n, 1)[..., None] if img.ndim == 3 else np.maximum(n, 1)
        img[new] = (acc / div)[new]
        mask = mask | new
    if not mask.all():   # whatever is still empty takes the mean, so no texel is undefined
        img[~mask] = img[mask].mean(0) if mask.any() else 0
    return img
