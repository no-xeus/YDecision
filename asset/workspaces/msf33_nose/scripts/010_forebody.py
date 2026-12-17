# Forebody and radome: section lofts through the profiles measured from the calibrated side and top references
# (references/profiles.json, tools/production_authoring/msf33_nose.py). Ship axes: x starboard, y up, z aft; sections are
# (x, y, station) with station = -z (Blender +Y). Each section is the x >= 0 half from the belly centre to the top centre.
import json, os
S = ydb.surface
prof = json.load(open(os.path.join(ws.path, 'references', 'profiles.json')))['stations']
Z = np.array([r['z'] for r in prof])
# The silhouettes are quantised to one reference pixel (27-29 mm): lofting through them raw makes a lumpy surface.
# Fair each profile with a Gaussian along z (sigma FAIR m, edges reflected) before it is used.
FAIR = 0.30
def _fair(v, sigma=FAIR):
    v = np.asarray(v, float); dz = Z[1] - Z[0]; k = int(3 * sigma / dz)
    w = np.exp(-0.5 * (np.arange(-k, k + 1) * dz / sigma) ** 2); w /= w.sum()
    pad = np.concatenate([2 * v[0] - v[k:0:-1], v, 2 * v[-1] - v[-2:-k - 2:-1]])
    return np.convolve(pad, w, 'valid')
FAIRED = {key: _fair([r[key] for r in prof]) for key in ('top', 'belly', 'half_width')}
FAIRED['half_width'][0] = 0.0                     # the nose is a point
def at(key, z): return float(np.interp(z, Z, FAIRED[key] if key in FAIRED else [r[key] for r in prof]))

LM = {}   # canopy landmarks from the side reference, in ship metres (see references/side.json)
from yda import reference as R   # noqa: E402  (asset/ on the path through ydb)
for rid in ('side', 'top'):
    a = R.annotations(ws.path, rid); cal = a['calibration']
    for l in a['landmarks']:
        p = R.to_plane(cal, [l['px']])[0]
        LM[(rid, l['id'])] = p
WS_Z, WS_Y = LM[('side', 'windscreen_base')]          # z, y in the side view's plane (right = +z, up = +y)
AFT_Z, AFT_Y = LM[('side', 'canopy_aft')]
NOSE_Y = (at('top', -9.0) + at('belly', -9.0)) / 2
Z_RADOME = -6.6                                         # inferred: the study's radome joint; the sheet does not show one

def belly(z):
    # the ventral sensor fairing under the radome (side view only) is left out of the main surface: bridge it
    if -7.2 < z < -5.9: return float(np.interp(z, [-7.2, -5.9], [at('belly', -7.2), at('belly', -5.9)]))
    return at('belly', z)

def chine_y(z): return float(np.interp(z, [-9.0, -5.0], [NOSE_Y, -0.03]))   # inferred: rises from the nose tip to the study's chine
def sill_y(z): return float(np.interp(z, [WS_Z, AFT_Z], [WS_Y, AFT_Y - 0.09]))
def top_y(z):
    return sill_y(z) if WS_Z < z < AFT_Z else at('top', z)       # under the glazing the hull top is the sill deck

def section(z):
    w, yb, yc, yt = max(at('half_width', z), 0.02), belly(z), chine_y(z), top_y(z)
    yb, yt = min(yb, yc - 0.01), max(yt, yc + 0.01)
    pts = [[0, yb], [0.45 * w, yb + 0.03 * (yc - yb)], [0.80 * w, yb + 0.45 * (yc - yb)], [w, yc],
           [0.65 * w, yc + 0.50 * (yt - yc)], [0.30 * w, yt - 0.05 * (yt - yc)], [0, yt]]
    return S.Section(pts, sharp=[0, 0, 0, 1, 0, 0, 0], station=-z)

fore = [round(z, 2) for z in np.arange(Z_RADOME, -1.79, 0.15)]
rad = [round(z, 2) for z in np.arange(-8.85, Z_RADOME + 0.01, 0.15)]
body = S.loft('forebody.skin', [section(z) for z in fore], span_samples=12, between=3, mirror_x=True, collection=piece('forebody'))
body.data.materials.append(material('skin'))
radome = S.loft('radome.skin', [section(z) for z in rad], span_samples=12, between=3, mirror_x=True, tip=(0, NOSE_Y, 9.0), collection=piece('radome'))
radome.data.materials.append(material('radome'))

landmark('nose_tip', (0, NOSE_Y, -9.0))
for z in (-8.0, -7.0, -6.0, -5.0, -4.0, -3.0, -2.0):
    landmark('chine_%s' % str(z).replace('-', 'm').replace('.', 'p'), (at('half_width', z), chine_y(z), z))
socket('radome_joint', (0, chine_y(Z_RADOME), Z_RADOME), (0, 0, -1))
socket('aft_joint', (0, chine_y(-1.8), -1.8), (0, 0, 1))
