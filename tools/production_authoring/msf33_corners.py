"""Figure 1 (the original MSF-33 sheet) outline corners per view, for authoring the master landmark manifest.

    python3 -B tools/production_authoring/msf33_corners.py SHEET

Cuts the sheet's top, side (left) and front views (tools/msf33/reference.py), traces each silhouette's outer boundary,
simplifies it (Douglas-Peucker, tolerance in reference pixels) and writes build/msf33_brief/corners_<view>.png
(numbered corners over the crop) and corners.json: each corner in crop pixels and normalised coordinates
(top and side: u = 0 at the nose tip, 1 at the aft-most point, v in the same length units; front: by span).
The sheet is never copied into the repository.
"""
import json, os, sys
import numpy as np
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'asset')); sys.path.insert(0, os.path.join(REPO, 'tools'))
from yda import png, texture        # noqa: E402
from msf33 import reference as cut  # noqa: E402
OUT = os.path.join(REPO, 'build', 'msf33_brief')
TOL = {'top': 2.0, 'left': 1.6, 'front': 1.6}


def boundary(m):
    """Outer boundary of the largest blob, ordered (Moore tracing), as (x, y) pixel corners."""
    H, W = m.shape
    ys, xs = np.nonzero(m)
    i = np.lexsort((xs, ys))[0]; start = (xs[i], ys[i])
    dirs = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
    pts = [start]; cur = start; d = 6
    for _ in range(200000):
        for k in range(8):
            dd = (d + 6 + k) % 8                     # start looking left of the way we came
            nx, ny = cur[0] + dirs[dd][0], cur[1] + dirs[dd][1]
            if 0 <= nx < W and 0 <= ny < H and m[ny, nx]:
                cur = (nx, ny); d = dd; break
        if cur == start: break
        pts.append(cur)
    return np.array(pts, float)


def dp(P, tol):
    def rec(a, b):
        if b <= a + 1: return [a]
        A, B = P[a], P[b]; d = B - A; n = np.hypot(*d) or 1.0
        dist = np.abs(d[0] * (P[a + 1:b, 1] - A[1]) - d[1] * (P[a + 1:b, 0] - A[0])) / n
        k = int(np.argmax(dist))
        if dist[k] > tol: return rec(a, a + 1 + k) + rec(a + 1 + k, b)
        return [a]
    far = int(np.argmax(np.hypot(*(P - P[0]).T)))
    return P[rec(0, far) + rec(far, len(P) - 1) + [len(P) - 1]]


def main(sheet):
    os.makedirs(OUT, exist_ok=True)
    crops = os.path.join(OUT, 'crops'); cut.crops(sheet, crops)
    res = {}
    for view in ('top', 'left', 'front'):
        a = png.read(os.path.join(crops, view + '.png'))[..., :3].astype(int)
        m = a.min(2) < 245
        C = dp(boundary(m), TOL[view])
        ys, xs = np.nonzero(m)
        if view == 'top':      # nose up in the crop
            L = ys.max() - ys.min(); norm = lambda p: [(p[1] - ys.min()) / L, (p[0] - (xs.min() + xs.max()) / 2) / L]
        elif view == 'left':   # nose at the left
            L = xs.max() - xs.min(); norm = lambda p: [(p[0] - xs.min()) / L, (ys.max() - p[1]) / L]
        else:
            L = xs.max() - xs.min(); norm = lambda p: [(p[0] - (xs.min() + xs.max()) / 2) / L, (ys.max() - p[1]) / L]
        res[view] = dict(extent_px=[int(xs.max() - xs.min() + 1), int(ys.max() - ys.min() + 1)],
                         corners=[dict(i=i, px=[round(float(p[0]), 1), round(float(p[1]), 1)], n=[round(float(v), 4) for v in norm(p)]) for i, p in enumerate(C)])
        img = (a.astype(np.float32) / 255) * 0.6 + 0.4
        for i, p in enumerate(C):               # a dot per corner, a short tick count to its right for the index
            x, y = int(p[0]), int(p[1])
            img[max(y - 2, 0):y + 3, max(x - 2, 0):x + 3] = [1, 0, 0]
        texture.png(os.path.join(OUT, 'corners_%s.png' % view), np.clip(img, 0, 1))
        print(view, 'extent px', res[view]['extent_px'], len(C), 'corners')
    with open(os.path.join(OUT, 'corners.json'), 'w') as f: json.dump(res, f, indent=1)


if __name__ == '__main__':
    main(sys.argv[1])
