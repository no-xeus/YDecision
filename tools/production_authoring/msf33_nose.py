"""Benchmark A setup: the MSF-33 forebody workspace's references and measured profiles.

    python3 -B tools/production_authoring/msf33_nose.py [--sheet PATH]

1. Cuts the local three-view sheet into per-view crops (tools/msf33/reference.py) under build/refcrops/ (never committed).
2. Registers the side and top crops as orthographic references of asset/workspaces/msf33_nose (hash only), annotates the
   nose tip and tail end found on each silhouette, and calibrates each view from them, using the study's stations
   (nose z -9.0, nozzles z +8.9).
3. Reads the forebody from the calibrated silhouettes at stations from the nose to z -1.6: top line and belly (side
   view, the nose gear removed), half-width (top view). Writes references/profiles.json: numbers derived from the
   reference, which the modelling scripts loft. The picture itself stays where it is.

Default sheet: ../.YD-msf33/Spacecraft/References/msf33_threeview.png (local only).
"""
import argparse, json, os, sys
import numpy as np

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'asset')); sys.path.insert(0, os.path.join(REPO, 'tools'))
from yda import png, workspace as W, reference as R          # noqa: E402

WS = 'msf33_nose'
Z_NOSE, Z_TAIL = -9.0, 8.9
GAP = 12
STATIONS = [round(z, 2) for z in np.arange(-9.0, -1.59, 0.1)]


def silhouette(path):
    a = png.read(path)[..., :3].astype(int)
    return a.min(2) < 245, a


def ensure_workspace():
    try: return W.load(WS)
    except ValueError:
        ws = W.create(WS, 'spacecraft', 'MSF-33 forebody: nose, chines, radome, canopy, frame, glazing, dorsal transition')
        os.remove(os.path.join(ws['_dir'], 'scripts', '010_start.py'))
        ws['source']['scripts'] = []
        W.save(ws)
        return ws


def setup(sheet):
    from msf33 import reference as cut
    out = os.path.join(REPO, 'build', 'refcrops')
    spans = {r.split('=')[0]: float(r.split('@')[1]) for r in cut.crops(sheet, out)}
    ws = ensure_workspace()
    lengths = {}
    for rid, view, file in (('side', 'left', 'left.png'), ('top', 'top', 'top.png')):
        p = os.path.join(out, file)
        ws = W.load(WS)
        if any(r['id'] == rid for r in ws.get('references', [])):
            ws['references'] = [r for r in ws['references'] if r['id'] != rid]; W.save(ws)
        R.add(WS, rid, p, 'orthographic', view, 'confirmed', notes='MSF-33 three-view crop (tools/msf33/reference.py); third-party, local only')
        m, _ = silhouette(p)
        ys, xs = np.nonzero(m)
        lengths[rid] = (xs.max() - xs.min() if view == 'left' else ys.max() - ys.min()) * spans[view] / m.shape[0]
        if view == 'left':        # nose at the left, image right = aft
            nose = (float(xs.min()), float(np.nonzero(m[:, xs.min()])[0].mean()))
            tail = (float(xs.max()), float(np.nonzero(m[:, xs.max()])[0].mean()))
            R.annotate(WS, rid, [('nose_tip', nose, 'point', 'confirmed'), ('tail_end', tail, 'point', 'confirmed')])
            # the side view's tail point is the nozzle lip; its height is not known independently: take it level
            # with the nose in pixels' own scale (rotation is not fitted from two anchors)
            mpp = (Z_TAIL - Z_NOSE) / (tail[0] - nose[0])
            R.calibrate(WS, rid, {'nose_tip': [0, 0, Z_NOSE], 'tail_end': [0, -(tail[1] - nose[1]) * mpp, Z_TAIL]}, rotation=False)
        else:                     # nose up
            nose = (float(np.nonzero(m[ys.min()])[0].mean()), float(ys.min()))
            tail = (float(np.nonzero(m[ys.max()])[0].mean()), float(ys.max()))
            R.annotate(WS, rid, [('nose_tip', nose, 'point', 'confirmed'), ('tail_end', tail, 'point', 'inferred')])
            R.calibrate(WS, rid, {'nose_tip': [0, 0, Z_NOSE], 'tail_end': [-(tail[0] - nose[0]) * (Z_TAIL - Z_NOSE) / (tail[1] - nose[1]), 0, Z_TAIL]}, rotation=False)
    return out, lengths


def measure(out):
    side = R.annotations(WS, 'side')['calibration']; top = R.annotations(WS, 'top')['calibration']
    ms, _ = silhouette(os.path.join(out, 'left.png')); mt, _ = silhouette(os.path.join(out, 'top.png'))
    rows = []
    for z in STATIONS:
        # side view: the column at this z; image right = +z, up = +y
        px = R.from_plane(side, [[z, 0.0]])[0]
        c = int(round(px[0])) + (1 if z == Z_NOSE else 0)
        col = np.nonzero(ms[:, c])[0]
        if not len(col): continue
        # light glazing in the drawing splits the silhouette: bridge gaps up to GAP px; the fuselage is the longest run
        runs = np.split(col, np.nonzero(np.diff(col) > GAP)[0] + 1)
        body = max(runs, key=len)
        y_top = R.to_plane(side, [[c, body.min() - 0.5]])[0][1]
        runs = np.split(col, np.nonzero(np.diff(col) > 2)[0] + 1)       # the belly: strict, so the gear leg stays apart
        body = max(runs, key=len)
        y_bot = R.to_plane(side, [[c, body.max() + 0.5]])[0][1]
        # top view: the row at this z; image right = +x, up = -z
        q = R.from_plane(top, [[0.0, -z]])[0]
        r = int(round(q[1])) + (1 if z == Z_NOSE else 0)
        row = np.nonzero(mt[r])[0]
        if not len(row): continue
        runs = np.split(row, np.nonzero(np.diff(row) > GAP)[0] + 1)
        centre = R.from_plane(top, [[0.0, -z]])[0][0]
        body = min(runs, key=lambda k: abs((k.min() + k.max()) / 2 - centre))
        xl = R.to_plane(top, [[body.min() - 0.5, r]])[0][0]; xr = R.to_plane(top, [[body.max() + 0.5, r]])[0][0]
        rows.append(dict(z=z, top=round(float(y_top), 4), belly=round(float(y_bot), 4), half_width=round(float((xr - xl) / 2), 4),
                         centre_x=round(float((xr + xl) / 2), 4)))
    # the nose gear leg joins the belly run where it meets the fuselage: a five-station median takes it out
    # glazing dips left after bridging: a closing (max then min over +-1 station) on the top line and the half-width
    for key in ('top', 'half_width'):
        v = np.array([r[key] for r in rows]); n = len(v)
        mx = np.array([v[max(0, i - 1):i + 2].max() for i in range(n)])
        cl = np.array([mx[max(0, i - 1):i + 2].min() for i in range(n)])
        for r, x, raw in zip(rows, cl, v): r[key + '_raw'] = float(raw); r[key] = round(float(x), 4)
    b = np.array([r['belly'] for r in rows])
    for i, r in enumerate(rows):
        r['belly_raw'] = r['belly']; r['belly'] = round(float(np.median(b[max(0, i - 2):i + 3])), 4)
    return rows


def trace(rows):
    """Outlines of the forebody on each reference, traced from the raw silhouette samples (pixels), and the regions
    where the comparison means something: the whole forebody to z -1.9, the nose (to the radome joint), the canopy."""
    side = R.annotations(WS, 'side')['calibration']; top = R.annotations(WS, 'top')['calibration']
    rs = [r for r in rows if r['z'] <= -1.9]
    up = [[r['z'], r['top_raw'] if 'top_raw' in r else r['top']] for r in rs]
    lo = [[r['z'], r['belly']] for r in rs]          # median-filtered: no nose wheel
    poly = R.from_plane(side, up + lo[::-1]).round(1).tolist()
    def box(cal, z0, z1, a0, a1, top_view=False):
        c = R.from_plane(cal, [[a0, -z0], [a1, -z1]] if top_view else [[z0, a0], [z1, a1]])
        return [float(c[:, 0].min()), float(c[:, 1].min()), float(c[:, 0].max()), float(c[:, 1].max())]
    R.annotate(WS, 'side', regions=[('forebody', box(side, -9.05, -1.9, -1.4, 1.8)), ('nose', box(side, -9.05, -6.6, -1.4, 1.0)),
                                    ('canopy', box(side, -5.6, -2.6, 0.6, 1.8))], silhouettes=[('forebody', poly)])
    half = [[r['centre_x'] + r['half_width_raw'] if 'half_width_raw' in r else r['half_width'], -r['z']] for r in rs]
    other = [[r['centre_x'] - (r['half_width_raw'] if 'half_width_raw' in r else r['half_width']), -r['z']] for r in rs]
    poly = R.from_plane(top, half + other[::-1]).round(1).tolist()
    R.annotate(WS, 'top', regions=[('forebody', box(top, -9.05, -1.9, -1.9, 1.9, True)), ('nose', box(top, -9.05, -6.6, -1.0, 1.0, True))],
               silhouettes=[('forebody', poly)])


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--sheet', default=os.path.join(os.path.dirname(REPO), '.YD-msf33', 'Spacecraft', 'References', 'msf33_threeview.png'))
    a = ap.parse_args()
    if not os.path.exists(a.sheet): sys.exit('no reference sheet at %s (it is local only; give --sheet)' % a.sheet)
    out, lengths = setup(a.sheet)
    rows = measure(out)
    # Vertical datum: the sheet cannot say where y = 0 is; the ship's datum is the study's (its cockpit eye, gear and
    # systems depend on it). Shift the side view so its belly over the flat forebody (z -3.4 .. -1.8) meets the study's.
    from msf33 import airframe as af
    flat = [r for r in rows if -3.4 <= r['z'] <= -1.8]
    shift = float(np.mean([af.BELLY(r['z']) - r['belly'] for r in flat]))
    for r in rows:
        for k in ('top', 'belly', 'top_raw', 'belly_raw'):
            if k in r: r[k] = round(r[k] + shift, 4)
    # and calibrate the side view again in that datum, so its landmarks read in ship metres too
    sc = R.annotations(WS, 'side')['calibration']['anchors']
    R.calibrate(WS, 'side', {k: [v[0], v[1] + shift, v[2]] for k, v in sc.items()}, rotation=False)
    ws = W.load(WS)
    side, top = R.annotations(WS, 'side')['calibration'], R.annotations(WS, 'top')['calibration']
    prof = dict(schema='ydprofile/1', source='references side and top, calibrated by tools/production_authoring/msf33_nose.py',
                units='metres, ship axes', side_metres_per_px=side['s'], top_metres_per_px=top['s'],
                note='Silhouette extents: the top line includes the canopy; the belly excludes the nose gear; the half-width '
                     'is the chine tip. Heights: the side view shifted by datum_shift_m so its flat belly (z -3.4 .. -1.8) meets the study\'s belly line.',
                datum_shift_m=round(shift, 4), stations=rows)
    p = os.path.join(ws['_dir'], 'references', 'profiles.json')
    with open(p, 'w') as f: json.dump(prof, f, indent=1); f.write('\n')
    R.annotate(WS, 'top', discrepancies=['at the sheet\'s own scales the top view is %.2f m nose to tail and the side view %.2f m; '
                                         'each view is calibrated alone to the study\'s 17.9 m' % (lengths['top'], lengths['side'])])
    a = R.annotations(WS, 'side')
    a['discrepancies'] = [d for d in a['discrepancies'] if not d['text'].startswith('the side view puts the nose tip')]
    R._save_ann(W.load(WS), 'side', a)
    R.annotate(WS, 'side', discrepancies=['the side view puts the nose tip %.2f m below the study\'s nose (y 0) once the belly datums agree: the drawn nose droops, or the study\'s is level' % (-(rows[0]['top'] + rows[0]['belly']) / 2),
                                          'a ventral fairing under the radome (z -6.9 .. -6.3) deepens the belly by about 0.1 m in the side view only'])
    trace(rows)
    print('datum shift %+.3f m' % shift)
    print('%d stations -> %s; side %.5f m/px, top %.5f m/px' % (len(rows), p, side['s'], top['s']))
    for r in rows[::6]: print('  z %6.2f  top %+.3f  belly %+.3f  half-width %.3f  centre %+.3f' % (r['z'], r['top'], r['belly'], r['half_width'], r['centre_x']))


if __name__ == '__main__':
    main()
