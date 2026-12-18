"""yda.transfer: what imported files carry, onto the asset's own atlas, texel by texel.

An imported part is drawn with UVs of this pipeline (packed at the class density, with a lightmap set, LODs that keep
its seams), so its own textures are carried across: each texel of the new atlas finds the nearest point of the
imported surface (yda.nearest), takes the source UV there, and samples the source maps. The source normal map is
turned into object space with the source's own tangent frame, then into this asset's tangent space, so detail
survives LOD 0 being decimated from a dense import.

Source(P, T, uv (F,3,2) or None, material (F,) index into materials, materials [importers.Material], normals (F,3,3))
sample(img, uv) -> bilinear, repeating
material_maps(maps, sel, sources, reach) -> dict(hit (k,), albedo (k,3), rough, metal, ao, normal (k,3) object space,
                                                height (k,)) for the texels `sel` of the surface maps
normal_bake(maps, high, reach) -> {"normal": (S,S,3) tangent space, "ao": ones, "coverage"}   CPU high-to-low bake
"""
import numpy as np
from . import mesh as M, nearest


class Source:
    def __init__(self, P, T, uv, material, materials, smooth=60.0):
        self.P, self.T, self.uv, self.material, self.materials = np.asarray(P, float), np.asarray(T, np.int64), uv, np.asarray(material, np.int64), materials
        m = M.Mesh(self.P, self.T, smooth=smooth)
        self.normals = M.corner_normals(m)


def sample(img, uv):
    """img (h, w, c) float, uv (k, 2) with u across and v down the rows -> (k, c), bilinear, repeating. A UDIM map
    (importers.Tiled) samples each point in its own tile, clamped at the tile's edge; a missing tile gives 1 (the
    material's factor alone)."""
    from .importers import Tiled, udim_tile
    if isinstance(img, Tiled):
        uv = np.asarray(uv, float); col, row = udim_tile(uv)
        out = np.ones((len(uv), img.shape[-1]))
        for (c, r), tile in img.tiles.items():
            s = (col == c) & (row == r)
            if s.any(): out[s] = _bilinear(tile, np.column_stack([uv[s, 0] - c, uv[s, 1] + r]), clamp=True)
        return out
    return _bilinear(img, uv)


def _bilinear(img, uv, clamp=False):
    h, w = img.shape[:2]
    x = uv[:, 0] * w - 0.5; y = uv[:, 1] * h - 0.5
    x0 = np.floor(x).astype(np.int64); y0 = np.floor(y).astype(np.int64)
    fx = (x - x0)[:, None]; fy = (y - y0)[:, None]
    if clamp: X0, X1, Y0, Y1 = np.clip(x0, 0, w - 1), np.clip(x0 + 1, 0, w - 1), np.clip(y0, 0, h - 1), np.clip(y0 + 1, 0, h - 1)
    else: X0, X1, Y0, Y1 = x0 % w, (x0 + 1) % w, y0 % h, (y0 + 1) % h
    return (img[Y0, X0] * (1 - fx) * (1 - fy) + img[Y0, X1] * fx * (1 - fy) + img[Y1, X0] * (1 - fx) * fy + img[Y1, X1] * fx * fy)


def _unit(v): return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


def _frames(src, f):
    """Per hit face: tangent (dP/du) and down (dP/dv, v down the image) of the source UVs."""
    p = src.P[src.T[f]]; t = src.uv[f]
    e1, e2 = p[:, 1] - p[:, 0], p[:, 2] - p[:, 0]
    d1, d2 = t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]
    det = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]
    det = np.where(np.abs(det) < 1e-14, 1e-14, det)[:, None]
    T = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) / det
    D = (e2 * d1[:, 0:1] - e1 * d2[:, 0:1]) / det
    return T, D


def material_maps(maps, sel, sources, reach):
    P = maps['P'][sel]
    k = len(P)
    out = dict(hit=np.zeros(k, bool), albedo=np.full((k, 3), 0.5), rough=np.full(k, 0.8), metal=np.zeros(k), ao=np.ones(k),
               normal=maps['N'][sel].copy(), height=np.zeros(k), alpha=np.ones(k))
    best = np.full(k, np.inf)
    for src in sources:
        face, w, dist = nearest.closest(P, src.P, src.T, reach, normals=maps['N'][sel])
        take = (face >= 0) & (dist < best)
        if not take.any(): continue
        best[take] = dist[take]
        idx = np.flatnonzero(take); f = face[take]; wt = w[take]
        out['hit'][idx] = True
        n = _unit((wt[:, :, None] * src.normals[f]).sum(1))
        mids = src.material[f]
        uv = (wt[:, :, None] * src.uv[f]).sum(1) if src.uv is not None else None
        for mi in np.unique(mids):
            mat = src.materials[mi]
            s = mids == mi; ii = idx[s]
            albedo = np.broadcast_to(mat.albedo, (len(ii), 3)).copy()
            rough = np.full(len(ii), float(mat.rough)); metal = np.full(len(ii), float(mat.metal)); ao = np.ones(len(ii))
            nn = n[s]
            if uv is not None:
                u = uv[s]
                if 'albedo' in mat.maps:
                    c = sample(mat.maps['albedo'], u)
                    albedo *= np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)   # images are sRGB
                if 'rough' in mat.maps: rough *= sample(mat.maps['rough'], u)[:, 0]
                if 'metal' in mat.maps: metal *= sample(mat.maps['metal'], u)[:, 0]
                if 'ao' in mat.maps: ao = 1 + float(mat.ao) * (sample(mat.maps['ao'], u)[:, 0] - 1)
                if 'normal' in mat.maps or 'height' in mat.maps:
                    T, D = _frames(src, f[s])
                    T = _unit(T - nn * (T * nn).sum(1, keepdims=True)); D = _unit(D - nn * (D * nn).sum(1, keepdims=True))
                    if 'normal' in mat.maps:
                        t = sample(mat.maps['normal'], u) * 2 - 1
                        x, y, z = t[:, 0] * mat.normal_scale, t[:, 1] * mat.normal_scale * mat.normal_y, np.maximum(t[:, 2], 1e-3)
                        nn = _unit(T * x[:, None] - D * y[:, None] + nn * z[:, None])   # +y is up the image: against v
                    if 'height' in mat.maps:
                        out['height'][ii] = (sample(mat.maps['height'], u)[:, 0] - 0.5) * mat.bump
            out['albedo'][ii], out['rough'][ii], out['metal'][ii], out['ao'][ii], out['normal'][ii] = albedo, rough, metal, ao, nn
            out['alpha'][ii] = mat.alpha
    return out


def to_tangent(maps, sel, n_obj):
    """Object-space normals at texels `sel` -> tangent space of the asset's own frame."""
    T, B, N = maps['T'][sel], maps['B'][sel], maps['N'][sel]
    ts = np.stack([(n_obj * T).sum(-1), (n_obj * B).sum(-1), (n_obj * N).sum(-1)], -1)
    ts[:, 2] = np.maximum(ts[:, 2], 0.05)
    return _unit(ts)


def normal_bake(maps, high, reach):
    """High-poly normals by the nearest point of `high` (a Source) to each texel: no Blender, no rays; good where the
    high surface lies close over the low one, as a cage-limited bake would see it."""
    sel = maps['mask']
    out = np.dstack([np.zeros(sel.shape), np.zeros(sel.shape), np.ones(sel.shape)])
    m = material_maps(maps, sel, [high], reach)
    ts = to_tangent(maps, sel, m['normal'])
    ts[~m['hit']] = [0, 0, 1]
    out[sel] = ts
    return dict(normal=out, ao=np.ones(sel.shape), coverage=float(m['hit'].mean()) if len(m['hit']) else 0.0)
