"""yda.bakecheck: what a compiled .yda's normal map draws, against the surface it was baked from.

The check runs on the built file, after UV regeneration, BC5 compression and the stored tangent frames, so it sees
what the game sees: points spread over LOD 0 by area take the normal map at their UV (mip 0) and turn it into world
space with their interpolated normal and tangent (bitangent = sign * cross(N, T), along +v; texture rows along +v).

world_normals(path, n, seed) -> dict(P, N (geometric), M (normal-mapped), uv, border)
check(path, high_P, high_T, n=4000, reach=None, detail_deg=5, flip_green=False, select=None, border_px=2) -> dict
  (high in the recipe frame; select: points (n, 3) in the file frame -> bool, to report on part of the surface only)
  angle_deg     median and p95 angle between the drawn normal and the high-poly normal (degrees)
  detail        points where the high-poly normal leans more than detail_deg from the low-poly normal
  agree         share of those whose drawn normal leans the same way (inverted maps, swapped tangents drop it)
  inverted      share leaning the opposite way (an inverted green or red channel, a mirrored frame)
  missed        share leaning less than a third as far as the high-poly (detail lost in transfer or compression)
  false_tilt    share of flat points (high-poly within detail_deg) drawn leaning more than 2 * detail_deg (bleeding)
  border        share of the points whose texel is within border_px texels of another chart or empty atlas
  false_tilt_border, false_tilt_inner   false_tilt of the flat points on those texels, and of the rest: bleeding
                across chart borders (padding, dilation, block compression) shows in the first only
  hit           share of points that found the high-poly surface within reach
  mirrored      share of the points whose tangent frame is left-handed (sign -1: a mirrored chart)
flip_green reads the map as if its green channel were inverted: the same numbers a wrongly converted file would give.
edit_map(img (S, S, 2) in -1..1, chart (S, S) labels, -1 empty) -> img changes the map before it is read (tests).
`yd-asset bakecheck FILE.yda --high HIGH.obj|.glb` runs it.
"""
import numpy as np
from . import export, texture, nearest
from .transfer import sample
from .uv import chart_ids


def _unit(v): return v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)


def chart_raster(P, I, uv, size):
    """Chart label per texel of the full-size map (-1 where no triangle covers it)."""
    from .raster import _each
    ch = chart_ids(P, I, uv)
    lab = np.full((size, size), -1, np.int64)
    for f, sl, inside, w in _each(uv[I] * size, size, size):
        sub = lab[sl]; sub[inside] = ch[f]; lab[sl] = sub
    return lab


def near_border(lab, px):
    """Texels within px texels (square) of a texel of another chart or of empty atlas."""
    S = lab.shape[0]; out = np.zeros(lab.shape, bool)
    pad = np.pad(lab, px, constant_values=-1)
    for dy in range(-px, px + 1):
        for dx in range(-px, px + 1):
            out |= pad[px + dy:px + dy + S, px + dx:px + dx + S] != lab
    return out


def world_normals(path, n=4000, seed=0, flip_green=False, border_px=2, edit_map=None):
    a = export.read(path); L = a['lods'][0]; size = a['meta']['texture']['size']
    P, I, N, Tn, uv = L['P'], L['I'], L['N'], L['Tn'], L['UV0']
    area = np.linalg.norm(np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]]), axis=1) / 2
    rng = np.random.default_rng(seed)
    f = rng.choice(len(I), n, p=area / area.sum())
    r1, r2 = rng.random(n), rng.random(n)
    s = np.sqrt(r1); w = np.stack([1 - s, s * (1 - r2), s * r2], 1)
    lerp = lambda X: (X[I[f]] * w[..., None]).sum(1)
    p, nn, t, q = lerp(P), _unit(lerp(N)), lerp(Tn[:, :3]), lerp(uv)
    sign = np.sign(Tn[I[f], 3].sum(1)); sign[sign == 0] = 1
    t = _unit(t - nn * (t * nn).sum(1, keepdims=True))
    b = sign[:, None] * np.cross(nn, t)
    fmt, _, data = a['textures']['normal'][0]
    img = texture.decode(fmt, data, size).astype(float) / 255.0 * 2 - 1
    lab = chart_raster(P, I, uv, size)
    if edit_map is not None: img = np.array(img, float); img[..., :2] = edit_map(img[..., :2].copy(), lab)
    xy = sample(img[..., :2], np.mod(q, 1.0))
    tx = np.clip((np.mod(q, 1.0) * size).astype(int), 0, size - 1)
    border = near_border(lab, border_px)[tx[:, 1], tx[:, 0]] if border_px else np.zeros(n, bool)
    if flip_green: xy[:, 1] = -xy[:, 1]
    z = np.sqrt(np.maximum(1 - (xy ** 2).sum(1), 0))
    m = _unit(xy[:, :1] * t + xy[:, 1:2] * b + z[:, None] * nn)
    return dict(P=p, N=nn, M=m, uv=q, border=border, sign=sign)


def offset(path):
    """The translation the build applied to its sources (recipe frame -> file frame): META pivot_offset."""
    m = export.meta_of(path)
    if 'pivot_offset' in m: return np.asarray(m['pivot_offset'], float)
    if m.get('pivot', 'origin') == 'origin': return np.zeros(3)
    raise ValueError('%s has pivot %r but no pivot_offset (built before tool 1.x): rebuild it to check its bake' % (path, m.get('pivot')))


def check(path, high_P, high_T, n=4000, reach=None, detail_deg=5.0, flip_green=False, seed=0, select=None,
          border_px=2, edit_map=None):
    """high_P in the recipe frame (as the source file); the file's pivot offset is applied here, as the build did."""
    W = world_normals(path, n, seed, flip_green, border_px, edit_map)
    if select is not None:
        keep = np.asarray(select(W['P']), bool)
        if not keep.any(): raise ValueError('bakecheck: select keeps none of the %d points' % n)
        W = {k: v[keep] for k, v in W.items()}
    hp, ht = np.asarray(high_P, float) + offset(path), np.asarray(high_T, np.int64)
    if reach is None: reach = 0.02 * float(np.linalg.norm(hp.max(0) - hp.min(0)))
    face, bary, dist = nearest.closest(W['P'], hp, ht, reach, normals=W['N'])
    hit = face >= 0
    border = W['border'][hit]
    fn = _unit(np.cross(hp[ht[:, 1]] - hp[ht[:, 0]], hp[ht[:, 2]] - hp[ht[:, 0]]))
    H = fn[np.maximum(face, 0)]
    N, M = W['N'][hit], W['M'][hit]; H = H[hit]
    ang = np.degrees(np.arccos(np.clip((M * H).sum(1), -1, 1)))
    lean = lambda X: X - N * (X * N).sum(1, keepdims=True)              # the part across the surface
    lh, lm = lean(H), lean(M)
    tilt_h = np.degrees(np.arcsin(np.clip(np.linalg.norm(lh, axis=1), 0, 1)))
    tilt_m = np.degrees(np.arcsin(np.clip(np.linalg.norm(lm, axis=1), 0, 1)))
    det = tilt_h > detail_deg
    same = (lh * lm).sum(1) > 0
    flat = ~det
    leaning = flat & (tilt_m > 2 * detail_deg)
    share = lambda sel: round(float((leaning & sel).sum() / max((flat & sel).sum(), 1)), 4)
    q = lambda v: [round(float(x), 2) for x in np.percentile(v, (50, 95))] if len(v) else [0.0, 0.0]
    return dict(samples=int(n), hit=round(float(hit.mean()), 4), angle_deg=q(ang), detail=int(det.sum()),
                agree=round(float((same & det & (tilt_m > tilt_h / 3)).sum() / max(det.sum(), 1)), 4),
                inverted=round(float((~same & det & (tilt_m > 1.0)).sum() / max(det.sum(), 1)), 4),
                missed=round(float((det & (tilt_m <= tilt_h / 3)).sum() / max(det.sum(), 1)), 4),
                false_tilt=round(float(leaning.sum() / max(flat.sum(), 1)), 4),
                border=round(float(border.mean()), 4) if len(border) else 0.0,
                false_tilt_border=share(border), false_tilt_inner=share(~border),
                mirrored=round(float((W['sign'][hit] < 0).mean()), 4) if hit.any() else 0.0)
