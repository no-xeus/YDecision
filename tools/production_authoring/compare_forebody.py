"""Benchmark A comparison: the authored forebody and the MSF-33 study package against the same traced reference
outlines, by rasterising each compiled .yda mesh into the side and top view planes (no renderer involved).

    python3 -B tools/production_authoring/compare_forebody.py
"""
import json, os, sys
import numpy as np
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'asset'))
from yda import export, reference as R, texture          # noqa: E402
from yda.raster import coverage                            # noqa: E402

WS = 'msf33_nose'
STEP = 0.01
MODELS = {
    'sdk': [os.path.join(REPO, 'build', 'workspaces', WS, 'assets', 'msf33_nose_%s.yda' % p) for p in ('forebody', 'radome', 'windscreen', 'canopy', 'frame')],
    'study': [os.path.join(REPO, 'build', 'assets', 'craft', 'msf33_study', f + '.yda') for f in ('msf33_exterior', 'msf33_canopy', 'msf33_canopy_glass', 'msf33_windscreen_glass')],
}


def _placements():
    """asset id -> ship position, from the study's ship definition (pieces authored about a hinge sit at its line)."""
    p = os.path.join(REPO, 'build', 'assets', 'craft', 'msf33_study', 'msf33_study.ship.json')
    out = {}
    if os.path.exists(p):
        def walk(x):
            if isinstance(x, dict):
                if 'id' in x and 'at' in x and 'file' in x: out[x['id']] = np.asarray(x['at'], float)
                for v in x.values(): walk(v)
            elif isinstance(x, list):
                for v in x: walk(v)
        with open(p) as f: walk(json.load(f))
    return out


def tris(files):
    at = _placements()
    out = []
    for f in files:
        g = export.read(f)['lods'][0]
        P = np.asarray(g['P'], float) + at.get(os.path.basename(f)[:-4], 0.0)     # rest pose (closed canopy)
        out.append(P[np.asarray(g['I']).reshape(-1, 3)])
    return np.concatenate(out)


def mask_of(T, ex, ey, lo, hi):
    a = np.stack([T @ ex, T @ ey], -1)                    # (n, 3, 2) plane metres
    n = np.ceil((hi - lo) / STEP).astype(int)
    px = (a - lo) / STEP
    px[..., 1] = n[1] - px[..., 1]                        # raster rows go down
    return coverage(px, int(n[0]), int(n[1])) > 0


def ref_mask(rid, region, lo, hi):
    a = R.annotations(WS, rid); cal = a['calibration']
    n = np.ceil((hi - lo) / STEP).astype(int)
    A, B = np.meshgrid(lo[0] + (np.arange(n[0]) + 0.5) * STEP, hi[1] - (np.arange(n[1]) + 0.5) * STEP)
    pix = R.from_plane(cal, np.c_[A.ravel(), B.ravel()])
    m = np.zeros(len(pix), bool)
    for s in a['silhouettes']: m ^= R._poly_mask(s['polygon'], pix[:, 0], pix[:, 1])
    return m.reshape(n[1], n[0])


def main():
    out_dir = os.path.join(REPO, 'build', 'workspaces', WS, 'compare'); os.makedirs(out_dir, exist_ok=True)
    res = {}
    for rid in ('side', 'top'):
        a = R.annotations(WS, rid); cal = a['calibration']
        ex, ey = np.asarray(cal['plane']['right']), np.asarray(cal['plane']['up'])
        for g in a['regions']:
            b = g['box']
            c = R.to_plane(cal, [[b[0], b[1]], [b[2], b[3]]]); lo, hi = c.min(0), c.max(0)
            ref = ref_mask(rid, g, lo, hi)
            for name, files in MODELS.items():
                missing = [f for f in files if not os.path.exists(f)]
                if missing: res.setdefault(name, {})['missing'] = missing; continue
                m = mask_of(tris(files), ex, ey, lo, hi)[:ref.shape[0], :ref.shape[1]]
                u, i = (m | ref).sum(), (m & ref).sum()
                res.setdefault(name, {})['%s/%s' % (rid, g['id'])] = dict(iou=round(float(i / u), 3), model_only_m2=round(float((m & ~ref).sum() * STEP ** 2), 3),
                                                                        reference_only_m2=round(float((ref & ~m).sum() * STEP ** 2), 3))
                if g['id'] == 'forebody':
                    img = np.ones(ref.shape + (3,), np.float32)
                    img[ref & m] = 0.25; img[ref & ~m] = (0.85, 0.2, 0.2); img[m & ~ref] = (0.2, 0.4, 0.9)
                    texture.png(os.path.join(out_dir, '%s_%s_overlap.png' % (name, rid)), img)
    with open(os.path.join(out_dir, 'forebody_compare.json'), 'w') as f: json.dump(res, f, indent=1)
    keys = sorted({k for v in res.values() for k in v if k != 'missing'})
    print('%-18s %s' % ('region', '  '.join('%-26s' % n for n in res)))
    for k in keys:
        print('%-18s %s' % (k, '  '.join('IoU %.3f  +%.2f / -%.2f m2   ' % (res[n][k]['iou'], res[n][k]['model_only_m2'], res[n][k]['reference_only_m2']) if k in res[n] else '-' for n in res)))
    for n, v in res.items():
        if 'missing' in v: print(n, 'missing', v['missing'])


if __name__ == '__main__':
    main()
