"""yda.uvreport: UV and texel facts of a built .yda per material, with a layout picture (`yd-asset uv FILE.yda`).

report(path, png=None) -> dict:
  asset, mode (atlas | trim), texture size, charts, gap_px and clean mip levels (atlas), tangent frame errors,
  stretch (anisotropy quantiles, share of surface over 2:1) and texel density (px/m, median, p5, p95) overall and per
  material (the triangle ranges of LOD 0), the surface area per material (m^2).
The picture shows UV space (trim: the sheet with its strips, atlas: the packed charts), each triangle shaded by
stretch: green square texels, yellow 2:1, red 4:1 or worse; grey lines are chart borders. Density per material is what
production briefs set targets for (e.g. MSF-33 brief: exterior 512-1,024 px/m, controls 4,096).
"""
import numpy as np
from . import export
from .uv import stretch_stats, frame_errors, padding, density_stats, _uv_frame, chart_ids
from .mesh import face_normals


def _colour(an):
    t = np.clip(np.log2(np.maximum(an, 1)) / 2, 0, 1)[:, None]      # 1 -> 0, 2 -> 0.5, 4 -> 1
    g, y, r = np.array([0.25, 0.75, 0.35]), np.array([0.95, 0.85, 0.2]), np.array([0.9, 0.2, 0.15])
    return np.where(t < 0.5, g + (y - g) * (t / 0.5), y + (r - y) * ((t - 0.5) / 0.5))


def picture(P, I, uv, size, mode, path, px=1024):
    from .raster import _each
    from . import texture
    tu, tv, a_uv, area = _uv_frame(P, I, uv)
    g11 = (tu * tu).sum(1); g22 = (tv * tv).sum(1); g12 = (tu * tv).sum(1)
    tr, dt = g11 + g22, np.maximum(g11 * g22 - g12 * g12, 0)
    d = np.sqrt(np.maximum(tr * tr / 4 - dt, 0))
    an = np.sqrt((tr / 2 + d) / np.maximum(tr / 2 - d, 1e-30))
    col = _colour(an)
    q = uv.copy()
    if mode == 'trim': q[:, 0] = q[:, 0] - np.floor(q[I].min(1).min())          # trim u repeats: show from the first repeat
    q[:, 0] = np.mod(q[:, 0], 1.0) if mode == 'trim' else q[:, 0]
    img = np.full((px, px, 3), 0.08, np.float32)
    ch = chart_ids(P, I, uv); lab = np.full((px, px), -1, np.int64)
    tri = q[I] * px
    if mode == 'trim':   # a triangle wrapping across u = 1 is drawn where its first corner is
        tri[..., 0] = tri[..., 0] - np.floor(tri[:, :1, 0] / px) * px
    for f, sl, inside, w in _each(tri, px, px):
        sub = img[sl]; sub[inside] = col[f]; img[sl] = sub
        sl2 = lab[sl]; sl2[inside] = ch[f]; lab[sl] = sl2
    edge = np.zeros((px, px), bool)
    edge[:, 1:] |= (lab[:, 1:] != lab[:, :-1]) & (lab[:, 1:] >= 0) & (lab[:, :-1] >= 0)
    edge[1:, :] |= (lab[1:, :] != lab[:-1, :]) & (lab[1:, :] >= 0) & (lab[:-1, :] >= 0)
    img[edge] = 0.55
    texture.png(path, img[::-1])          # v up
    return path


def report(path, png=None):
    a = export.read(path); L = a['lods'][0]; meta = a['meta']; tx = meta['texture']; size = tx['size']
    P, I, N, Tn, uv = L['P'], L['I'], L['N'], L['Tn'], L['UV0']
    _, area = face_normals(P, I)
    out = dict(asset=meta['id'], mode=tx['mode'], texture_size=size, triangles=int(len(I)),
               density_target=tx.get('density_target'), tangent_frame_errors=round(frame_errors(P, N, Tn, uv, I), 5),
               stretch={k: round(v, 3) for k, v in stretch_stats(P, I, uv).items()},
               density={k: round(v, 1) for k, v in density_stats(P, I, uv[I], size).items()})
    if tx['mode'] == 'atlas': out.update(padding(P, I, uv, size))
    else: out['charts'] = int(chart_ids(P, I, uv).max()) + 1
    mats = [m['name'] for m in meta.get('materials', [])]
    per = []
    for mat, start, count in L.get('ranges', []):
        f = slice(start // 3, (start + count) // 3); Is = I[f]
        if not len(Is): continue
        per.append(dict(material=mats[mat] if mat < len(mats) else str(mat), triangles=int(len(Is)), area_m2=round(float(area[f].sum()), 3),
                        density={k: round(v, 1) for k, v in density_stats(P, Is, uv[Is], size).items()},
                        stretch_over_2=round(stretch_stats(P, Is, uv)['share_over_2'], 3)))
    out['materials'] = per
    if png: out['picture'] = picture(P, I, uv, size, tx['mode'], png)
    return out


def summary(r):
    s = ['%s: %s %d px, %d triangles, %d charts%s' % (r['asset'], r['mode'], r['texture_size'], r['triangles'], r['charts'],
         ', gap %.0f px (mips 0-%d clean)' % (r['gap_px'], r['clean_mips'] - 1) if 'gap_px' in r else ''),
         '  density median %.0f px/m (p5 %.0f, p95 %.0f; target %s); stretch p95 %.2f, %.0f%% of surface over 2:1; tangent frame errors %.2f%%'
         % (r['density']['median'], r['density']['p5'], r['density']['p95'], r['density_target'], r['stretch']['p95'],
            100 * r['stretch']['share_over_2'], 100 * r['tangent_frame_errors'])]
    for m in r['materials']:
        s.append('  %-14s %7d tris %9.3f m2  %6.0f px/m (p5 %.0f)  over 2:1 %3.0f%%' % (m['material'], m['triangles'], m['area_m2'], m['density']['median'],
                                                                                    m['density']['p5'], 100 * m['stretch_over_2']))
    if r.get('picture'): s.append('  picture ' + r['picture'])
    return '\n'.join(s)
