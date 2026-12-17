"""yda.reference: reference pictures for an authoring workspace (PA2), and how far the model is from them.

A reference is registered in workspace.json (id, file, sha256, size, kind, view, confidence, notes, crop, local_only) and
annotated in references/<id>.json (schema ydref/1):
  landmarks     [{id, px: [x, y], kind: point|edge|curve, confidence}]     pixels of the picture, top-left origin
  regions       [{id, box: [x0, y0, x1, y1]}]                               where a comparison is meaningful (nose, canopy)
  silhouettes   [{id, polygon: [[x, y], ...]}]                              a traced outline, for silhouette comparison
  discrepancies [{time, text}]                                              disagreements inside the reference, kept as found
  calibration   {anchors, view, s, rotation_deg, t, residual_m, ...}        pixel -> metres in the view plane

The picture itself is never copied: third-party references stay where they are (local_only), and the workspace records
the hash, so a different file under the same name is noticed (REFERENCE_CHANGED). Calibration fits a similarity from
pixels to the view plane of an orthographic view (the studio's camera axes, in ship metres) from two or more anchor
landmarks whose ship positions are known; the residual at the anchors says how well the picture agrees with itself.
Comparison projects the model's landmarks into that plane (error in metres per landmark) and, given a studio
silhouette capture of the same view, measures silhouette IoU inside each region against the traced outline.
"""
import datetime, hashlib, json, os
import numpy as np

SCHEMA = 'ydref/1'
# view -> (direction to the eye, image up), Blender axes as in ydb.studio.VIEWS; kept here so this runs without Blender
VIEWS = {'front': ((0, 1, 0), (0, 0, 1)), 'rear': ((0, -1, 0), (0, 0, 1)), 'left': ((-1, 0, 0), (0, 0, 1)), 'right': ((1, 0, 0), (0, 0, 1)),
         'top': ((0, 0, 1), (0, 1, 0)), 'bottom': ((0, 0, -1), (0, 1, 0))}


def _ship(v): return np.array([v[0], v[2], -v[1]], float)      # Blender (x, y, z) -> ship (x, z, -y)


def plane(view):
    """Ship-axis unit vectors of image right and image up for an orthographic view."""
    if view not in VIEWS: raise ValueError('REFERENCE_VIEW: %r is not an orthographic view (%s)' % (view, ', '.join(VIEWS)))
    d, up = (np.array(x, float) for x in VIEWS[view])
    right = np.cross(-d, up)
    return _ship(right), _ship(up)


def _sha(p):
    h = hashlib.sha256()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''): h.update(b)
    return h.hexdigest()


def _image_size(p):
    with open(p, 'rb') as f: head = f.read(64 * 1024)
    if head[:8] == b'\x89PNG\r\n\x1a\n': return [int.from_bytes(head[16:20], 'big'), int.from_bytes(head[20:24], 'big')]
    if head[:4] == b'RIFF' and head[8:12] == b'WEBP':
        c = head[12:16]
        if c == b'VP8X': return [1 + int.from_bytes(head[24:27], 'little'), 1 + int.from_bytes(head[27:30], 'little')]
        if c == b'VP8 ': return [int.from_bytes(head[26:28], 'little') & 0x3fff, int.from_bytes(head[28:30], 'little') & 0x3fff]
        if c == b'VP8L':
            b = int.from_bytes(head[21:25], 'little'); return [(b & 0x3fff) + 1, ((b >> 14) & 0x3fff) + 1]
    if head[:2] == b'\xff\xd8':
        i = 2
        while i + 9 < len(head):
            if head[i] != 0xff: i += 1; continue
            m = head[i + 1]; n = int.from_bytes(head[i + 2:i + 4], 'big')
            if m in (0xc0, 0xc1, 0xc2): return [int.from_bytes(head[i + 7:i + 9], 'big'), int.from_bytes(head[i + 5:i + 7], 'big')]
            i += 2 + n
    return None


def _ws(w):
    from . import workspace as W
    return W.load(w) if isinstance(w, str) else w


def _entry(ws, rid):
    for r in ws.get('references', []):
        if r['id'] == rid: return r
    raise ValueError('REFERENCE_UNKNOWN: %s has no reference %r' % (ws['id'], rid))


def _ann_path(ws, r): return os.path.join(ws['_dir'], r.get('annotations', 'references/%s.json' % r['id']))


def annotations(ws, rid):
    ws = _ws(ws); r = _entry(ws, rid); p = _ann_path(ws, r)
    if os.path.exists(p):
        with open(p) as f: a = json.load(f)
    else:
        a = dict(schema=SCHEMA, reference=rid, landmarks=[], regions=[], silhouettes=[], discrepancies=[])
    return a


def _save_ann(ws, rid, a):
    r = _entry(ws, rid); p = _ann_path(ws, r)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, 'w') as f: json.dump(a, f, indent=1); f.write('\n')


def _resolve(ws, r):
    from .workspace import REPO
    f = r['file']
    return f if os.path.isabs(f) else os.path.join(REPO, f)


def add(ws, rid, file, kind, view, confidence='provisional', notes='', crop=None):
    from . import workspace as W
    ws = _ws(ws)
    if kind not in W.REF_KINDS: raise ValueError('REFERENCE_KIND: %r: one of %s' % (kind, ', '.join(W.REF_KINDS)))
    if confidence not in W.CONFIDENCE: raise ValueError('CONFIDENCE: %r: one of %s' % (confidence, ', '.join(W.CONFIDENCE)))
    if not os.path.exists(file): raise FileNotFoundError('REFERENCE_MISSING: %s' % file)
    if any(r['id'] == rid for r in ws.get('references', [])): raise ValueError('REFERENCE_EXISTS: %s already has %r' % (ws['id'], rid))
    a = os.path.abspath(file)
    rel = os.path.relpath(a, W.REPO)
    entry = dict(id=rid, file=a if rel.startswith('..') else rel, sha256=_sha(a), size_px=_image_size(a), kind=kind, view=view,
                 confidence=confidence, notes=notes, local_only=True, added=datetime.date.today().isoformat(),
                 annotations='references/%s.json' % rid)
    if crop: entry['crop'] = [float(x) for x in crop]
    ws.setdefault('references', []).append(entry); W.save(ws)
    if not os.path.exists(_ann_path(ws, entry)): _save_ann(ws, rid, annotations(ws, rid))
    return entry


def check(ws, rid):
    """Problems with a registered picture: missing here (fine for a local-only reference, but no comparison), or changed."""
    ws = _ws(ws); r = _entry(ws, rid); p = _resolve(ws, r)
    if not os.path.exists(p): return ['REFERENCE_MISSING: %s is not on this machine (local-only references are not shared)' % r['file']]
    if _sha(p) != r['sha256']: return ['REFERENCE_CHANGED: %s no longer matches the hash recorded when it was added' % r['file']]
    return []


def annotate(ws, rid, landmarks=(), regions=(), silhouettes=(), discrepancies=()):
    """landmarks: (id, (px, py), kind, confidence); regions: (id, (x0, y0, x1, y1)); silhouettes: (id, [(x, y)...]); discrepancies: text."""
    ws = _ws(ws); a = annotations(ws, rid)
    def put(lst, item):
        lst[:] = [x for x in lst if x['id'] != item['id']] + [item]
    for lid, px, kind, conf in landmarks:
        put(a['landmarks'], dict(id=lid, px=[float(px[0]), float(px[1])], kind=kind or 'point', confidence=conf or 'provisional'))
    for gid, box in regions: put(a['regions'], dict(id=gid, box=[float(x) for x in box]))
    for sid, poly in silhouettes: put(a['silhouettes'], dict(id=sid, polygon=[[float(x), float(y)] for x, y in poly]))
    seen = {d['text'] for d in a['discrepancies']}
    for t in discrepancies:
        if t not in seen: a['discrepancies'].append(dict(time=datetime.datetime.now().isoformat(timespec='seconds'), text=t)); seen.add(t)
    cal = a.get('calibration')
    if cal and any(lid in cal['anchors'] for lid, *_ in landmarks):
        a.pop('calibration', None)                       # an anchor moved: calibrate again
    _save_ann(ws, rid, a)
    return a


def _similarity(q, p, rotation=True):
    """Least squares p ~ s R q + t (2D). -> s, angle, t."""
    qm, pm = q.mean(0), p.mean(0); Q, P = q - qm, p - pm
    if rotation:
        H = Q.T @ P; U, S, Vt = np.linalg.svd(H)
        D = np.diag([1, np.sign(np.linalg.det(Vt.T @ U.T))])
        R = Vt.T @ D @ U.T
        s = float((S * np.diag(D)).sum() / (Q ** 2).sum())
    else:
        R = np.eye(2); s = float((Q * P).sum() / (Q ** 2).sum())
    return s, R, pm - s * R @ qm


def calibrate(ws, rid, anchors, rotation=True):
    """anchors: {landmark id: ship xyz}. Fits pixels -> view-plane metres; stores and returns the calibration."""
    ws = _ws(ws); r = _entry(ws, rid); a = annotations(ws, rid)
    if r.get('kind') != 'orthographic': raise ValueError('REFERENCE_KIND: only orthographic references calibrate to metres (this one is %s)' % r.get('kind'))
    ex, ey = plane(r['view'])
    lm = {l['id']: l for l in a['landmarks']}
    missing = [k for k in anchors if k not in lm]
    if missing: raise ValueError('ANCHOR_UNKNOWN: %s not annotated on %s' % (', '.join(missing), rid))
    if len(anchors) < 2: raise ValueError('ANCHORS: two or more anchors are needed')
    ids = sorted(anchors)
    q = np.array([[lm[k]['px'][0], -lm[k]['px'][1]] for k in ids])          # image up is +
    P3 = np.array([anchors[k] for k in ids], float)
    p = np.c_[P3 @ ex, P3 @ ey]
    s, R, t = _similarity(q, p, rotation and len(ids) > 2)
    res = np.linalg.norm((s * (R @ q.T)).T + t - p, axis=1)
    cal = dict(view=r['view'], anchors={k: list(map(float, anchors[k])) for k in ids}, s=s, R=R.tolist(), t=t.tolist(),
               metres_per_px=s, rotation_deg=float(np.degrees(np.arctan2(R[1, 0], R[0, 0]))),
               residual_m={k: float(v) for k, v in zip(ids, res)}, residual_max_m=float(res.max()),
               plane=dict(right=ex.tolist(), up=ey.tolist()), time=datetime.datetime.now().isoformat(timespec='seconds'))
    a['calibration'] = cal; _save_ann(ws, rid, a)
    from . import workspace as W
    r['calibration'] = dict(metres_per_px=s, residual_max_m=cal['residual_max_m']); W.save(ws)
    return cal


def to_plane(cal, px):
    q = np.c_[np.asarray(px, float)[:, 0], -np.asarray(px, float)[:, 1]]
    return (cal['s'] * (np.asarray(cal['R']) @ q.T)).T + np.asarray(cal['t'])


def from_plane(cal, ab):
    R = np.asarray(cal['R']); q = (R.T @ ((np.asarray(ab, float) - np.asarray(cal['t'])) / cal['s']).T).T
    return np.c_[q[:, 0], -q[:, 1]]


def _poly_mask(poly, X, Y):
    """Even-odd fill of a polygon over grid coordinates X, Y."""
    inside = np.zeros(X.shape, bool)
    P = np.asarray(poly, float); n = len(P)
    for i in range(n):
        (x0, y0), (x1, y1) = P[i], P[(i + 1) % n]
        cond = (y0 > Y) != (y1 > Y)
        with np.errstate(divide='ignore', invalid='ignore'):
            xi = x0 + (Y - y0) * (x1 - x0) / (y1 - y0)
        inside ^= cond & (X < xi)
    return inside


def capture_mask(shot, cap_dir):
    """The studio silhouette shot as a function of view-plane metres: -> (sample(ab) -> bool array)."""
    from . import png
    img = png.read(os.path.join(cap_dir, shot['file']))[..., :3].mean(-1)
    occupied = img < 128                                          # silhouettes are black on white
    c = shot['camera']; w, h = c['size']; mpp = c['metres_per_px']
    right, up = _ship(c['right']), _ship(c['up']); centre = _ship(c['frame'][0])
    def sample(points3=None, ab=None, ex=None, ey=None):
        # ab: view-plane coordinates (ex, ey basis); express the camera's right/up in it
        cr = np.array([right @ ex, right @ ey]); cu = np.array([up @ ex, up @ ey]); c0 = np.array([centre @ ex, centre @ ey])
        d = ab - c0
        col = (d @ cr) / mpp + w / 2 - 0.5; row = h / 2 - 0.5 - (d @ cu) / mpp
        ci, ri = np.round(col).astype(int), np.round(row).astype(int)
        ok = (ci >= 0) & (ci < w) & (ri >= 0) & (ri < h)
        out = np.zeros(len(ab), bool); out[ok] = occupied[ri[ok], ci[ok]]
        return out
    return sample


def compare(ws, rid, landmarks3=None, capture=None, out=None):
    """Landmark errors (metres, in the view plane) and per-region silhouette IoU. landmarks3: {id: ship xyz} (default:
    the last workspace build); capture: capture.json with a silhouette shot of this view."""
    from . import workspace as W
    ws = _ws(ws); r = _entry(ws, rid); a = annotations(ws, rid)
    cal = a.get('calibration')
    if not cal: raise ValueError('UNCALIBRATED: calibrate %s first' % rid)
    ex, ey = np.asarray(cal['plane']['right']), np.asarray(cal['plane']['up'])
    if landmarks3 is None:
        b = os.path.join(W.build_dir(ws), 'build.json')
        if not os.path.exists(b): raise ValueError('NO_BUILD: build the workspace first, or give the landmarks')
        with open(b) as f: landmarks3 = json.load(f)['landmarks']
    rows = []
    for l in a['landmarks']:
        if l['id'] not in landmarks3: continue
        ref = to_plane(cal, [l['px']])[0]
        X = np.asarray(landmarks3[l['id']], float); mod = np.array([X @ ex, X @ ey])
        d = mod - ref
        rows.append(dict(id=l['id'], confidence=l.get('confidence'), anchor=l['id'] in cal['anchors'], error_m=float(np.linalg.norm(d)),
                         right_m=float(d[0]), up_m=float(d[1]), reference_px=l['px'], model_px=from_plane(cal, [mod])[0].round(1).tolist()))
    res = dict(reference=rid, view=r['view'], calibration=dict(metres_per_px=cal['s'], residual_max_m=cal['residual_max_m'],
                                                                 rotation_deg=cal['rotation_deg']),
               landmarks=sorted(rows, key=lambda x: -x['error_m']), regions=[], discrepancies=a['discrepancies'], problems=check(ws, rid))
    unmatched = sorted(set(l['id'] for l in a['landmarks']) - set(landmarks3))
    if unmatched: res['unmatched_landmarks'] = unmatched
    if capture and a['silhouettes']:
        with open(capture) as f: cj = json.load(f)
        shots = [s for s in cj['shots'] if s['mode'] == 'silhouette' and s['camera']['view'] == r['view']]
        if not shots: raise ValueError('CAPTURE_VIEW: %s has no silhouette shot of the %s view' % (capture, r['view']))
        sample = capture_mask(shots[0], os.path.dirname(capture))
        step = shots[0]['camera']['metres_per_px']
        regions = a['regions'] or [dict(id='all', box=None)]
        for g in regions:
            if g['box'] is None:
                pts = np.concatenate([np.asarray(s['polygon']) for s in a['silhouettes']])
                box = [pts[:, 0].min() - 20, pts[:, 1].min() - 20, pts[:, 0].max() + 20, pts[:, 1].max() + 20]
            else: box = g['box']
            corners = to_plane(cal, [[box[0], box[1]], [box[2], box[3]], [box[0], box[3]], [box[2], box[1]]])
            lo, hi = corners.min(0), corners.max(0)
            A, B = np.meshgrid(np.arange(lo[0], hi[0], step), np.arange(lo[1], hi[1], step))
            ab = np.c_[A.ravel(), B.ravel()]
            pix = from_plane(cal, ab)
            refm = np.zeros(len(ab), bool)
            for s in a['silhouettes']: refm ^= _poly_mask(s['polygon'], pix[:, 0], pix[:, 1])
            inbox = (pix[:, 0] >= box[0]) & (pix[:, 0] <= box[2]) & (pix[:, 1] >= box[1]) & (pix[:, 1] <= box[3])
            modm = sample(ab=ab, ex=ex, ey=ey)
            refm &= inbox; modm &= inbox
            u = (refm | modm).sum(); i = (refm & modm).sum()
            res['regions'].append(dict(id=g['id'], iou=float(i / u) if u else None, reference_m2=float(refm.sum() * step * step),
                                       model_m2=float(modm.sum() * step * step), model_only_m2=float((modm & ~refm).sum() * step * step),
                                       reference_only_m2=float((refm & ~modm).sum() * step * step), sample_m=step))
            if out:
                os.makedirs(out, exist_ok=True)
                from . import texture
                img = np.ones(A.shape + (3,), np.float32)
                R_, M_ = refm.reshape(A.shape), modm.reshape(A.shape)
                img[R_ & M_] = (0.25, 0.25, 0.25); img[R_ & ~M_] = (0.85, 0.2, 0.2); img[M_ & ~R_] = (0.2, 0.4, 0.9)
                texture.png(os.path.join(out, '%s_%s_overlap.png' % (rid, g['id'])), img[::-1])
    if out:
        with open(os.path.join(out, '%s_compare.json' % rid), 'w') as f: json.dump(res, f, indent=1)
    return res


def cli(a, out):
    from . import workspace as W
    if a.op == 'add':
        crop = a.crop.split(',') if a.crop else None
        e = add(a.workspace, a.id, a.file, a.kind, a.view, a.confidence, a.notes, crop)
        return out(a, 'reference add', e, summary='%s: %s (%s view, %s px, %s)' % (a.id, e['file'], e['view'], e['size_px'], e['confidence']))
    if a.op == 'list':
        ws = W.load(a.workspace)
        rows = [dict(r, problems=check(ws, r['id'])) for r in ws.get('references', [])]
        return out(a, 'reference list', rows, [(p.split(':')[0], 'warn', p) for r in rows for p in r['problems']],
                   summary='\n'.join('%-20s %-13s %-6s %s' % (r['id'], r['kind'], r['view'], r['file']) for r in rows) or '(none)')
    if a.op == 'annotate':
        lms = []
        for s in a.landmark:
            parts = s.split('@'); xy = [float(v) for v in parts[1].split(',')]
            lms.append((parts[0], xy, parts[2] if len(parts) > 2 else None, parts[3] if len(parts) > 3 else None))
        regs = [(s.split('@')[0], [float(v) for v in s.split('@')[1].split(',')]) for s in a.region]
        r = annotate(a.workspace, a.id, lms, regs, (), a.discrepancy)
        return out(a, 'reference annotate', r, summary='%s: %d landmarks, %d regions, %d discrepancies' % (a.id, len(r['landmarks']), len(r['regions']), len(r['discrepancies'])))
    if a.op == 'calibrate':
        anchors = {s.split('=')[0]: [float(v) for v in s.split('=')[1].split(',')] for s in a.anchor}
        c = calibrate(a.workspace, a.id, anchors)
        return out(a, 'reference calibrate', c, [('CALIBRATION_RESIDUAL', 'warn', 'anchors disagree by up to %.3f m' % c['residual_max_m'])] if c['residual_max_m'] > 0.02 else [],
                   summary='%s: %.5f m/px, rotation %.2f deg, residual max %.4f m' % (a.id, c['s'], c['rotation_deg'], c['residual_max_m']))
    if a.op == 'compare':
        lm = None
        if a.landmarks:
            with open(a.landmarks) as f: lm = json.load(f)['landmarks']
        r = compare(a.workspace, a.id, lm, a.capture, a.out)
        s = ['%s (%s): residual at anchors %.4f m' % (a.id, r['view'], r['calibration']['residual_max_m'])]
        s += ['  %-18s %.4f m (right %+.4f, up %+.4f)%s' % (x['id'], x['error_m'], x['right_m'], x['up_m'], '  anchor' if x['anchor'] else '') for x in r['landmarks']]
        s += ['  region %-12s IoU %s  model-only %.4f m2  reference-only %.4f m2' % (g['id'], '%.3f' % g['iou'] if g['iou'] is not None else '-', g['model_only_m2'], g['reference_only_m2']) for g in r['regions']]
        s += ['  discrepancy: %s' % d['text'] for d in r['discrepancies']]
        return out(a, 'reference compare', r, [(p.split(':')[0], 'warn', p) for p in r['problems']], summary='\n'.join(s))
