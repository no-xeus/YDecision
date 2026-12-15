"""yda.build: recipe in, .yda out. The whole pipeline, in order:

assemble parts -> pivot -> UV (atlas packing or trim strips, plus a lightmap set) -> LOD chain -> render streams
-> texture-space bake (position, normal, convexity, voxel AO, optional Blender high-poly normal and AO)
-> material synthesis -> mip chains, BC7/BC5 -> vertex AO -> collision -> metadata -> .yda -> validation -> preview

build(recipe, out_dir, texture_max=None, preview=True, pngs=False, blender=None) -> report dict
assemble(recipe, high=False) -> (Mesh, [per-part meshes with their part dicts])
SHAPES and OPS map recipe names to yda.geom functions.
"""
import hashlib, json, os, time
import numpy as np
from . import VERSION, geom, uv as uvm, mesh as M, lod, bake, material, texture, collision, export, spec

SHAPES = dict(box=geom.box, rounded_box=geom.rounded_box, cylinder=geom.cylinder, lathe=geom.lathe, loft=geom.loft,
              sweep=geom.sweep, tube=geom.tube, icosphere=geom.icosphere, plane=geom.plane, corrugated=geom.corrugated)
OPS = dict(subdivide=geom.subdivide, relax=geom.relax, displace=geom.displace, dent=geom.dent, flatten=geom.flatten,
           taper=geom.taper, bend=geom.bend)
UV = dict(box=uvm.box_uv, cluster=uvm.cluster_uv, cylinder=uvm.cylinder_uv, planar=uvm.planar_uv)


def part_mesh(p, mat_index, high=False, blender=None):
    params = {k: v for k, v in p.items() if k not in spec.RESERVED}
    if high: params.update(p.get('high', {}))
    shape = p['shape']
    if shape not in SHAPES: raise ValueError('part %s: unknown shape %r; one of %s' % (p.get('name'), shape, ', '.join(SHAPES)))
    if shape in ('tube', 'sweep') and 'bezier' in params:
        params['path'] = geom.bezier(params.pop('bezier'), int(params.pop('steps', 16)))
    m = SHAPES[shape](**params)
    for op in p.get('ops', []):
        op = dict(op); name = op.pop('op')
        if name not in OPS: raise ValueError('part %s: unknown op %r; one of %s' % (p.get('name'), name, ', '.join(OPS)))
        m = OPS[name](m, **op)
    if p.get('blender'):
        if blender is None: raise RuntimeError('part %s needs Blender (booleans/bevels); install Blender or drop "blender"' % p.get('name'))
        cutters = [part_mesh(c, mat_index, high) for c in p['blender'].get('cut', [])]
        m = blender.process(m, p['blender'], cutters)
    s = p.get('scale', 1)
    m = M.transform(m, M.matrix(scale=s))
    mode = p.get('uv', 'auto')
    if mode == 'auto': mode = 'keep' if m.uv is not None else ('cluster' if shape == 'icosphere' else 'box')
    if mode != 'keep': m = UV[mode](m)
    if 'smooth' in p: m = m.copy(smooth=float(p['smooth']))
    m = m.copy(mat=mat_index)
    m = M.transform(m, M.matrix(at=p.get('at', (0, 0, 0)), rot=p.get('rot', (0, 0, 0))))
    if 'array' in p: m = geom.array(m, p['array']['count'], p['array']['step'])
    if 'radial' in p: m = geom.radial(m, p['radial']['count'], p['radial'].get('axis', 'y'), p['radial'].get('start', 0))
    if p.get('mirror'): m = M.merge([m, M.mirror(m, p['mirror'])])
    return m


def assemble(r, high=False, blender=None):
    names = list(r['materials'])
    parts = []
    for p in r['parts']:
        if p.get('detail') == 'high' and not high: continue
        parts.append((p, part_mesh(p, names.index(p.get('material', names[0])), high, blender)))
    return M.merge([m for _, m in parts]), parts


def _pivot(r, m):
    if r['pivot'] != 'bottom_center': return np.zeros(3)
    lo, hi = m.bounds
    return -np.array([(lo[0] + hi[0]) / 2, lo[1], (lo[2] + hi[2]) / 2])


def _uv(r, m):
    """-> mesh with uv (F, 3, 4) = uv0, uv1; texture size; achieved density."""
    t = r['texture']
    m = uvm.charts(m)
    metric = m
    if t['mode'] == 'atlas':
        p, size, d = uvm.pack(m, t['density'], t['max_size'], t['padding'])
        uv0 = p.uv
    else:
        size, d = int(t['size']), float(t['density'])
        uv0 = np.zeros_like(m.uv)
        names = list(r['materials'])
        for k, name in enumerate(names):
            f = np.flatnonzero(m.mat == k)
            if not len(f): continue
            v0, v1 = t['strips'][name]
            uv0[f] = uvm.trim(uvm.charts(m.select(f)), v0, v1, d, size, seed=k).uv
    lm, _, _ = uvm.pack(metric, 1.0, 512, padding=2, size=512)
    return m.copy(uv=np.concatenate([uv0, lm.uv], -1)), size, d


def _streams(m):
    return M.to_render(m, m.uv[..., :2], m.uv[..., 2:])


def _atlas_textures(r, R, size, density, high_maps=None, log=print):
    maps = bake.surface_maps(R, size)
    mask = maps['mask']
    texel = 1.0 / density
    curv = bake.curvature(maps, texel)
    ao = bake.texture_ao(R, maps, size) if r['bake']['ao'] else np.ones(mask.shape)
    base_n = np.dstack([np.zeros(mask.shape), np.zeros(mask.shape), np.ones(mask.shape)])
    if high_maps is not None:
        base_n = np.where(mask[..., None], high_maps['normal'], base_n)
        ao = np.minimum(ao, np.where(mask, high_maps['ao'], 1))
    albedo = np.zeros(mask.shape + (3,)); rough = np.ones(mask.shape); metal = np.zeros(mask.shape); height = np.zeros(mask.shape)
    facemat = np.where(mask, R['mat'][np.maximum(maps['fid'], 0)], -1)
    for k, (name, spec_) in enumerate(r['materials'].items()):
        sel = facemat == k
        if not sel.any(): continue
        ctx = material.Ctx(maps['P'][sel], maps['N'][sel], ao[sel], curv[sel], texel=texel)
        albedo[sel], rough[sel], metal[sel], height[sel] = material.synthesise(spec_, ctx)
        log('  material %-10s %7d texels' % (name, sel.sum()))
    detail = bake.height_normal(height, texel, mask)
    normal = bake.blend_normals(base_n, detail)
    orm = np.dstack([ao, rough, metal])
    pad = r['texture']['padding'] * 2
    from .raster import dilate
    return dict(albedo=dilate(albedo, mask, pad), normal=dilate(normal, mask, pad), orm=dilate(orm, mask, pad),
                mask=mask, curv=curv)


def _trim_textures(r, size, density, log=print):
    albedo = np.zeros((size, size, 3)); rough = np.ones((size, size)); metal = np.zeros((size, size)); height = np.zeros((size, size))
    ys, xs = np.mgrid[0:size, 0:size]
    period = size / density
    for name, (v0, v1) in r['texture']['strips'].items():
        rows = (ys >= v0 * size) & (ys < v1 * size)
        x, y = (xs[rows] + 0.5) / density, (ys[rows] + 0.5 - v0 * size) / density
        P = np.column_stack([x, y, np.zeros_like(x)])
        N = np.tile([0, 0, 1.0], (len(x), 1))
        edge = np.minimum(y, (v1 - v0) * size / density - y)
        curv = material.smooth(0.015, 0.0, edge) * 0.8                  # worn where the strip's edges fold round
        ctx = material.Ctx(P, N, np.ones(len(x)), curv, period=period, texel=1.0 / density)
        albedo[rows], rough[rows], metal[rows], height[rows] = material.synthesise(r['materials'][name], ctx)
        log('  strip %-10s v %.2f-%.2f' % (name, v0, v1))
    hx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) / 2 * density   # wraps in u: the strip repeats
    hy = np.zeros_like(height); hy[1:-1] = (height[2:] - height[:-2]) / 2 * density
    n = np.dstack([-hx, -hy, np.ones_like(height)]); n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return dict(albedo=albedo, normal=n, orm=np.dstack([np.ones_like(rough), rough, metal]), mask=np.ones((size, size), bool))


def _collision(r, parts, R_list, pivot):
    c = r['collision']; mode = c['mode']
    allp = np.vstack([R['P'] for R in R_list[:1]])
    if mode == 'none': return []
    if mode == 'box': return [collision.obb(allp)]
    if mode == 'hull': return [collision.hull(allp, c['max_points'])]
    if mode == 'decompose': return collision.decompose(R_list[0], c['max_hulls'], c.get('concavity', 0.04), max_points=c['max_points'])
    if mode == 'mesh':
        R = R_list[-1]
        P, inv = np.unique(np.round(R['P'], 5), axis=0, return_inverse=True)
        return [dict(type='mesh', points=P.tolist(), tris=inv.ravel()[R['I']].tolist())]
    if mode == 'parts':
        out = []
        for p, m in parts:
            kind = p.get('collide', 'box')
            if kind == 'none': continue
            pts = m.P + pivot
            out.append(collision.obb(pts) if kind == 'box' else collision.hull(pts, c['max_points']))
        return out
    raise ValueError('collision mode %r' % mode)


def recipe_hash(r):
    return hashlib.sha256(json.dumps(r, sort_keys=True, separators=(',', ':')).encode()).hexdigest()[:16]


def build(recipe, out_dir, texture_max=None, preview=True, pngs=False, blender=None, log=print):
    t0 = time.time()
    r = spec.defaults(recipe)
    if texture_max:
        r['texture']['max_size'] = min(r['texture']['max_size'], texture_max)
        if r['texture']['mode'] == 'trim':
            k = min(1.0, texture_max / r['texture']['size'])
            r['texture']['size'] = int(r['texture']['size'] * k); r['texture']['density'] *= k
    os.makedirs(out_dir, exist_ok=True)
    timings = {}
    def lap(name):
        timings[name] = round(time.time() - t0 - sum(timings.values()), 2)
    m, parts = assemble(r, blender=blender)
    pivot = _pivot(r, m)
    m = M.transform(m, M.matrix(at=pivot))
    lap('assemble')
    m, size, density = _uv(r, m)
    lap('uv')
    levels = lod.chain(m, r['lod']['ratios'], r['lod']['screen_px'])
    R_list = [_streams(l['mesh']) for l in levels]
    lap('lod')
    log('%s: %s faces per LOD, texture %d px, %.0f px/m' % (r['id'], [l['faces'] for l in levels], size, density))
    high_maps, used_high = None, False
    if r['texture']['mode'] == 'atlas' and blender is not None and r['bake']['highpoly'] != 'off':
        if any(p.get('detail') == 'high' or 'high' in p for p in r['parts']):
            hm, _ = assemble(r, high=True, blender=blender)
            hm = M.transform(hm, M.matrix(at=pivot))
            high_maps = blender.bake(R_list[0], hm, size, log=log); used_high = True
    elif r['bake']['highpoly'] == 'blender':
        raise RuntimeError('bake.highpoly is "blender" but Blender is not available')
    skipped = [p.get('name', p['shape']) for p in r['parts'] if p.get('detail') == 'high'] if not used_high else []
    if skipped: log('  no high-poly bake: %d detail parts (%s) are not in this build' % (len(skipped), ', '.join(skipped[:4])))
    tex = _atlas_textures(r, R_list[0], size, density, high_maps, log) if r['texture']['mode'] == 'atlas' else _trim_textures(r, size, density, log)
    lap('bake')
    enc = {}
    for slot in export.SLOTS:
        fmt, data = texture.encode(slot, tex[slot])
        enc[slot] = (fmt, size, data)
    lap('compress')
    vox = bake.Voxels(R_list[0])
    reach = bake.default_reach(R_list[0])
    lods = []
    for l, R in zip(levels, R_list):
        col = np.full((len(R['P']), 4), 255, np.uint8)
        col[:, 0] = np.round(np.clip(vox.ao(R['P'], R['N'], reach, rays=24), 0, 1) * 255)
        col[:, 1] = 128
        lods.append(dict(R=R, colour=col, error_m=l['error_m'], distance_m=l['distance_m']))
    shapes = _collision(r, parts, R_list, pivot)
    def area(m): return float(M.face_normals(m.P, m.T)[1].sum())
    ignored = 0.0
    if r['collision']['mode'] == 'parts':
        total = sum(area(pm) for _, pm in parts) or 1.0
        ignored = sum(area(pm) for p, pm in parts if p.get('collide', 'box') == 'none') / total
    lap('collision')
    P0 = R_list[0]['P']
    lo, hi = P0.min(0), P0.max(0)
    radius = float(np.linalg.norm(P0 - (lo + hi) / 2, axis=1).max())
    dens = uvm.density_stats(P0, R_list[0]['I'].astype(np.int64), R_list[0]['UV0'][R_list[0]['I'].astype(np.int64)], size)
    meta = dict(
        id=r['id'], **{'class': r['class']}, description=r['description'], provenance=r['provenance'],
        tool=dict(name='yd-asset', version=VERSION), recipe_hash=recipe_hash(recipe), units='m', up='+y', front='-z',
        pivot=r['pivot'], bounds=dict(min=lo.tolist(), max=hi.tolist(), radius=radius),
        sockets=r['sockets'], grid=r.get('grid'),
        materials=[dict(name=n, preset=(s if isinstance(s, str) else s.get('preset'))) for n, s in r['materials'].items()],
        texture=dict(mode=r['texture']['mode'], size=size, density_target=r['texture']['density'], density=density,
                     density_stats=dens, slots=list(export.SLOTS), strips=r['texture'].get('strips'),
                     capped=bool(texture_max) and texture_max < spec.CLASSES[r['class']]['max_size']),
        lods=[dict(faces=l['faces'], vertices=len(R['P']), error_m=l['error_m'], distance_m=l['distance_m']) for l, R in zip(levels, R_list)],
        cull_distance_m=float(lod.switch_distance(2 * radius, screen_px=4.0)),
        collision=dict(mode=r['collision']['mode'], shapes=len(shapes), ignored_area=round(ignored, 4)),
        bake=dict(ao=r['bake']['ao'], highpoly=used_high, skipped_detail_parts=len(skipped),
                  coverage=None if high_maps is None else round(high_maps['coverage'], 4)),
        class_budget=spec.CLASSES[r['class']])
    path = os.path.join(out_dir, r['id'] + '.yda')
    nbytes = export.write(path, meta, lods, enc, shapes)
    lap('write')
    from . import validate
    report = validate.check(path)
    lap('validate')
    if pngs:
        for slot in ('albedo', 'normal', 'orm'):
            img = tex[slot]
            if slot == 'albedo': img = texture.srgb(img)
            if slot == 'normal': img = img * 0.5 + 0.5
            texture.png(os.path.join(out_dir, '%s.%s.png' % (r['id'], slot)), img)
    if preview:
        from . import preview as pv
        pv.contact_sheet(path, os.path.join(out_dir, r['id'] + '.preview.png'))
        lap('preview')
    report.update(file=path, bytes=nbytes, seconds=timings, total_seconds=round(time.time() - t0, 2))
    with open(os.path.join(out_dir, r['id'] + '.report.json'), 'w') as f: json.dump(report, f, indent=1)
    return report
