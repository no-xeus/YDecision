"""MSF-33 master manifest: profiles and landmarks measured from the original sheet (Figure 1 of the production brief).

    python3 -B -m msf33.master SHEET            (from tools/; writes tools/msf33/master.json)

The sheet stays local (Spacecraft/References/msf33_threeview.png, never committed); this file and master.json are the
versioned record of what was measured from it. Normalised station u runs 0 at the nose tip to 1 at the aft-most point
of the side view; z = Z_NOSE + u * (Z_TAIL - Z_NOSE) in the generator's frame (airframe.py), so shape is corrected first
at the current length and the master length (19.00 m, brief) is applied as one scale afterwards.
Heights are metres above the nose tip in the side view; half-widths metres from the centreline in the top view; both
use the length of their own view (the sheet draws each view at its own scale). Lateral positions in the front view use
its span. Each value says where it came from: measured (silhouette), bridged (a gear leg removed by interpolation),
interpreted (read by eye from interior lines, not the silhouette).
"""
import json, math, os, sys
import numpy as np
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', '..', 'asset'))
from yda import png                    # noqa: E402
from . import reference as cut          # noqa: E402
from .airframe import Z_NOSE, Z_TAIL    # noqa: E402

STATIONS = [0, .05, .10, .15, .20, .25, .30, .35, .45, .55, .65, .75, .85, .95, 1.00]   # the brief's shared stations
DU = 0.0025
L_MODEL = Z_TAIL - Z_NOSE
SPAN_MODEL = 14.1


def silhouette(crops, view):
    a = png.read(os.path.join(crops, view + '.png'))[..., :3].astype(int)
    return a.min(2) < 245


def bridge_gear(u, low, max_width=0.07, min_drop=0.012):
    """Gear legs and wheels hang below the belly as narrow drops: find runs where the lower line falls more than
    `min_drop` (length units) below a line through its neighbours and is narrower than `max_width`; interpolate across."""
    low = low.copy(); src = np.array(['measured'] * len(u), object)
    k = int(max_width / DU)
    # the belly either side of a leg stands above it on both sides: a slope has one side at its own height
    base = np.array([min(np.max(low[max(0, i - k):i + 1]), np.max(low[i:i + k + 1])) for i in range(len(u))])
    leg = low < base - min_drop
    i = 0
    while i < len(u):
        if not leg[i]: i += 1; continue
        j = i
        while j < len(u) and leg[j]: j += 1
        a, b = max(i - 2, 0), min(j + 1, len(u) - 1)
        low[a:b + 1] = np.interp(u[a:b + 1], [u[a], u[b]], [low[a], low[b]]); src[a:b + 1] = 'bridged'
        i = j
    return low, src


def side(crops):
    m = silhouette(crops, 'left')
    ys, xs = np.nonzero(m)
    x0, x1 = xs.min(), xs.max(); L = x1 - x0
    nose_y = ys[xs == x0].mean()
    u = np.arange(0, 1 + 1e-9, DU)
    top, low = np.full(len(u), np.nan), np.full(len(u), np.nan)
    for i, uu in enumerate(u):
        c = int(round(x0 + uu * L)); c = min(c, x1)
        col = np.nonzero(m[:, c])[0]
        if len(col): top[i], low[i] = (nose_y - col.min()) / L, (nose_y - col.max()) / L
    wheel = (nose_y - ys.max()) / L                      # ground: the wheel bottoms
    low, src = bridge_gear(u, low)
    return u, top, low, src, wheel


def top_view(crops):
    m = silhouette(crops, 'top')
    ys, xs = np.nonzero(m)
    y0, y1 = ys.min(), ys.max(); L = y1 - y0
    cx = xs[ys == y0].mean()
    u = np.arange(0, 1 + 1e-9, DU); half = np.full(len(u), np.nan); off = np.full(len(u), np.nan)
    for i, uu in enumerate(u):
        r = min(int(round(y0 + uu * L)), y1)
        row = np.nonzero(m[r])[0]
        if len(row): half[i] = (row.max() - row.min() + 1) / 2 / L; off[i] = ((row.max() + row.min()) / 2 - cx) / L
    return u, half, off, (xs.max() - xs.min() + 1) / L


def front(crops):
    """Lateral landmarks in the front view, by span: wing tips, fin tips (the two highest points away from the
    centre), fin roots (where each fin's inner edge meets the body below its tip), nacelle outer edges."""
    m = silhouette(crops, 'front')
    ys, xs = np.nonzero(m)
    l, r = xs.min(), xs.max(); S = r - l; cx = (l + r) / 2
    out = {}
    top = np.array([np.nonzero(m[:, c])[0].min() if m[:, c].any() else m.shape[0] for c in range(m.shape[1])])
    for side_, sel in (('port', np.arange(l, int(cx - 0.08 * S))), ('starboard', np.arange(int(cx + 0.08 * S), r + 1))):
        c = sel[np.argmin(top[sel])]
        out['fin_tip_' + side_] = dict(x=round(float((c - cx) / S), 4), y_above_wingtip=None, px=[int(c), int(top[c])])
    wt = (ys[xs == l].mean() + ys[xs == r].mean()) / 2
    for k, v in out.items(): v['y_above_wingtip'] = round(float((wt - v['px'][1]) / S), 4)
    crown = int(np.argmin(top[int(cx - 0.05 * S):int(cx + 0.05 * S)])) + int(cx - 0.05 * S)
    out['crown'] = dict(x=round(float((crown - cx) / S), 4), y_above_wingtip=round(float((wt - top[crown]) / S), 4),
                        note='perspective from above inflates it: not used for heights')
    out['height_over_span'] = round(float((ys.max() - ys.min() + 1) / S), 4)
    return out


def main(sheet):
    crops = os.path.join(HERE, '..', '..', 'build', 'msf33_brief', 'crops'); cut.crops(sheet, crops)
    u, top, low, src, wheel = side(crops)
    ut, half, off, span_len = top_view(crops)
    fr = front(crops)
    z = Z_NOSE + u * L_MODEL
    rows = [dict(u=round(float(a), 4), z=round(float(b), 4), top=round(float(t * L_MODEL), 4), low=round(float(l_ * L_MODEL), 4),
                 low_source=s, half=round(float(h * L_MODEL), 4)) for a, b, t, l_, s, h in zip(u, z, top, low, src, half)]
    man = dict(schema='ydmaster/1', source='Figure 1: Spacecraft/References/msf33_threeview.png (local, third-party, not committed)',
               frame=dict(axes='ship: x starboard, y up, z aft; metres', z_nose=Z_NOSE, z_tail=Z_TAIL, length=L_MODEL,
                          y0='nose tip (side view)', note='master length 19.00 m is one scale of these numbers'),
               master=dict(length=19.0, span=14.8, span_over_length_sheet=round(float(span_len), 4),
                           height_gear_down_over_length_sheet=round(float(-wheel + np.nanmax(top)), 4) if False else None),
               ground=dict(y=round(float(wheel * L_MODEL), 4), source='measured: wheel bottoms in the side view'),
               stations=[r for r in rows if any(abs(r['u'] - s) < 1e-9 for s in STATIONS)],
               profile=rows, front=fr)
    man['master']['height_gear_down_over_length_sheet'] = round(float(np.nanmax(top) - wheel), 4)
    with open(os.path.join(HERE, 'master.json'), 'w') as f: json.dump(man, f, indent=1); f.write('\n')
    print('span/length %.4f  height/length %.4f (gear down)  ground y %.3f m' % (span_len, man['master']['height_gear_down_over_length_sheet'], man['ground']['y']))
    print('bridged stations: %d' % sum(r['low_source'] == 'bridged' for r in rows))
    print('%5s %7s %7s %7s %7s' % ('u', 'z', 'top', 'low', 'half'))
    for r in man['stations']: print('%5.2f %7.3f %7.3f %7.3f %7.3f %s' % (r['u'], r['z'], r['top'], r['low'], r['half'], '' if r['low_source'] == 'measured' else r['low_source']))
    print('front:', json.dumps({k: v for k, v in fr.items() if k != 'crown'}))


if __name__ == '__main__':
    main(sys.argv[1])
