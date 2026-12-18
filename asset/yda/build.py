"""yda.build: recipe in, .yda out. The whole pipeline, in order:

assemble parts -> pivot -> UV (atlas packing or trim strips, plus a lightmap set) -> LOD chain -> render streams
-> texture-space bake (position, normal, convexity, voxel AO, optional Blender high-poly normal and AO)
-> material synthesis -> mip chains, BC7/BC5 -> vertex AO -> collision -> metadata -> .yda -> validation -> preview

build(recipe, out_dir, texture_max=None, preview=True, pngs=False, blender=None) -> report dict
assemble(recipe, high=False) -> (Mesh, [per-part meshes with their part dicts])
SHAPES and OPS map recipe names to yda.geom functions.
"""
import hashlib, json, os, re, time
import numpy as np
from . import VERSION, geom, hull, uv as uvm, mesh as M, lod, bake, material, texture, collision, export, spec

SHAPES = dict(box=geom.box, rounded_box=geom.rounded_box, cylinder=geom.cylinder, lathe=geom.lathe, loft=geom.loft,
              sweep=geom.sweep, tube=geom.tube, icosphere=geom.icosphere, plane=geom.plane, corrugated=geom.corrugated,
              hull=hull.shape)
OPS = dict(subdivide=geom.subdivide, relax=geom.relax, displace=geom.displace, dent=geom.dent, flatten=geom.flatten,
           taper=geom.taper, bend=geom.bend)
UV = dict(box=uvm.box_uv, cluster=uvm.cluster_uv, cylinder=uvm.cylinder_uv, planar=uvm.planar_uv)


def imported(p, names, base='.', blender=None, source=False):
    """An "import" part: its triangles, welded, in metres with +y up. Faces take the recipe material its source material
    maps to (part "materials", else the same name, else the part's material); with source=True they keep the index of
    their source material instead, and the source UVs."""
    from . import importers
    path = p['file'] if os.path.isabs(p['file']) else os.path.join(base, p['file'])
    sc = importers.load(path, blender)
    pick = [x for x in sc.parts if not p.get('select') or re.search(p['select'], x.name)]
    if not pick: raise ValueError('part %s: nothing in %s matches select %r; there are %s' % (p.get('name'), path, p.get('select'), ', '.join(x.name for x in sc.parts)))
    default = names.index(p.get('material', names[0]))
    mapping = p.get('materials', {})
    meshes = []
    for x in pick:
        if source: mat = x.material
        else:
            lut = np.array([names.index(mapping[m.name]) if m.name in mapping else names.index(m.name) if m.name in names else default for m in sc.materials])
            mat = lut[x.material]
        meshes.append(M.Mesh(x.P, x.T, mat=mat, uv=x.uv if source else None, smooth=float(p.get('smooth', 60))))
    m = M.merge(meshes)
    size = float(np.ptp(m.P, 0).max()) if len(m.P) else 1.0
    m = M.weld(m, max(size, 1e-3) * 1e-6)
    units = float(p.get('units', 1.0))
    up = p.get('up', 'y')
    if up not in ('y', 'z'): raise ValueError('part %s: up %r; y or z' % (p.get('name'), up))
    m = M.transform(m, M.matrix(rot=(-90, 0, 0) if up == 'z' else (0, 0, 0), scale=units))
    return m, sc


def part_mesh(p, mat_index, high=False, blender=None, names=None, base='.', source=False):
    params = {k: v for k, v in p.items() if k not in spec.RESERVED}
    if high: params.update(p.get('high', {}))
    shape = p['shape']
    if shape == 'import':
        m, _ = imported(p, names or [None], base, blender, source)
    else:
        if shape not in SHAPES: raise ValueError('part %s: unknown shape %r; one of %s, import' % (p.get('name'), shape, ', '.join(SHAPES)))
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
    if mode == 'auto': mode = 'keep' if m.uv is not None else ('cluster' if shape in ('icosphere', 'import') else 'box')
    if source: mode = 'keep'
    if mode != 'keep': m = UV[mode](m)
    if 'smooth' in p: m = m.copy(smooth=float(p['smooth']))
    if shape != 'import': m = m.copy(mat=mat_index)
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
        parts.append((p, part_mesh(p, names.index(p.get('material', names[0])), high, blender, names, r.get('base_dir', '.'))))
    return M.merge([m for _, m in parts]), parts


def import_sources(r, pivot, blender=None):
    """The imported surfaces with their source UVs and materials, placed as the drawn parts are (yda.transfer)."""
    from . import transfer
    names, out = list(r['materials']), []
    for p in r['parts']:
        if p.get('shape') != 'import' or p.get('detail') == 'high': continue
        m = part_mesh(p, 0, False, blender, names, r.get('base_dir', '.'), source=True)
        _, sc = imported(p, names, r.get('base_dir', '.'), blender, True)
        m = M.transform(m, M.matrix(at=pivot))
        out.append(transfer.Source(m.P, m.T, m.uv, m.mat, sc.materials, float(p.get('smooth', 60))))
    return out


def high_source(r, pivot, blender=None):
    """bake.source: an imported high-poly mesh to bake onto LOD 0, placed by its own at/rot/scale/units/up."""
    src = r['bake'].get('source')
    if not src: return None
    p = dict(src, shape='import', name='high source')
    m, _ = imported(p, list(r['materials']), r.get('base_dir', '.'), blender, True)
    m = M.transform(m, M.matrix(scale=p.get('scale', 1)))
    m = M.transform(m, M.matrix(at=np.asarray(p.get('at', (0, 0, 0))) + pivot, rot=p.get('rot', (0, 0, 0))))
    return m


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


def _atlas_textures(r, R, size, density, high_maps=None, log=print, sources=(), cache=None, base_key=None, import_keys=()):
    """Bake maps, then each material in its texels. With a cache, ao and curvature are kept under the LOD key, and
    each material's texels under its own key, so changing one material re-synthesises only that one."""
    from .cache import Off
    cache = cache or Off()
    maps = bake.surface_maps(R, size)
    mask = maps['mask']
    texel = 1.0 / density
    mk = cache.key('material:maps', base_key, size, bool(r['bake']['ao']))
    got = cache.get('material', mk) if base_key else None
    if got is None:
        curv = bake.curvature(maps, texel)
        ao = bake.texture_ao(R, maps, size) if r['bake']['ao'] else np.ones(mask.shape)
        if base_key: cache.put('material', mk, dict(curv=curv.astype(np.float32), ao=ao.astype(np.float32)))
    else:
        curv, ao = got['curv'].astype(float), got['ao'].astype(float)
    base_n = np.dstack([np.zeros(mask.shape), np.zeros(mask.shape), np.ones(mask.shape)])
    if high_maps is not None:
        base_n = np.where(mask[..., None], high_maps['normal'], base_n)
        ao = np.minimum(ao, np.where(mask, high_maps['ao'], 1))
    albedo = np.zeros(mask.shape + (3,)); rough = np.ones(mask.shape); metal = np.zeros(mask.shape); height = np.zeros(mask.shape)
    facemat = np.where(mask, R['mat'][np.maximum(maps['fid'], 0)], -1)
    for k, (name, spec_) in enumerate(r['materials'].items()):
        sel = facemat == k
        if not sel.any(): continue
        is_import = isinstance(spec_, dict) and 'import' in spec_
        is_source = isinstance(spec_, dict) and 'source' in spec_
        key = cache.key('material:' + name, mk, spec_, texel, list(import_keys) if is_import else None, high_maps is not None,
                        source_key(spec_) if is_source else None)
        out = cache.get('material', key) if base_key else None
        if out is not None:
            log('  material %-10s %7d texels, from the cache' % (name, sel.sum()))
        else:
            ctx = material.Ctx(maps['P'][sel], maps['N'][sel], ao[sel], curv[sel], texel=texel)
            out = {}
            if is_import:
                # The imported material, texel by texel, as the base; the recipe's layers wear it as they wear a preset.
                from . import transfer
                srcs = sources() if callable(sources) else sources
                if not srcs: raise ValueError('material %s imports, but no part is an import' % name)
                reach = float(spec_.get('reach', max(4 * texel, 0.02)))
                g = transfer.material_maps(maps, sel, srcs, reach)
                ctx.base = dict(albedo=g['albedo'], rough=g['rough'], metal=g['metal'])
                ctx.ao = ao[sel] * g['ao']
                out.update(ao=ctx.ao, normal=np.where(g['hit'][:, None], transfer.to_tangent(maps, sel, g['normal']), base_n[sel]))
                log('  material %-10s %7d texels from the import, %.1f%% found within %.0f mm' % (name, sel.sum(), 100 * g['hit'].mean(), reach * 1000))
            elif is_source:
                # A library texture set (yda.library), projected at its physical size; layers wear it like a preset.
                from .library import texset
                g = texset.project(spec_, maps['P'][sel], maps['N'][sel], maps['T'][sel], maps['B'][sel], texel)
                ctx.base = dict(albedo=g['albedo'], rough=g['rough'], metal=g['metal'])
                ctx.ao = ao[sel] * g['ao']
                out.update(ao=ctx.ao, normal=bake.blend_normals(base_n[sel], g['normal']))
                log('  material %-10s %7d texels from %s, tile %s m, level %d%s' % (name, sel.sum(), spec_['source'], g['tile_m'], g['level'],
                    '; defaulted ' + '; '.join(g['made']) if g['made'] else ''))
            else:
                log('  material %-10s %7d texels' % (name, sel.sum()))
            a, ro, me, h = material.synthesise(_base_spec(spec_) if is_source else spec_, ctx)
            if is_import or is_source: h = h + g['height']
            out.update(albedo=a, rough=ro, metal=me, height=h)
            out = {k2: np.asarray(v, np.float32) for k2, v in out.items()}
            if base_key: cache.put('material', key, out)
        albedo[sel], rough[sel], metal[sel], height[sel] = out['albedo'], out['rough'], out['metal'], out['height']
        if 'ao' in out: ao[sel] = out['ao']
        if 'normal' in out: base_n[sel] = out['normal']
    detail = bake.height_normal(height, texel, mask)
    normal = bake.blend_normals(base_n, detail)
    orm = np.dstack([ao, rough, metal])
    pad = r['texture']['padding'] * 2
    from .raster import dilate
    return dict(albedo=dilate(albedo, mask, pad), normal=dilate(normal, mask, pad), orm=dilate(orm, mask, pad),
                mask=mask, curv=curv, facemat=dilate(facemat[..., None].astype(float), mask, pad)[..., 0].round().astype(int))


def source_key(spec):
    """What a library material's texels depend on: the bytes its manifest names and how they are processed."""
    from .library import materials as L
    m = L.load(spec['source'])
    return [L.PROCESSOR, sorted((k, v['sha256']) for k, v in m['channels'].items()), m.get('coverage_m'), m.get('normal'), m.get('defaults')]


def _source_meta(id):
    """What a built file keeps of a library material it used: enough to credit it without the manifest."""
    from .library import materials as L, credits
    c = credits.credit(L.load(id))
    return dict(source=id, provider=c['provider'], page=c['page'], licence=c['licence'], authors=c['authors'])


def _base_spec(spec):
    """A source material's spec for material.synthesise: the base comes from the texels, so no preset is resolved."""
    return dict({k: v for k, v in spec.items() if k in ('layers', 'variation', 'scale')}, albedo=[0.5, 0.5, 0.5], rough=0.5, metal=0)


def _trim_textures(r, size, density, log=print):
    albedo = np.zeros((size, size, 3)); rough = np.ones((size, size)); metal = np.zeros((size, size)); height = np.zeros((size, size))
    src_normal = np.dstack([np.zeros((size, size)), np.zeros((size, size)), np.ones((size, size))])   # library sources' own normals
    ys, xs = np.mgrid[0:size, 0:size]
    period = size / density
    facemat = np.full((size, size), -1)
    for name, (v0, v1) in r['texture']['strips'].items():
        rows = (ys >= v0 * size) & (ys < v1 * size)
        facemat[rows] = list(r['materials']).index(name)
        x, y = (xs[rows] + 0.5) / density, (ys[rows] + 0.5 - v0 * size) / density
        P = np.column_stack([x, y, np.zeros_like(x)])
        N = np.tile([0, 0, 1.0], (len(x), 1))
        edge = np.minimum(y, (v1 - v0) * size / density - y)
        curv = material.smooth(0.015, 0.0, edge) * 0.8                  # worn where the strip's edges fold round
        ctx = material.Ctx(P, N, np.ones(len(x)), curv, period=period, texel=1.0 / density)
        spec_ = r['materials'][name]
        if isinstance(spec_, dict) and 'source' in spec_:
            from .library import texset
            g = texset.project(spec_, P, N, np.tile([1, 0, 0.0], (len(x), 1)), np.tile([0, 1, 0.0], (len(x), 1)), 1.0 / density, period=period)
            ctx.base = dict(albedo=g['albedo'], rough=g['rough'], metal=g['metal'])
            log('  trim %-10s from %s, tile %s m%s' % (name, spec_['source'], g['tile_m'], '; defaulted ' + '; '.join(g['made']) if g['made'] else ''))
            albedo[rows], rough[rows], metal[rows], height[rows] = material.synthesise(_base_spec(spec_), ctx)
            height[rows] += g['height']
            src_normal[rows] = g['normal']
            continue
        albedo[rows], rough[rows], metal[rows], height[rows] = material.synthesise(spec_, ctx)
        log('  strip %-10s v %.2f-%.2f' % (name, v0, v1))
    hx = (np.roll(height, -1, 1) - np.roll(height, 1, 1)) / 2 * density   # wraps in u: the strip repeats
    hy = np.zeros_like(height); hy[1:-1] = (height[2:] - height[:-2]) / 2 * density
    n = np.dstack([-hx, -hy, np.ones_like(height)]); n /= np.linalg.norm(n, axis=-1, keepdims=True)
    n = bake.blend_normals(src_normal, n)
    return dict(albedo=albedo, normal=n, orm=np.dstack([np.ones_like(rough), rough, metal]), mask=np.ones((size, size), bool),
                facemat=facemat)


def _collision(r, parts, R_list, pivot):
    c = r['collision']; mode = c['mode']
    allp = np.vstack([R['P'] for R in R_list[:1]])
    if mode == 'none': return []
    if mode == 'box': return [collision.obb(allp)]
    if mode == 'hull': return [collision.hull(allp, c['max_points'])]
    if mode == 'decompose': return collision.decompose(R_list[0], c['max_hulls'], c.get('concavity', 0.04), max_points=c['max_points'])
    if mode == 'proxies':
        # authored proxies in the recipe frame, each {"min": [x,y,z], "max": [x,y,z]} (a box) or {"points": [[x,y,z],...]}
        # (a convex hull): an opening that a decomposition would fill (a doorway, a hatch) stays open. Runtime shapes
        # are the existing box and hull.
        if r.get('pivot', 'origin') != 'origin': raise ValueError("collision proxies are in the recipe frame: needs pivot 'origin'")
        return [collision.aabb(np.array([b['min'], b['max']], float)) if 'min' in b else collision.hull(np.asarray(b['points'], float), c['max_points'])
                for b in c['proxies']]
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
    r = {k: v for k, v in r.items() if k != 'base_dir'}   # where the recipe lies is not what it is
    return hashlib.sha256(json.dumps(r, sort_keys=True, separators=(',', ':')).encode()).hexdigest()[:16]


def _mesh_d(m): return dict(P=m.P, T=m.T, mat=m.mat, uv=m.uv, chart=m.chart, smooth=m.smooth)
def _mesh_m(d): return M.Mesh(**d)


def _dropped(p, r, blender):
    """{source material: [what it asks for that the file cannot carry]} for an import part (importers.Material.dropped),
    for the source materials whose recipe material takes its look from the source ({"import": ...}); one mapped to a
    preset or a library material loses nothing it was asked to keep."""
    from . import importers
    base = r.get('base_dir', '.')
    path = p['file'] if os.path.isabs(p['file']) else os.path.join(base, p['file'])
    names, mapping = list(r['materials']), p.get('materials', {})
    def recipe_mat(m): return mapping.get(m.name) or (m.name if m.name in names else p.get('material', names[0]))
    def from_source(n): s = r['materials'].get(n); return isinstance(s, dict) and 'import' in s
    return {m.name: list(m.dropped) for m in importers.load(path, blender).materials if m.dropped and from_source(recipe_mat(m))}


def _import_keys(r):
    """Content digests of every file the recipe imports, in recipe order."""
    from .importers import input_digest
    files = [p['file'] for p in r['parts'] if p.get('shape') == 'import']
    if r['bake'].get('source'): files.append(r['bake']['source']['file'])
    base = r.get('base_dir', '.')
    return [input_digest(f if os.path.isabs(f) else os.path.join(base, f)) for f in files]


def build(recipe, out_dir, texture_max=None, preview=True, pngs=False, blender=None, log=print, cache=None, force=False):
    """Recipe in, .yda out. With a cache (yda.cache.Cache, the default), each stage is looked up by the digest of its
    inputs first, and a build whose every input is the same as that of the file already in out_dir is not redone."""
    from .cache import Cache
    cache = Cache() if cache is None else cache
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
    imports = _import_keys(r)
    uses_blender = blender is not None and (any(p.get('blender') for p in r['parts']) or any(os.path.splitext(p.get('file', ''))[1].lower() in ('.fbx', '.blend', '.dae', '.ply', '.stl', '.abc', '.usd', '.usda', '.usdc', '.usdz', '.x3d') for p in r['parts']))
    bver = blender.version() if blender is not None else None
    path = os.path.join(out_dir, r['id'] + '.yda')
    # The key of the whole build: if the file there was made from the same inputs, it is up to date.
    names = list(r['materials'])
    gkey = cache.key('geometry', r['parts'], names, r['pivot'], r['texture'], imports, bver if uses_blender else None)
    lkey = cache.key('lod', gkey, r['lod'])
    high_wanted = r['texture']['mode'] == 'atlas' and r['bake']['highpoly'] != 'off' and (
        r['bake'].get('source') or (blender is not None and any(p.get('detail') == 'high' or 'high' in p for p in r['parts'])))
    hkey = cache.key('high', lkey, r['bake'], [p for p in r['parts'] if p.get('detail') == 'high' or 'high' in p], imports,
                     bver if blender is not None else 'cpu') if high_wanted else None
    srcs = {n: source_key(m) for n, m in r['materials'].items() if isinstance(m, dict) and 'source' in m}
    if r.get('detail', {}).get('source'): srcs = dict(srcs, _detail=source_key(r['detail']))
    tkey = cache.key('textures', lkey, hkey, r['materials'], r['texture'], r['bake'], imports, bool(pngs), srcs or None,
                     *([r['detail']] if r.get('detail') else []))
    ckey = cache.key('collision', lkey, r['collision'])
    build_key = cache.key('textures:build', gkey, lkey, hkey, tkey, ckey, recipe_hash(recipe), VERSION, {k: r.get(k) for k in ('sockets', 'grid', 'description', 'provenance', 'class', 'id')},
                          *([r['surface']] if r['surface']['kind'] != 'opaque' else []))
    report_path = os.path.join(out_dir, r['id'] + '.report.json')
    if not force and cache.root and os.path.exists(path) and os.path.exists(report_path):
        try:
            old = export.read(path)['meta']
            from . import validate
            if old.get('build_key') == build_key and validate.content_check(path, old)[1] and (not preview or os.path.exists(os.path.join(out_dir, r['id'] + '.preview.png'))) \
                    and (not pngs or os.path.exists(os.path.join(out_dir, r['id'] + '.albedo.png'))):
                rep = json.load(open(report_path))
                rep.update(cache='up to date', total_seconds=round(time.time() - t0, 2))
                log('%s: up to date' % r['id'])
                return rep
        except (OSError, ValueError, KeyError):
            pass

    g = cache.get('geometry', gkey)
    if g is None:
        m, parts = assemble(r, blender=blender)
        pivot = _pivot(r, m)
        m = M.transform(m, M.matrix(at=pivot))
        lap('assemble')
        m, size, density = _uv(r, m)
        g = dict(m=_mesh_d(m), pivot=pivot, size=size, density=density, parts=[(p, _mesh_d(pm)) for p, pm in parts])
        cache.put('geometry', gkey, g)
        lap('uv')
    m, pivot, size, density = _mesh_m(g['m']), g['pivot'], g['size'], g['density']
    parts = [(p, _mesh_m(d)) for p, d in g['parts']]
    L = cache.get('lod', lkey)
    if L is None:
        levels = lod.chain(m, r['lod']['ratios'], r['lod']['screen_px'])
        R_list = [_streams(l['mesh']) for l in levels]
        vox = bake.Voxels(R_list[0])
        reach = bake.default_reach(R_list[0])
        colours = []
        for R in R_list:
            col = np.full((len(R['P']), 4), 255, np.uint8)
            col[:, 0] = np.round(np.clip(vox.ao(R['P'], R['N'], reach, rays=24), 0, 1) * 255)
            col[:, 1] = 128
            colours.append(col)
        L = dict(levels=[{k: v for k, v in l.items() if k != 'mesh'} for l in levels], R=R_list, colours=colours)
        cache.put('lod', lkey, L)
    levels, R_list = L['levels'], L['R']
    lap('lod')
    log('%s: %s faces per LOD, texture %d px, %.0f px/m' % (r['id'], [l['faces'] for l in levels], size, density))
    high_maps, used_high = None, False
    # high_wanted, not hkey, decides: with the cache off every key is None, and the bake must still run.
    if high_wanted:
        high_maps = cache.get('high', hkey)
        if high_maps is not None: used_high = True
    if high_wanted and high_maps is None:
        hs = high_source(r, pivot, blender)
        if hs is not None and (blender is None or r['bake']['highpoly'] == 'cpu'):
            from . import transfer
            from .importers import Material
            reach = float(r['bake'].get('reach', 0.03))
            maps0 = bake.surface_maps(R_list[0], size)
            high_maps = transfer.normal_bake(maps0, transfer.Source(hs.P, hs.T, None, np.zeros(len(hs.T), np.int64), [Material('high')]), reach)
            log('  CPU high-poly bake: %d high triangles, %.1f%% of texels within %.0f mm' % (len(hs.T), 100 * high_maps['coverage'], reach * 1000))
        elif hs is not None:
            high_maps = blender.bake(R_list[0], hs, size, log=log)
        else:
            hm, _ = assemble(r, high=True, blender=blender)
            hm = M.transform(hm, M.matrix(at=pivot))
            high_maps = blender.bake(R_list[0], hm, size, log=log)
        used_high = True
        cache.put('high', hkey, high_maps)
    elif r['bake']['highpoly'] == 'blender' and blender is None:
        raise RuntimeError('bake.highpoly is "blender" but Blender is not available')
    skipped = [p.get('name', p['shape']) for p in r['parts'] if p.get('detail') == 'high'] if not used_high else []
    if skipped: log('  no high-poly bake: %d detail parts (%s) are not in this build' % (len(skipped), ', '.join(skipped[:4])))
    T = cache.get('textures', tkey)
    if T is None:
        has_imports = any(p.get('shape') == 'import' for p in r['parts'])
        sources = (lambda: import_sources(r, pivot, blender)) if has_imports else ()
        if r['texture']['mode'] == 'atlas':
            tex = _atlas_textures(r, R_list[0], size, density, high_maps, log, sources, cache, lkey if cache.root else None, imports)
        else:
            tex = _trim_textures(r, size, density, log)
        lap('bake')
        if r.get('detail'):
            # the detail slot: a tiling map over the unique ones; the albedo's alpha says where and how much (yda.detail)
            from . import detail as DT
            dimg, dmeta = DT.make(r['detail'], density)
            w = DT.weights(r['detail'], list(r['materials']), tex['facemat'], r['surface']['kind'] == 'glazing')
            tex['albedo'] = np.dstack([tex['albedo'][..., :3], w])
            tex['detail'] = dimg
            log('  detail %s: %d px over %.3g m (%.0f px/m), high-passed at %.2f detail texels'
                % (dmeta.get('source', 'procedural'), dmeta['size'], dmeta['tile_m'], dmeta['density'], dmeta['highpass_texels']))
        enc = {}
        for slot in export.SLOTS:
            if slot not in tex: continue
            fmt, data = texture.encode(slot, tex[slot])
            enc[slot] = (fmt, size if slot != 'detail' else tex[slot].shape[0], data)
        T = dict(enc=enc, detail=dmeta if r.get('detail') else None)
        if pngs:
            T['pngs'] = {}
            for slot in ('albedo', 'normal', 'orm'):
                img = tex[slot]
                if slot == 'albedo': img = texture.srgb(img)
                if slot == 'normal': img = img * 0.5 + 0.5
                T['pngs'][slot] = texture.to8(np.clip(img, 0, 1)).astype(np.uint8)
        cache.put('textures', tkey, T)
        lap('compress')
    enc = T['enc']
    C = cache.get('collision', ckey)
    if C is None:
        shapes = _collision(r, parts, R_list, pivot)
        def area(m): return float(M.face_normals(m.P, m.T)[1].sum())
        ignored = 0.0
        if r['collision']['mode'] == 'parts':
            total = sum(area(pm) for _, pm in parts) or 1.0
            ignored = sum(area(pm) for p, pm in parts if p.get('collide', 'box') == 'none') / total
        C = dict(shapes=shapes, ignored=ignored)
        cache.put('collision', ckey, C)
    shapes, ignored = C['shapes'], C['ignored']
    lods = [dict(R=R, colour=col, error_m=l['error_m'], distance_m=l['distance_m']) for l, R, col in zip(levels, R_list, L['colours'])]
    lap('collision')
    P0 = R_list[0]['P']
    lo, hi = P0.min(0), P0.max(0)
    radius = float(np.linalg.norm(P0 - (lo + hi) / 2, axis=1).max())
    dens = uvm.density_stats(P0, R_list[0]['I'].astype(np.int64), R_list[0]['UV0'][R_list[0]['I'].astype(np.int64)], size)
    sources_meta = [dict(file=os.path.basename(p['file']), digest=d) for p, d in zip([p for p in r['parts'] if p.get('shape') == 'import'] + ([r['bake']['source']] if r['bake'].get('source') else []), imports)]
    for s_, p in zip(sources_meta, [p for p in r['parts'] if p.get('shape') == 'import']):   # the bake source gives shape only
        dropped = _dropped(p, r, blender)
        if dropped: s_['dropped'] = dropped
    meta = dict(
        id=r['id'], **{'class': r['class']}, description=r['description'], provenance=r['provenance'],
        tool=dict(name='yd-asset', version=VERSION), recipe_hash=recipe_hash(recipe), build_key=build_key, units='m', up='+y', front='-z',
        pivot=r['pivot'], pivot_offset=[round(float(v), 6) for v in pivot], bounds=dict(min=lo.tolist(), max=hi.tolist(), radius=radius),
        sockets=r['sockets'], grid=r.get('grid'),
        materials=[dict(name=n, preset=(s if isinstance(s, str) else s.get('preset')), **({'import': s['import']} if isinstance(s, dict) and 'import' in s else {}),
                        **(_source_meta(s['source']) if isinstance(s, dict) and s.get('source') else {}))
                   for n, s in r['materials'].items()],
        texture=dict(mode=r['texture']['mode'], size=size, density_target=r['texture']['density'], density=density,
                     density_stats=dens, slots=[s for s in export.SLOTS if s in enc], strips=r['texture'].get('strips'),
                     **({'detail': T['detail'], 'detail_tile_m': T['detail']['tile_m']} if T.get('detail') else {}),
                     capped=bool(texture_max) and texture_max < spec.CLASSES[r['class']]['max_size']),
        lods=[dict(faces=l['faces'], vertices=len(R['P']), error_m=l['error_m'], distance_m=l['distance_m']) for l, R in zip(levels, R_list)],
        cull_distance_m=float(lod.switch_distance(2 * radius, screen_px=4.0)),
        collision=dict(mode=r['collision']['mode'], shapes=len(shapes), ignored_area=round(ignored, 4)),
        bake=dict(ao=r['bake']['ao'], highpoly=used_high, skipped_detail_parts=len(skipped),
                  coverage=None if high_maps is None else round(high_maps['coverage'], 4)),
        class_budget=spec.CLASSES[r['class']])
    if r['surface']['kind'] != 'opaque': meta['surface'] = r['surface']   # opaque files stay as they were
    if sources_meta: meta['sources'] = sources_meta
    nbytes = export.write(path, meta, lods, enc, shapes)
    lap('write')
    from . import validate
    report = validate.check(path)
    lap('validate')
    if pngs:
        for slot, img in T.get('pngs', {}).items(): texture.png(os.path.join(out_dir, '%s.%s.png' % (r['id'], slot)), img)
    if preview:
        from . import preview as pv
        pv.contact_sheet(path, os.path.join(out_dir, r['id'] + '.preview.png'))
        lap('preview')
    report.update(file=path, bytes=nbytes, seconds=timings, total_seconds=round(time.time() - t0, 2),
                  cache={k: v for k, v in cache.stats.items()})
    with open(report_path, 'w') as f: json.dump(report, f, indent=1)
    return report
