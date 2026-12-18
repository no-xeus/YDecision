"""yda.validate: checks a built .yda file, the same way whatever made it. check(path) -> report dict.

Report: {"asset", "status": pass|warn|fail, "counts", "checks": [{"code", "status", "value", "limit", "msg"}]}.
Codes (Documentation/AssetAuthoring.md explains each and what to change):
  ID FORMAT STREAM_GROUPS NAN DEGENERATE MANIFOLD OPEN_EDGES NORMALS TANGENTS TANGENT_FRAME UV_RANGE UV_OVERLAP UV_PADDING
  UV_STRETCH TEXEL_DENSITY
  LOD0_BUDGET LOD_CHAIN TEXTURES ALBEDO_RANGE METAL_ALBEDO ROUGHNESS NORMAL_MAP COLLISION COLLISION_FIT SCALE PIVOT HIGHPOLY
  IMPORT_DROPPED (warning: an imported material's emission, opacity or other extension is not carried)
  DETAIL (the detail slot and its META texture.detail agree)
  CONTENT (digests in the metadata match the payloads; files from before tool 1.1 have none and only warn)
"""
import numpy as np
from . import export, texture, spec
from .raster import coverage
from .uv import density_stats, stretch_stats, frame_errors, padding

_LUM = np.array([0.2126, 0.7152, 0.0722])


class _R:
    def __init__(self): self.checks = []

    def add(self, code, ok, value=None, limit=None, msg='', warn=False):
        st = 'pass' if ok else ('warn' if warn else 'fail')
        c = dict(code=code, status=st)
        if value is not None: c['value'] = round(float(value), 5) if isinstance(value, (float, np.floating)) else value
        if limit is not None: c['limit'] = limit
        if msg and st != 'pass': c['msg'] = msg
        self.checks.append(c)

    def grade(self, code, value, warn_at, fail_at, msg, higher_is_worse=True):
        bad = (lambda x, l: x > l) if higher_is_worse else (lambda x, l: x < l)
        if bad(value, fail_at): self.add(code, False, value, fail_at, msg)
        elif bad(value, warn_at): self.add(code, False, value, warn_at, msg, warn=True)
        else: self.add(code, True, value)


def _weld(P, I):
    _, inv = np.unique(np.round(P / 1e-5).astype(np.int64), axis=0, return_inverse=True)
    return inv.ravel()[I]


def content_check(path, meta):
    """-> add() arguments for CONTENT: every payload against its digest in META "content"."""
    c = meta.get('content')
    if not c: return ('CONTENT', False, 0, None, 'no content digests: written before tool 1.1; rebuild to let the game share its textures', True)
    b = open(path, 'rb').read()
    h = export.HEADER.unpack_from(b, 0)
    bad = 0
    for k in range(h[2]):
        t, g, idx, lvl, _, p0, p1, size, off = export.CHUNK.unpack_from(b, export.HEADER.size + k * export.CHUNK.size)
        want = None
        if t == export.MESH:
            m = c.get('meshes', [])
            want = m[idx] if idx < len(m) else None
        elif t == export.TEXM:
            levels = c.get('textures', {}).get(export.SLOTS[idx] if idx < len(export.SLOTS) else '', [])
            want = levels[lvl] if lvl < len(levels) else None
        elif t == export.COLL: want = c.get('collision')
        else: continue
        bad += want != export.digest(b[off:off + size])
    return ('CONTENT', bad == 0, bad, 0, 'payloads that do not match their digests: the file is damaged', False)


def check(path):
    a = export.read(path)
    meta = a['meta']
    r = _R()
    cls = spec.CLASSES.get(meta.get('class'), spec.CLASSES['prop'])
    r.add('ID', bool(spec.ID.match(meta.get('id', ''))), meta.get('id'), msg='snake_case id, 3-48 characters')
    # ---- container
    al = all(c['offset'] % 16 == 0 for c in a['chunks'])
    ends = all(c['offset'] + c['size'] <= a['size'] for c in a['chunks'])
    r.add('FORMAT', al and ends and set(a['lods']) == set(range(a['header']['lods'])), msg='misaligned or truncated chunks')
    g = sorted(a['chunks'], key=lambda c: c['offset'])
    order_ok = all(x['group'] <= y['group'] for x, y in zip(g, g[1:]))
    starts = {}
    for c in g: starts.setdefault(c['group'], c['offset'])
    aligned = all(o % 4096 == 0 for k, o in starts.items() if k > 0)
    g0 = [c for c in a['chunks'] if c['group'] == 0]
    complete = any(c['type'] == 'MESH' for c in g0) and {c['index'] for c in g0 if c['type'] == 'TEXM'} == set(range(a['header']['textures']))
    g0size = max(c['offset'] + c['size'] for c in g0)
    r.add('STREAM_GROUPS', order_ok and aligned and complete, int(g0size),
          msg='group 0 must be a drawable asset (coarsest LOD and small mips); groups in order, 4 KiB aligned')
    r.add(*content_check(path, meta))
    # ---- geometry
    L0 = a['lods'][0]
    P, I, N = L0['P'], L0['I'], L0['N']
    r.add('NAN', bool(np.isfinite(P).all() and np.isfinite(N).all() and np.isfinite(L0['UV0']).all()), msg='non-finite vertex data')
    cr = np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]])
    area = np.linalg.norm(cr, axis=1) / 2
    r.grade('DEGENERATE', float((area < 1e-10).mean()), 0.0, 0.001, 'zero-area triangles')
    W = _weld(P, I)
    e = np.sort(W[:, [0, 1, 1, 2, 2, 0]].reshape(-1, 2), 1)
    _, cnt = np.unique(e, axis=0, return_counts=True)
    r.grade('MANIFOLD', float((cnt > 2).mean()), 0.0, 0.002, 'edges shared by more than two triangles')
    r.grade('OPEN_EDGES', float((cnt == 1).mean()), 0.5 if meta.get('class') == 'kit' else 0.02, 1.0,
            'open borders (fine for sheets and kit faces never seen)')
    fn = cr / np.maximum(area * 2, 1e-30)[:, None]
    flip = ((N[I] * fn[:, None]).sum(-1) < 0).mean()
    r.grade('NORMALS', float(flip), 0.001, 0.005, 'vertex normals facing away from their triangles')
    Tn = L0['Tn']
    r.add('TANGENTS', bool(np.isfinite(Tn).all() and np.percentile(np.abs((Tn[:, :3] * N).sum(1)), 99) < 0.1), msg='tangents not across the normal')
    # ---- UV
    tx = meta['texture']; size = tx['size']
    uv = L0['UV0']
    if tx['mode'] == 'atlas':
        r.add('UV_RANGE', bool(((uv >= 0) & (uv <= 1)).all()), msg='atlas UVs outside 0..1')
        n = min(size, 1024)
        cov = coverage(uv[I] * n, n, n)
        used = cov > 0
        r.grade('UV_OVERLAP', float((cov > 1).sum() / max(used.sum(), 1)), 0.002, 0.01, 'overlapping UV charts share texels')
        pad = padding(P, I, uv, size)
        r.grade('UV_PADDING', pad['gap_px'], 4, 1, 'charts closer than 4 texels bleed into each other in the smaller mips',
                higher_is_worse=False)
    else:
        r.add('UV_RANGE', bool(((uv[:, 1] >= 0) & (uv[:, 1] <= 1)).all()), msg='trim UVs must keep v inside the sheet')
        used = None
    r.grade('TANGENT_FRAME', frame_errors(P, N, Tn, uv, I), 0.001, 0.01,
            'stored tangents disagree with the uv direction or winding: normal maps draw mirrored or inverted there')
    st = stretch_stats(P, I, uv)
    if st['share_over_2'] > 0.25:
        r.add('UV_STRETCH', False, st['share_over_2'], 0.25, 'more than a quarter of the surface has texels over 2:1 long', warn=True)
    else: r.add('UV_STRETCH', True, st['share_over_2'])
    d = density_stats(P, I, uv[I], size)
    target = tx['density_target']
    if tx.get('capped') and d['median'] / target < 0.85:
        r.add('TEXEL_DENSITY', False, d['median'] / target, 0.85, 'below target because the build capped the texture size', warn=True)
    else:
        r.grade('TEXEL_DENSITY', d['median'] / target, 0.85, 0.5, 'median px/m below the class target', higher_is_worse=False)
    # ---- LOD
    faces = [a['lods'][k]['I'].shape[0] for k in sorted(a['lods'])]
    r.grade('LOD0_BUDGET', faces[0] / cls['lod0_faces'], 1.0, 1.5, 'more triangles than the class allows')
    errs = [a['lods'][k]['error_m'] for k in sorted(a['lods'])]
    dist = [a['lods'][k]['distance_m'] for k in sorted(a['lods'])]
    mono = all(x < y for x, y in zip(dist, dist[1:])) and all(x <= y + 1e-9 for x, y in zip(errs, errs[1:]))
    steps = [y / x for x, y in zip(faces, faces[1:])]
    if not mono: r.add('LOD_CHAIN', False, faces, msg='switch distances and errors must grow with each level')
    else: r.add('LOD_CHAIN', all(s <= 0.75 for s in steps), faces, msg='a level saves less than a quarter of the triangles', warn=True)
    # ---- textures
    tex_ok = True
    want = {'albedo': texture.BC7_SRGB, 'normal': texture.BC5_UNORM, 'orm': texture.BC7_UNORM}
    for slot, fmt in want.items():
        lv = a['textures'].get(slot, {})
        if not lv or lv[0][0] != fmt or lv[0][1] != size or size & (size - 1): tex_ok = False; continue
        if sorted(lv) != list(range(int(np.log2(size)) - 1)): tex_ok = False
    r.add('TEXTURES', tex_ok, size, msg='need albedo BC7 sRGB, normal BC5, ORM BC7, square power of two, mips to 4x4')
    dt = meta.get('texture', {}).get('detail')
    if dt or 'detail' in a['textures']:
        lv = a['textures'].get('detail', {}); ds = lv[0][1] if lv else 0
        ok = bool(dt) and bool(lv) and lv[0][0] == texture.BC7_UNORM and ds == dt.get('size') and not ds & (ds - 1) \
            and sorted(lv) == list(range(int(np.log2(ds)) - 1)) and dt.get('tile_m', 0) > 0
        r.add('DETAIL', ok, dt.get('density') if dt else None, msg='detail slot: BC7 linear, square power of two with mips to 4x4, '
              'and META texture.detail with its tile_m and size')
        if ok and dt['density'] < 2 * meta['texture'].get('density', 0):
            r.add('DETAIL', False, dt['density'], 2 * meta['texture']['density'], warn=True,
                  msg='the detail is not finer than the unique maps: raise its size or shrink its tile_m, or drop it')
    if tex_ok:
        k = 1 if size >= 512 else 0           # half resolution is plenty for range checks
        n = size >> k
        alb = texture.decode(want['albedo'], a['textures']['albedo'][k][2], n)[..., :3] / 255.0
        orm = texture.decode(want['orm'], a['textures']['orm'][k][2], n)[..., :3] / 255.0
        nm = texture.decode(want['normal'], a['textures']['normal'][k][2], n) / 255.0 * 2 - 1
        mask = coverage(uv[I] * n, n, n) > 0 if used is not None else np.ones((n, n), bool)
        lum = texture.linear(alb) @ _LUM
        metal = orm[..., 2] > 0.5
        die = mask & (orm[..., 2] < 0.1); met = mask & (orm[..., 2] > 0.9)   # blends between the two are worn edges
        if die.any(): r.grade('ALBEDO_RANGE', float(((lum[die] < 0.012) | (lum[die] > 0.85)).mean()), 0.005, 0.03,
                              'dielectric albedo outside 0.012-0.85 linear (charcoal to fresh snow)')
        if met.any(): r.grade('METAL_ALBEDO', float((lum[met] < 0.4).mean()), 0.01, 0.05, 'metal reflectance below 0.4 linear')
        if a['meta'].get('surface', {}).get('kind') == 'glazing':   # glass is the smooth surface; it is drawn see-through
            r.grade('ROUGHNESS', float((orm[..., 1][mask] > 0.3).mean()), 0.02, 0.2, 'glazing rougher than 0.3 reads as frosted')
        else:
            r.grade('ROUGHNESS', float((orm[..., 1][mask] < 0.05).mean()), 0.02, 0.2, 'mirror-smooth texels; real surfaces rarely are')
        z = np.sqrt(np.clip(1 - (nm ** 2).sum(-1), 0, 1))
        r.grade('NORMAL_MAP', float(z[mask].mean()), 0.75, 0.5, 'normal map leans hard: wrong space or exaggerated relief', higher_is_worse=False)
    # ---- collision
    shapes = a['shapes']
    radius = a['header']['radius']
    if meta['collision']['mode'] != 'none':
        pts_ok = all(len(s.get('points', [])) <= 64 for s in shapes if s['type'] == 'hull')
        r.add('COLLISION', 1 <= len(shapes) <= 16 and pts_ok, len(shapes), msg='1-16 shapes, hulls of at most 64 points')
        from .collision import coverage as cov_fn
        rng = np.random.default_rng(0)               # points spread evenly over the surface, not over the vertices
        wts = np.nan_to_num(area) + 1e-12
        f = rng.choice(len(I), 3000, p=wts / wts.sum())
        u, w = rng.random(3000), rng.random(3000)
        flip = u + w > 1; u[flip], w[flip] = 1 - u[flip], 1 - w[flip]
        sample = P[I[f, 0]] + (P[I[f, 1]] - P[I[f, 0]]) * u[:, None] + (P[I[f, 2]] - P[I[f, 0]]) * w[:, None]
        tol = max(0.01, 0.03 * radius)
        skip = float(meta['collision'].get('ignored_area', 0))
        r.grade('COLLISION_FIT', cov_fn(shapes, sample, tol), 0.95 - skip, 0.85 - skip,
                'render surface outside the collision proxies (beyond parts marked collide: none)', higher_is_worse=False)
    r.grade('SCALE', radius, 50, 200, 'radius over 50 m: split it into streamable pieces')
    if radius < 0.01: r.add('SCALE', False, radius, msg='under a centimetre: units wrong?')
    if meta.get('pivot') == 'bottom_center':
        lo, hi = np.asarray(meta['bounds']['min']), np.asarray(meta['bounds']['max'])
        off = max(abs(lo[1]), abs(lo[0] + hi[0]) / 2, abs(lo[2] + hi[2]) / 2)
        r.grade('PIVOT', off, 1e-3, 0.01, 'bottom_center pivot not on the ground at the middle')
    bk = meta.get('bake', {})
    if bk.get('skipped_detail_parts'):
        r.add('HIGHPOLY', False, bk['skipped_detail_parts'], msg='detail parts not baked: build with Blender for the final asset', warn=True)
    elif bk.get('highpoly'):
        r.grade('HIGHPOLY', bk.get('coverage', 1.0), 0.97, 0.9, 'high-poly rays missed part of the low-poly surface (cage too small?)', higher_is_worse=False)
    lost = ['%s %s: %s' % (s['file'], m, ', '.join(x)) for s in meta.get('sources', []) for m, x in sorted(s.get('dropped', {}).items())]
    if lost:
        r.add('IMPORT_DROPPED', False, len(lost), msg='the source asks for what the file has no slot for (emission, opacity, '
              'other material extensions), so it is drawn opaque and unlit there: %s. Glazing: recipe "surface"' % '; '.join(lost), warn=True)
    statuses = [c['status'] for c in r.checks]
    status = 'fail' if 'fail' in statuses else 'warn' if 'warn' in statuses else 'pass'
    return dict(asset=meta.get('id'), status=status, counts={s: statuses.count(s) for s in ('pass', 'warn', 'fail')},
                lods=faces, texture=size, density=dict(target=target, **{k: round(v, 1) for k, v in d.items()}), checks=r.checks)
