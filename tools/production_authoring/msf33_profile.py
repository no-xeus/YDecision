"""Side-view upper and lower lines of a built MSF-33 (all placed assets, rest pose) against tools/msf33/master.json.

    python3 -B tools/production_authoring/msf33_profile.py SHIP_JSON [--every 0.05]

Both are normalised by their own length and put together at the nose tip, then given in the manifest's metres
(its frame length), so a row reads: how far above or below the sheet the model's top and bottom are, and its depth.
The model's lower line is its whole silhouette (gear included when down); the manifest's is bridged across gear legs.
"""
import json, os, sys
import numpy as np
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import msf33_fit as fit     # noqa: E402


def model_profile(T, u):
    T2 = np.stack([T[..., 2], T[..., 1]], -1)                 # side: z right (aft), y up
    m, s = fit.raster(T2, 3000)
    ys, xs = np.nonzero(m); x0, x1 = xs.min(), xs.max(); L = x1 - x0
    tip = ys[xs == x0].mean()
    top, low = [], []
    for uu in u:
        c = min(int(round(x0 + uu * L)), x1); col = np.nonzero(m[:, c])[0]
        top.append((tip - col.min()) / L); low.append((tip - col.max()) / L)
    return np.array(top), np.array(low)


def main(ship, every=0.05):
    man = json.load(open(os.path.join(REPO, 'tools', 'msf33', 'master.json')))
    Lf = man['frame']['length']
    rows = [r for r in man['profile'] if abs(r['u'] / every - round(r['u'] / every)) < 1e-6]
    u = np.array([r['u'] for r in rows])
    top, low = model_profile(fit.triangles(ship), u)
    out = []
    print('%5s | %6s %6s %+6s | %6s %6s %+6s | %6s %6s' % ('u', 'top', 'model', 'd', 'low', 'model', 'd', 'depth', 'model'))
    for r, t, l in zip(rows, top * Lf, low * Lf):
        out.append(dict(u=r['u'], top=r['top'], model_top=round(float(t), 3), low=r['low'], model_low=round(float(l), 3)))
        print('%5.2f | %6.3f %6.3f %+6.3f | %6.3f %6.3f %+6.3f | %6.3f %6.3f %s' % (r['u'], r['top'], t, t - r['top'], r['low'], l, l - r['low'],
              r['top'] - r['low'], t - l, '' if r['low_source'] == 'measured' else '(bridged)'))
    dt = np.abs(top * Lf - [r['top'] for r in rows]); dl = np.abs(low * Lf - [r['low'] for r in rows])
    print('mean |d| top %.3f low %.3f m; max top %.3f low %.3f (of %.1f m: %.1f%%, %.1f%%)' % (dt.mean(), dl.mean(), dt.max(), dl.max(), Lf, 100 * dt.max() / Lf, 100 * dl.max() / Lf))
    return out


if __name__ == '__main__':
    a = sys.argv[1:]; ev = float(a[a.index('--every') + 1]) if '--every' in a else 0.05
    main(a[0], ev)
