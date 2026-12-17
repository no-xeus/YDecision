"""yda.views: orthographic and perspective inspection sheets of one or more built .yda files placed together.

For checking a model against a three-view reference: the same CPU raster and textures as yda.preview, but with
orthographic front, rear, top, bottom, left and right views at one common scale, two three-quarter perspectives, and
silhouette outlines, so proportions can be compared view by view.

sheet(items, out, size=512, views=VIEWS, ...) -> dict (the picture's facts)
  items: [(path, at (x, y, z), rot (degrees x, y, z))]; asset space, +y up, -z forward (the front view looks along +z).
  Writes one PNG: views in rows of four, each `size` px square, all orthographic views at the same metres per pixel.
  A 1 m grid is drawn behind the orthographic views; every fifth line brighter.
  reference: {view name: png path} drawn under that view at the same scale (the picture's middle at the model's middle,
  `reference_span` metres across), for tracing. A path may end in @METRES, that picture's own span (three-view sheets
  often draw each view at its own scale). The reference's silhouette (whatever is not pure white page) is outlined in
  cyan over the model too, so a model larger than the reference still shows where it oversteps.

CLI: yd-asset views FILE[@x,y,z[@rx,ry,rz]]... -o OUT.png [--size 512] [--views front,top,...] [--flat] [--json]
"""
import json
import numpy as np
from . import export, png, texture
from .preview import _maps, _aces, SUN
from .raster import raster

# name: (direction from the middle to the eye, up), or a perspective eye direction with "persp".
VIEWS = {
    'front': ((0, 0, -1), (0, 1, 0)), 'rear': ((0, 0, 1), (0, 1, 0)),
    'top': ((0, 1, 0), (0, 0, -1)), 'bottom': ((0, -1, 0), (0, 0, -1)),
    'left': ((-1, 0, 0), (0, 1, 0)), 'right': ((1, 0, 0), (0, 1, 0)),
    'front34': ((-0.75, 0.38, -0.62), None), 'rear34': ((0.72, 0.42, 0.62), None),
    # From below, for gear, bays and doors (not in the default sheet).
    'under34': ((-0.62, -0.42, -0.66), None), 'under_rear34': ((0.62, -0.42, 0.66), None),
}
DEFAULT = ['front', 'rear', 'top', 'bottom', 'left', 'right', 'front34', 'rear34']


def _euler(r):
    x, y, z = np.radians(r)
    Rx = np.array([[1, 0, 0], [0, np.cos(x), -np.sin(x)], [0, np.sin(x), np.cos(x)]])
    Ry = np.array([[np.cos(y), 0, np.sin(y)], [0, 1, 0], [-np.sin(y), 0, np.cos(y)]])
    Rz = np.array([[np.cos(z), -np.sin(z), 0], [np.sin(z), np.cos(z), 0], [0, 0, 1]])
    return Rz @ Ry @ Rx          # x first, then y, then z, as recipes' `rot`


def parse_item(s):
    bits = s.split('@')
    at = [float(v) for v in bits[1].split(',')] if len(bits) > 1 else [0, 0, 0]
    rot = [float(v) for v in bits[2].split(',')] if len(bits) > 2 else [0, 0, 0]
    return bits[0], at, rot


def _load(items, flat):
    out = []
    for path, at, rot in items:
        a = export.read(path)
        R = a['lods'][min(a['lods'])]
        M = _euler(rot)
        P = R['P'] @ M.T + np.asarray(at, float)
        N = R['N'] @ M.T
        maps = None if flat else _maps(a, 512)
        surf = a['meta'].get('surface', {})
        glazed = surf.get('kind') == 'glazing'
        out.append(dict(P=P, N=N, I=R['I'], UV=R['UV0'], ao=R['colour'][:, 0].astype(float) / 255, maps=maps, tris=len(R['I']),
                        glazed=glazed, opacity=float(surf.get('opacity', 0.08)) if glazed else 1.0))
    # Glazing goes last, laid over what is behind it.
    return sorted(out, key=lambda m: m.get('glazed', False))


def _basis(view):
    d, up = VIEWS[view]
    f = -np.asarray(d, float); f /= np.linalg.norm(f)       # looking direction
    up = np.asarray(up if up is not None else (0, 1, 0), float)
    r = np.cross(f, up); r /= np.linalg.norm(r)
    return r, np.cross(r, f), f


def _render(meshes, view, mid, span, W, persp_dist=None):
    """Colour (W, W, 3) linear and a depth buffer; orthographic over `span` metres unless persp_dist."""
    r, u, f = _basis(view)
    img = np.zeros((W, W, 3)); depth = np.full((W, W), np.inf); hit = np.zeros((W, W), bool)
    eye = mid - f * (persp_dist or span * 4)
    for m in meshes:
        q = m['P'] - eye
        cx, cy, cz = q @ r, q @ u, q @ f
        if persp_dist:
            t = np.tan(np.radians(32) / 2); z = np.maximum(cz, 1e-3)
            sx = (cx / (z * t) * 0.5 + 0.5) * W; sy = (0.5 - cy / (z * t) * 0.5) * W
        else:
            # Orthographic: depth offset so 1/z interpolation in raster() is near linear over the model.
            z = cz + span * 50
            sx = (cx / span + 0.5) * W; sy = (0.5 - cy / span) * W
        I = m['I']
        if persp_dist:   # nothing at or behind the eye (close-ups stand inside the model's bounds)
            I = I[(cz[I] > 0.05).all(1)]
            if not len(I): continue
        tri = np.stack([sx, sy], 1)[I]
        e1, e2 = tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]
        keep = np.flatnonzero(np.abs(e1[:, 0] * e2[:, 1] - e1[:, 1] * e2[:, 0]) > 1e-9)   # both sides: kit sheets too
        fid, bw = raster(tri[keep], W, W, z[I[keep]])
        mask = fid >= 0
        if not mask.any(): continue
        ti = I[keep[fid[mask]]]
        w = bw[mask] / z[ti]; w /= w.sum(1, keepdims=True)
        d = (w * z[ti]).sum(1)
        nearer = d < depth[mask]
        if not nearer.any(): continue
        at = lambda A: np.einsum('nk,nkc->nc', w, A[ti])     # interpolate a vertex attribute at the covered pixels
        if m.get('glazed'):
            # Front-most glazing only (the CPU sheet does not sort layers), composited as the game does: reflection plus
            # a little tint, stopping `opacity` of what is behind face on and more at grazing angles. No depth write.
            N = at(m['N']); N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-12)
            N = np.where(np.sign((N @ f)[:, None]) > 0, -N, N)
            fr = 0.04 + 0.96 * (1 - np.clip(-(N @ f), 0, 1)) ** 5
            alpha = np.clip(m['opacity'] + (1 - m['opacity']) * fr, 0, 1)[:, None]
            sky = np.array([0.40, 0.47, 0.60]) * (0.5 + 0.5 * N[:, 1:2])
            h = SUN - f; h /= np.linalg.norm(h)
            spec = np.clip(N @ h, 0, 1) ** 400 * 6
            col = sky * fr[:, None] * 2.2 + spec[:, None] + np.array([0.02, 0.025, 0.03]) * alpha
            ys, xs = np.nonzero(mask)
            seen = np.zeros(len(ys), bool)
            order = np.argsort(d)
            _, first = np.unique((ys * W + xs)[order], return_index=True)
            seen[order[first]] = True
            sel = nearer & seen
            ys, xs = ys[sel], xs[sel]
            img[ys, xs] = img[ys, xs] * (1 - alpha[sel]) + col[sel]
            glass_hit = hit.copy(); glass_hit[ys, xs] = True
            depth[ys, xs] = np.where(hit[ys, xs], depth[ys, xs], d[sel])   # silhouette: where only glass is
            hit = glass_hit
            continue
        N = at(m['N']); N /= np.maximum(np.linalg.norm(N, axis=1, keepdims=True), 1e-12)
        facing = np.sign((N @ f)[:, None]); N = np.where(facing > 0, -N, N)      # back faces lit as front
        if m['maps'] is None:
            alb = np.full((len(N), 3), 0.42)
            orm = np.tile([1.0, 0.6, 0.0], (len(N), 1))
        else:
            from .preview import _sample
            uv = at(m['UV']); alb = _sample(m['maps']['albedo'], uv); orm = _sample(m['maps']['orm'], uv)
        ao = orm[:, 0] * (w * m['ao'][ti]).sum(1)
        nl = np.clip(N @ SUN, 0, 1)
        sky = np.array([0.40, 0.47, 0.60]) * (0.5 + 0.5 * N[:, 1:2]) + np.array([0.10, 0.09, 0.08]) * (0.5 - 0.5 * N[:, 1:2])
        v = -f; h = SUN + v; h /= np.linalg.norm(h)
        rough = np.clip(orm[:, 1], 0.05, 1); spec = (np.clip(N @ h, 0, 1) ** (2 / rough ** 4)) * (0.04 + orm[:, 2] * 0.5)
        col = alb * (nl[:, None] * 2.6 + sky * ao[:, None] * 2.2) + spec[:, None] * nl[:, None] * 3
        ys, xs = np.nonzero(mask)
        ys, xs = ys[nearer], xs[nearer]
        img[ys, xs] = col[nearer]; depth[ys, xs] = d[nearer]; hit[ys, xs] = True
    return img, depth, hit


def _outline(depth, hit, step):
    """Silhouettes and creases in depth: pixels next to a jump of more than `step` metres."""
    d = np.where(hit, depth, 1e9)
    e = np.zeros_like(hit)
    for dy, dx in ((0, 1), (1, 0)):
        j = np.abs(d - np.roll(d, (dy, dx), (0, 1))) > step
        e |= j | np.roll(j, (-dy, -dx), (0, 1))
    return e


def sheet(items, out, size=512, views=None, flat=False, reference=None, reference_span=None, focus=None):
    """focus: ((x, y, z), span metres) frames that region instead of the whole placement (close-ups)."""
    views = views or list(DEFAULT)
    meshes = _load(items, flat)
    lo = np.min([m['P'].min(0) for m in meshes], 0); hi = np.max([m['P'].max(0) for m in meshes], 0)
    mid = (lo + hi) / 2
    span = float(np.max(hi - lo)) * 1.08
    if focus is not None:
        mid, span = np.asarray(focus[0], float), float(focus[1])
    tiles = []
    for v in views:
        persp = VIEWS[v][1] is None
        img, depth, hit = _render(meshes, v, mid, span, size, persp_dist=span * 1.9 if persp else None)
        lit = texture.srgb(_aces(img * 0.9))
        back = np.zeros((size, size, 3)); back[:] = (0.16, 0.17, 0.19)
        if not persp:
            px = size / span
            r, u, f = _basis(v)
            ox, oy = mid @ r, mid @ u          # model middle in view axes; grid lines at whole metres of ship space
            for k in range(-40, 41):
                x = int(round((k - ox) * px + size / 2)); y = int(round(size / 2 - (k - oy) * px))
                c = (0.30, 0.31, 0.34) if k % 5 else (0.45, 0.46, 0.50)
                if 0 <= x < size: back[:, x] = c
                if 0 <= y < size: back[y, :] = c
        ref_edge = None
        if not persp and reference and v in reference:
            path, rs = reference[v], reference_span or span
            if '@' in path:
                path, own = path.rsplit('@', 1)
                rs = float(own)
            ref = png.read(path).astype(float) / 255
            if ref.ndim == 2: ref = ref[..., None]
            ref = ref[..., :3] if ref.shape[2] >= 3 else np.repeat(ref[..., :1], 3, 2)
            h, w = ref.shape[:2]
            ys, xs = np.mgrid[0:size, 0:size]
            mx = ((xs - size / 2) / px) / rs * w + w / 2; my = ((ys - size / 2) / px) / rs * w + h / 2
            ok = (mx >= 0) & (mx < w) & (my >= 0) & (my < h)
            sample = ref[np.clip(my, 0, h - 1).astype(int), np.clip(mx, 0, w - 1).astype(int)]
            back[ok] = back[ok] * 0.4 + sample[ok] * 0.6
            solid = ok & (sample.min(2) < 0.985)
            ref_edge = solid ^ (np.roll(solid, 1, 0) & np.roll(solid, -1, 0) & np.roll(solid, 1, 1) & np.roll(solid, -1, 1))
            ref_edge &= solid
        tile = np.where(hit[..., None], lit, back)
        e = _outline(depth, hit, span * 0.02)
        tile[e] = (0.95, 0.75, 0.2)
        if ref_edge is not None:
            tile[ref_edge] = (0.2, 0.9, 1.0)
        tiles.append(tile)
    cols = 4
    rows = (len(tiles) + cols - 1) // cols
    S = np.zeros((rows * size, cols * size, 3))
    for i, t in enumerate(tiles):
        S[(i // cols) * size:(i // cols + 1) * size, (i % cols) * size:(i % cols + 1) * size] = t
    texture.png(out, (np.clip(S, 0, 1) * 255).astype(np.uint8))
    return dict(out=out, views=views, columns=cols, metres_per_pixel=span / size, span_m=span,
                bounds_min=lo.round(3).tolist(), bounds_max=hi.round(3).tolist(), size_m=(hi - lo).round(3).tolist(),
                triangles=int(sum(m['tris'] for m in meshes)))
