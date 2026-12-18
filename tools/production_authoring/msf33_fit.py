"""MSF-33 silhouette fit against Figure 1 (the original sheet), whole aircraft, per view.

    python3 -B tools/production_authoring/msf33_fit.py NAME SHIP_JSON [SHEET]

Rasterises every placed asset of a built ship definition (rest pose, gear down) into the top, side and front views,
normalises each view by its own extent (top and side by length, front by span), as the sheet draws each view at its own
scale, and compares with the sheet's silhouettes cut by tools/msf33/reference.py. Writes
build/msf33_brief/fit_<NAME>.json (IoU, area only in the model or only in the reference, measured extents and the
model's own length/span/height) and fit_<NAME>_<view>.png (grey both, red reference only, blue model only).
"""
import json, os, sys
import numpy as np
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'asset')); sys.path.insert(0, os.path.join(REPO, 'tools'))
from yda import export, png, texture     # noqa: E402
from msf33 import reference as cut       # noqa: E402
OUT = os.path.join(REPO, 'build', 'msf33_brief')
SHEET = '/home/noxeus/.config/.YD-msf33/Spacecraft/References/msf33_threeview.png'
# view: (image right axis, image up axis) in ship axes (x right, y up, z back), with the sign each points
VIEWS = {'top': ((0, 1), (2, -1)), 'left': ((2, 1), (1, 1)), 'front': ((0, -1), (1, 1))}


def euler(deg):
    x, y, z = np.radians(deg)
    Rx = np.array([[1, 0, 0], [0, np.cos(x), -np.sin(x)], [0, np.sin(x), np.cos(x)]])
    Ry = np.array([[np.cos(y), 0, np.sin(y)], [0, 1, 0], [-np.sin(y), 0, np.cos(y)]])
    Rz = np.array([[np.cos(z), -np.sin(z), 0], [np.sin(z), np.cos(z), 0], [0, 0, 1]])
    return Rz @ Ry @ Rx


def triangles(ship_json, skip=()):
    with open(ship_json) as f: ship = json.load(f)
    base = os.path.dirname(ship_json); T = []
    for a in ship['assets']:
        # placed assets, and exterior or component assets at the origin; unplaced interior templates are instanced elsewhere
        if 'at' not in a and a.get('role') not in ('exterior', 'component'): continue
        if any(s in a['id'] for s in skip): continue
        p = os.path.join(base, os.path.basename(a['file']).replace('.json', '.yda'))
        if not os.path.exists(p): continue
        g = export.read(p)['lods'][0]
        P = np.asarray(g['P'], float)
        if a.get('rot'): P = P @ euler(a['rot']).T
        P = P + np.asarray(a.get('at', [0, 0, 0]), float)
        T.append(P[np.asarray(g['I']).reshape(-1, 3)])
    return np.concatenate(T)


def raster(T2, res):
    """Filled triangles (n, 3, 2) on a grid of `res` pixels over their bounds -> mask, (lo, size)."""
    lo, hi = T2.reshape(-1, 2).min(0), T2.reshape(-1, 2).max(0)
    s = (hi - lo).max() / res
    W, H = int(np.ceil((hi[0] - lo[0]) / s)) + 1, int(np.ceil((hi[1] - lo[1]) / s)) + 1
    m = np.zeros((H, W), bool)
    for t in T2:
        q = (t - lo) / s
        x0, y0 = np.floor(q.min(0)).astype(int); x1, y1 = np.ceil(q.max(0)).astype(int)
        if x1 <= x0 or y1 <= y0: continue
        X, Y = np.meshgrid(np.arange(x0, x1) + 0.5, np.arange(y0, y1) + 0.5)
        a, b, c = q
        d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1])
        if abs(d) < 1e-12: continue
        l1 = ((b[1] - c[1]) * (X - c[0]) + (c[0] - b[0]) * (Y - c[1])) / d
        l2 = ((c[1] - a[1]) * (X - c[0]) + (a[0] - c[0]) * (Y - c[1])) / d
        ins = (l1 >= -1e-9) & (l2 >= -1e-9) & (1 - l1 - l2 >= -1e-9)
        m[y0:y1, x0:x1] |= ins
    return m[::-1], s          # row 0 at the top of the picture


def norm_mask(m, along):
    """Crop to the silhouette and scale so its extent along `along` (0 = image x, 1 = image y) is 1000 px."""
    ys, xs = np.nonzero(m)
    m = m[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
    L = m.shape[1] if along == 0 else m.shape[0]
    k = 1000.0 / L
    H, W = int(round(m.shape[0] * k)), int(round(m.shape[1] * k))
    yi = np.minimum((np.arange(H) / k).astype(int), m.shape[0] - 1); xi = np.minimum((np.arange(W) / k).astype(int), m.shape[1] - 1)
    return m[yi][:, xi]


def anchor(m, view):
    """The landmark both silhouettes are put together at (pixels x, y): the nose tip in the top and side views, the
    middle between the wing tips (left- and right-most points) in the front view."""
    ys, xs = np.nonzero(m)
    if view == 'top': r = ys.min(); return float(xs[ys == r].mean()), float(r)
    if view == 'left': c = xs.min(); return float(c), float(ys[xs == c].mean())
    l, r = xs.min(), xs.max()
    return float((l + r) / 2), float((ys[xs == l].mean() + ys[xs == r].mean()) / 2)


def compare(ref, mod, view):
    ar, am = anchor(ref, view), anchor(mod, view)
    pad = 200
    H, W = 2 * max(ref.shape[0], mod.shape[0]) + 2 * pad, 2 * max(ref.shape[1], mod.shape[1]) + 2 * pad
    A = np.zeros((H, W), bool); B = np.zeros((H, W), bool)
    def put(dst, m, a):                         # the anchor at the same canvas point
        oy, ox = int(round(H / 2 - a[1])), int(round(W / 2 - a[0]))
        dst[oy:oy + m.shape[0], ox:ox + m.shape[1]] = m
    put(A, ref, ar); put(B, mod, am)
    ys, xs = np.nonzero(A | B); A, B = A[ys.min():ys.max() + 1, xs.min():xs.max() + 1], B[ys.min():ys.max() + 1, xs.min():xs.max() + 1]
    H, W = A.shape
    inter, uni = (A & B).sum(), (A | B).sum()
    img = np.ones((H, W, 3), np.float32)
    img[A & B] = 0.55; img[A & ~B] = [0.9, 0.2, 0.2]; img[B & ~A] = [0.2, 0.35, 0.9]
    return dict(iou=round(float(inter / uni), 4), ref_only=round(float((A & ~B).sum() / A.sum()), 4),
                model_only=round(float((B & ~A).sum() / A.sum()), 4)), img


def main(name, ship_json, sheet=SHEET):
    os.makedirs(OUT, exist_ok=True)
    crops = os.path.join(OUT, 'crops'); cut.crops(sheet, crops)
    T = triangles(ship_json)
    lo, hi = T.reshape(-1, 3).min(0), T.reshape(-1, 3).max(0)
    rep = dict(model=dict(ship=os.path.relpath(ship_json, REPO), length=round(float(hi[2] - lo[2]), 3), span=round(float(hi[0] - lo[0]), 3),
                          height=round(float(hi[1] - lo[1]), 3), triangles=int(len(T))), views={})
    for view, ((ax, sx), (ay, sy)) in VIEWS.items():
        ref = png.read(os.path.join(crops, view + '.png'))[..., :3].astype(int).min(2) < 245
        T2 = np.stack([T[..., ax] * sx, T[..., ay] * sy], -1)
        mod, _ = raster(T2, 1400)
        along = 1 if view == 'top' else 0
        r, img = compare(norm_mask(ref, along), norm_mask(mod, along), view)
        ys, xs = np.nonzero(ref)
        r['reference_aspect'] = round(float((np.ptp(ys) + 1) / (np.ptp(xs) + 1)), 4)
        ys, xs = np.nonzero(mod); r['model_aspect'] = round(float((np.ptp(ys) + 1) / (np.ptp(xs) + 1)), 4)
        rep['views'][view] = r
        texture.png(os.path.join(OUT, 'fit_%s_%s.png' % (name, view)), img)
        print('%-6s IoU %.3f  reference only %.3f  model only %.3f  aspect ref %.3f model %.3f' % (view, r['iou'], r['ref_only'], r['model_only'], r['reference_aspect'], r['model_aspect']))
    with open(os.path.join(OUT, 'fit_%s.json' % name), 'w') as f: json.dump(rep, f, indent=1)
    print('model', rep['model'])


if __name__ == '__main__':
    main(*sys.argv[1:])
