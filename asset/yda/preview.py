"""yda.preview: pictures of a built .yda, drawn on the CPU from the compressed data the engine would load.

contact_sheet(yda_path, png_path, size=384) writes one PNG:
  row 1: three lit views (front three-quarter, back three-quarter, from above)
  row 2: each LOD from the same camera, with its wireframe
  row 3: albedo with the UV layout, normal map, ORM (r ao, g roughness, b metal), collision proxies over the mesh
render(R, maps, eye, target, W, H, ...) -> (H, W, 3) linear image; the lighting is a sun, a sky and GGX, without shadows.
It is a review aid, not the engine's renderer: compare shapes, wear, texel density and LOD pops, not exact colour.
"""
import numpy as np
from . import export, texture
from .raster import raster

SUN = np.array([-0.45, 0.8, 0.4]); SUN /= np.linalg.norm(SUN)


def _look(eye, target):
    f = target - eye; f /= np.linalg.norm(f)
    r = np.cross(f, [0, 1, 0]); r /= np.linalg.norm(r)
    return r, np.cross(r, f), f


def _sample(img, uv):
    h, w = img.shape[:2]
    x = np.mod(uv[..., 0], 1) * w - 0.5; y = np.clip(uv[..., 1], 0, 1) * h - 0.5
    x0 = np.floor(x).astype(int); y0 = np.floor(y).astype(int)
    fx, fy = (x - x0)[..., None], (y - y0)[..., None]
    x0 %= w; x1 = (x0 + 1) % w; y0 = np.clip(y0, 0, h - 1); y1 = np.clip(y0 + 1, 0, h - 1)
    return (img[y0, x0] * (1 - fx) + img[y0, x1] * fx) * (1 - fy) + (img[y1, x0] * (1 - fx) + img[y1, x1] * fx) * fy


def _aces(x):
    return np.clip((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0, 1)


def render(R, maps, eye, target, W, H, fov=35.0, wire=False, flat=None, with_mask=False):
    r, u, f = _look(np.asarray(eye, float), np.asarray(target, float))
    q = R['P'] - eye
    cam = np.stack([q @ r, q @ u, q @ f], 1)
    t = np.tan(np.radians(fov) / 2)
    z = np.maximum(cam[:, 2], 1e-4)
    sx = (cam[:, 0] / (z * t) * 0.5 + 0.5) * W
    sy = (0.5 - cam[:, 1] / (z * t) * 0.5) * H
    I = R['I']
    tri = np.stack([sx, sy], 1)[I]
    e1, e2 = tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0]
    front = (e1[:, 0] * e2[:, 1] - e1[:, 1] * e2[:, 0]) < 0          # counter-clockwise in a y-down image
    keep = np.flatnonzero(front)
    fid, bw = raster(tri[keep], W, H, z[I[keep]])
    mask = fid >= 0
    img = np.zeros((H, W, 3))
    yy = np.linspace(0, 1, H)[:, None, None]
    img[:] = (0.20 - 0.08 * yy) * np.array([1.0, 1.0, 1.05])            # backdrop
    if not mask.any(): return (img, mask) if with_mask else img
    tri_i = I[keep[fid[mask]]]
    w = bw[mask] / z[tri_i]; w /= w.sum(1, keepdims=True)              # perspective-correct
    at = lambda A: np.einsum('nk,nkc->nc', w, A[tri_i])
    unit = lambda v: v / np.maximum(np.linalg.norm(v, axis=-1, keepdims=True), 1e-12)
    N = unit(at(R['N']))
    if flat is not None:
        col = flat * (0.35 + 0.65 * np.clip(N @ SUN, 0, 1))[:, None]
        img[mask] = col
    else:
        T = unit(at(R['Tn'][:, :3])); s = R['Tn'][tri_i[:, 0], 3][:, None]
        B = np.cross(N, T) * s
        uv = at(R['UV0'])
        alb = _sample(maps['albedo'], uv); orm = _sample(maps['orm'], uv); nt = _sample(maps['normal'], uv)
        n = unit(T * nt[:, :1] + B * nt[:, 1:2] + N * nt[:, 2:3])
        vao = at(R['colour'][:, :1].astype(float) / 255)[:, 0]
        ao, rough, metal = orm[:, 0] * vao, np.clip(orm[:, 1], 0.05, 1), orm[:, 2]
        P = at(R['P'])
        v = unit(eye - P)
        h = unit(v + SUN)
        nl, nv, nh, vh = (np.clip(x, 1e-4, 1) for x in ((n * SUN).sum(1), (n * v).sum(1), (n * h).sum(1), (v * h).sum(1)))
        a2 = rough ** 4
        D = a2 / (np.pi * (nh * nh * (a2 - 1) + 1) ** 2)
        k = (rough + 1) ** 2 / 8
        G = nl / (nl * (1 - k) + k) * nv / (nv * (1 - k) + k)
        F0 = 0.04 * (1 - metal[:, None]) + alb * metal[:, None]
        F = F0 + (1 - F0) * ((1 - vh) ** 5)[:, None]
        spec = D[:, None] * G[:, None] * F / (4 * nl * nv)[:, None]
        diff = alb * (1 - metal[:, None]) / np.pi
        sky = np.array([0.40, 0.47, 0.60]) * (0.5 + 0.5 * n[:, 1:2]) + np.array([0.10, 0.09, 0.08]) * (0.5 - 0.5 * n[:, 1:2])
        col = (diff + spec) * nl[:, None] * 3.2 + (diff * np.pi + F0 * 0.25) * sky * ao[:, None]
        img[mask] = col
    if wire:
        b = bw[mask]
        edge = b.min(1) < 0.035
        im = img[mask]; im[edge] = im[edge] * 0.3 + np.array([0.9, 0.6, 0.1]) * 0.7; img[mask] = im
    return (img, mask) if with_mask else img


def _tone(img): return texture.srgb(_aces(img * 0.9))


def _maps(a, size):
    """Decoded texture maps at a preview-friendly mip."""
    lv = a['textures']['albedo']
    k = 0
    while (lv[k][1] > 1024) and k + 1 in lv: k += 1
    n = lv[k][1]
    alb = texture.linear(texture.decode(texture.BC7_SRGB, a['textures']['albedo'][k][2], n)[..., :3] / 255)
    orm = texture.decode(texture.BC7_UNORM, a['textures']['orm'][k][2], n)[..., :3] / 255
    xy = texture.decode(texture.BC5_UNORM, a['textures']['normal'][k][2], n) / 255 * 2 - 1
    nz = np.sqrt(np.clip(1 - (xy ** 2).sum(-1, keepdims=True), 0, 1))
    return dict(albedo=alb, orm=orm, normal=np.concatenate([xy, nz], -1))


def _shape_mesh(s):
    from .collision import _rot
    if s['type'] == 'box':
        c = np.array([[x, y, z] for x in (-1, 1) for y in (-1, 1) for z in (-1, 1)], float)
        P = c * s['half'] @ _rot(s['rot']).T + s['center']
        T = np.array([(0, 1, 3), (0, 3, 2), (4, 6, 7), (4, 7, 5), (0, 4, 5), (0, 5, 1), (2, 3, 7), (2, 7, 6), (0, 2, 6), (0, 6, 4), (1, 5, 7), (1, 7, 3)])
        return P, T
    return np.asarray(s['points']), np.asarray(s['tris'])


def _resize(img, n):
    h, w = img.shape[:2]
    ys = (np.arange(n) * h / n).astype(int); xs = (np.arange(n) * w / n).astype(int)
    return img[ys][:, xs]


def contact_sheet(path, out, size=384):
    a = export.read(path)
    maps = _maps(a, size)
    R0 = a['lods'][0]
    lo, hi = np.asarray(a['header']['bounds_min']), np.asarray(a['header']['bounds_max'])
    c = (lo + hi) / 2
    rad = a['header']['radius']
    dist = rad / np.sin(np.radians(35) / 2) * 1.05
    views = [(-0.75, 0.35, -0.65), (0.75, 0.3, 0.65), (0.25, 0.92, -0.3)]
    eye = lambda d: c + np.asarray(d) / np.linalg.norm(d) * dist
    row1 = [_tone(render(R0, maps, eye(d), c, size, size)) for d in views]
    s2 = size * 3 // 4
    L = sorted(a['lods'])
    row2 = [_tone(render(a['lods'][k], maps, eye(views[0]), c, s2 * 4 // len(L) if len(L) > 4 else s2, s2, wire=True)) for k in L[:4]]
    # Texture sheets: albedo with the UV layout drawn over it.
    alb = _resize(texture.srgb(maps['albedo']), s2).copy()
    I = R0['I']
    if a['meta']['texture']['mode'] == 'atlas':
        uvtri = R0['UV0'][I] * s2
        fid, bw = raster(uvtri, s2, s2)
        m = (fid >= 0) & (bw.min(-1) < 0.04)
        alb[m] = alb[m] * 0.4 + np.array([1.0, 0.75, 0.2]) * 0.6
    nrm = _resize(maps['normal'] * 0.5 + 0.5, s2)
    orm = _resize(maps['orm'], s2)
    col = render(R0, maps, eye(views[0]), c, s2, s2, flat=np.array([0.5, 0.5, 0.5]))
    for s in a['shapes']:
        P, T = _shape_mesh(s)
        Rs = dict(P=P, I=T, N=np.zeros_like(P))
        cn = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
        nrm_v = np.zeros_like(P)
        for k in range(3): np.add.at(nrm_v, T[:, k], cn)
        Rs['N'] = nrm_v / np.maximum(np.linalg.norm(nrm_v, axis=1, keepdims=True), 1e-12)
        over, hit = render(Rs, None, eye(views[0]), c, s2, s2, flat=np.array([0.1, 0.8, 0.3]), with_mask=True)
        col[hit] = col[hit] * 0.45 + over[hit] * 0.55
    row3 = [alb, nrm, orm, _tone(col)]
    W = size * 3
    sheet = np.zeros((size + 2 * s2, W, 3))
    for i, im in enumerate(row1): sheet[:size, i * size:(i + 1) * size] = im
    for row, ims in ((1, row2), (2, row3)):
        x = 0
        for im in ims:
            h, w = im.shape[:2]
            if x + w > W: break
            sheet[size + (row - 1) * s2: size + (row - 1) * s2 + h, x:x + w] = im[..., :3]; x += w
    texture.png(out, sheet)
    return out
