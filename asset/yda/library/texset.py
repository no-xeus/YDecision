"""yda.library.texset: a normalised texture set (materials.texels) projected onto texels at physical scale.

A recipe material that names a library source:
  {"source": "ph_blue_metal_plate",          library material id (asset/library/materials/<id>.json)
   "projection": "triplanar" | "x" | "y" | "z",  triplanar (default) blends the three axis planes by |N.a|^sharpness;
                                             one axis projects everything along it (flat panels, directional brushing)
   "tile_m": 2.5 or [w, h],                  metres one tile covers; default the manifest's coverage_m, else an error
   "rotate": 0,                              degrees, turns the pattern in its plane (fibre or brushing direction)
   "offset": [0, 0],                         metres
   "sharpness": 4,
   "tint": [1, 1, 1], "albedo_scale": 1,     multiplied into linear albedo
   "rough_scale": 1, "rough_offset": 0, "metal": null (a number replaces the metal map),
   "normal_strength": 1, "height_m": 0,      height map amplitude in metres (0: the normal map alone carries relief)
   "layers": [...]}                          the usual yda.material layers then wear the result like a preset

Axis planes (u, v, a) are right-handed (u x v = a), and on the far side of each axis u is reversed, so an OpenGL normal
map (+x along u, +y along v, +z out) gives the right world normal on every face. Normals are blended in world space,
then expressed in each texel's own tangent frame (T, B, N from yda.bake.surface_maps), the frame the engine shades with.
The source is filtered to the target texel: a pyramid level is chosen whose texel is at least 2/3 of the target's.
"""
import numpy as np
from . import materials

AXES = {'x': (np.array([0, 0, -1.0]), np.array([0, 1.0, 0]), np.array([1.0, 0, 0])),
        'y': (np.array([1.0, 0, 0]), np.array([0, 0, -1.0]), np.array([0, 1.0, 0])),
        'z': (np.array([1.0, 0, 0]), np.array([0, 1.0, 0]), np.array([0, 0, 1.0]))}
KEYS = {'source', 'projection', 'tile_m', 'rotate', 'offset', 'sharpness', 'tint', 'albedo_scale', 'rough_scale',
        'rough_offset', 'metal', 'normal_strength', 'height_m', 'layers', 'variation', 'scale'}


def _pyramid(tex):
    levels = [tex]
    while min(levels[-1]['albedo'].shape[:2]) > 8:
        t = levels[-1]
        nxt = {}
        for k, v in t.items():
            if k == 'made': continue
            v = v[:v.shape[0] // 2 * 2, :v.shape[1] // 2 * 2]      # odd sizes (Poly Haven sets can be 1024 x 1026) lose one row or column
            nxt[k] = (v[0::2, 0::2] + v[1::2, 0::2] + v[0::2, 1::2] + v[1::2, 1::2]) / 4
        levels.append(nxt)
    return levels


def _bilinear(img, s, t):
    """img (h, w, ...) sampled at tile coordinates s, t (wrapping); +t is up the picture."""
    h, w = img.shape[:2]
    x = s * w - 0.5
    y = (1 - t) * h - 0.5
    x0, y0 = np.floor(x).astype(np.int64), np.floor(y).astype(np.int64)
    fx, fy = x - x0, y - y0
    if img.ndim == 3: fx, fy = fx[:, None], fy[:, None]
    g = lambda yy, xx: img[yy % h, xx % w]
    return (g(y0, x0) * (1 - fx) * (1 - fy) + g(y0, x0 + 1) * fx * (1 - fy)
            + g(y0 + 1, x0) * (1 - fx) * fy + g(y0 + 1, x0 + 1) * fx * fy)


def tile_size(spec, m, period=None):
    t = spec.get('tile_m', m.get('coverage_m'))
    if t is None:
        raise ValueError('material source %s: its physical coverage is unknown; give "tile_m" (metres a tile covers)' % m['id'])
    t = np.broadcast_to(np.asarray(t, float), (2,)).copy()
    if period:      # trim sheets repeat along u every `period` metres: a whole number of tiles fits
        t[0] = period / max(1, round(period / t[0]))
    return t


def project(spec, P, N, Tt, Bt, texel, period=None, tex=None):
    """-> dict(albedo (n,3) linear, rough, metal, ao, height (metres), normal (n,3) tangent space, made [defaults used])."""
    unknown = set(spec) - KEYS - {'preset'}
    if unknown: raise ValueError('material source keys %s unknown; allowed: %s' % (', '.join(sorted(unknown)), ', '.join(sorted(KEYS))))
    m = materials.load(spec['source'])
    tex = tex or materials.texels(m)
    tile = tile_size(spec, m, period)
    h, w = tex['albedo'].shape[:2]
    levels = _pyramid({k: v for k, v in tex.items()})
    src_texel = tile[0] / w
    lv = int(np.clip(np.floor(np.log2(max(texel / (1.5 * src_texel), 1.0))), 0, len(levels) - 1))
    L = levels[lv]
    rot = np.radians(float(spec.get('rotate', 0)))
    cr, sr = np.cos(rot), np.sin(rot)
    off = np.broadcast_to(np.asarray(spec.get('offset', [0, 0]), float), (2,))
    proj = spec.get('projection', 'triplanar')
    if proj not in ('triplanar', 'x', 'y', 'z'): raise ValueError('projection %r: triplanar, x, y or z' % proj)
    axes = 'xyz' if proj == 'triplanar' else proj
    n = len(P)
    acc = {k: np.zeros((n, 3) if k in ('albedo', 'normal') else n) for k in ('albedo', 'rough', 'metal', 'ao', 'height', 'normal')}
    wsum = np.zeros(n)
    k = float(spec.get('sharpness', 4))
    strength = float(spec.get('normal_strength', 1))
    for a in axes:
        u, v, ax = AXES[a]
        side = np.sign(N @ ax); side[side == 0] = 1
        uu = u[None] * side[:, None]                       # reversed on the far side: (uu, v, side*ax) right-handed
        wgt = np.abs(N @ ax) ** k if proj == 'triplanar' else np.ones(n)
        su, sv = (P * uu).sum(1), P @ v
        s = ((cr * su - sr * sv) - off[0]) / tile[0]
        t = ((sr * su + cr * sv) - off[1]) / tile[1]
        smp = {c: _bilinear(L[c], s, t) for c in ('albedo', 'rough', 'metal', 'ao', 'height', 'normal')}
        nm = smp['normal']
        nx, ny = nm[:, 0] * strength, nm[:, 1] * strength
        ex = cr * uu - sr * v[None]                         # the picture's +x and +y in world space: (su, sv) = R^T (s, t)
        ey = sr * uu + cr * v[None]
        world = nx[:, None] * ex + ny[:, None] * ey + nm[:, 2:3] * (side[:, None] * ax[None])
        smp['normal'] = world
        for c in acc: acc[c] += smp[c] * (wgt[:, None] if acc[c].ndim == 2 else wgt)
        wsum += wgt
    wsum = np.maximum(wsum, 1e-9)
    out = {c: acc[c] / (wsum[:, None] if acc[c].ndim == 2 else wsum) for c in acc}
    nw = out['normal'] / np.maximum(np.linalg.norm(out['normal'], axis=1, keepdims=True), 1e-9)
    ts = np.stack([(nw * Tt).sum(1), (nw * Bt).sum(1), (nw * N).sum(1)], 1)
    ts[:, 2] = np.maximum(ts[:, 2], 0.05)
    out['normal'] = ts / np.linalg.norm(ts, axis=1, keepdims=True)
    tint = np.asarray(spec.get('tint', [1, 1, 1]), float) * float(spec.get('albedo_scale', 1))
    out['albedo'] = np.clip(out['albedo'] * tint[None], 0, 1)
    out['rough'] = np.clip(out['rough'] * float(spec.get('rough_scale', 1)) + float(spec.get('rough_offset', 0)), 0.02, 1)
    if spec.get('metal') is not None: out['metal'] = np.full(n, float(spec['metal']))
    out['height'] = (out['height'] - 0.5) * float(spec.get('height_m', 0))
    out['made'] = list(tex.get('made', []))
    out['level'] = lv
    out['tile_m'] = tile.tolist()
    return out
