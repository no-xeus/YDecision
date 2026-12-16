"""yda.family: many distinct assets from one recipe, for streaming and diversity benchmarks.

variants(recipe, n, seed=0) -> [recipe]   ids <id>_v000 ...; each differs in every material layer's seed and amount, in
                                          the presets' variation, and, for one in `reshape`, in its proportions (all
                                          part positions and sizes scaled by 0.85-1.15 along each axis), so geometry,
                                          UVs and LODs differ too, not only texels.
build_all(recipes, out_dir, jobs, **build options) -> [report]   in parallel processes

`yd-asset family RECIPE -n 320 -o DIR [--texture-max 512] [--jobs 10] [--reshape 4]` writes the variants' .yda files
and a family.json listing them. The variants are benchmark material, not content: they live in the build tree.
"""
import copy, json, multiprocessing, os, random
from concurrent.futures import ProcessPoolExecutor


def _scale_part(p, k):
    for key in ('at',):
        if key in p: p[key] = [float(x) * s for x, s in zip(p[key], k)]
    if 'size' in p and isinstance(p['size'], list): p['size'] = [float(x) * s for x, s in zip(p['size'], k)]
    if p.get('shape') == 'lathe' and 'profile' in p:
        p['profile'] = [[float(r) * (k[0] + k[2]) / 2, float(y) * k[1]] for r, y in p['profile']]
    for key, axis in (('width', 0), ('height', 1)):
        if key in p and isinstance(p[key], (int, float)): p[key] = float(p[key]) * k[axis]
    if 'array' in p: p['array']['step'] = [float(x) * s for x, s in zip(p['array']['step'], k)]
    for op in p.get('ops', []):
        if 'center' in op: op['center'] = [float(x) * s for x, s in zip(op['center'], k)]


def variants(recipe, n, seed=0, reshape=4):
    out = []
    for i in range(n):
        rng = random.Random('%s/%d/%d' % (recipe['id'], seed, i))
        r = copy.deepcopy(recipe)
        r['id'] = ('%s_v%03d' % (recipe['id'][:40], i))[:48]
        r['description'] = 'Variant %d of %s, for benchmarks.' % (i, recipe['id'])
        r.setdefault('provenance', {})['source'] = 'yd-asset family of %s' % recipe['id']
        for name, m in r['materials'].items():
            if isinstance(m, str): m = r['materials'][name] = {'preset': m}
            m['variation'] = round(rng.uniform(0.04, 0.16), 3)
            for L in m.get('layers', []):
                L['seed'] = rng.randrange(1, 10 ** 6)
                if 'amount' in L: L['amount'] = round(min(1.0, float(L['amount']) * rng.uniform(0.6, 1.3)), 3)
                if 'coverage' in L: L['coverage'] = round(min(0.9, float(L['coverage']) * rng.uniform(0.5, 1.8)), 3)
        if reshape and i % reshape == 0:
            k = [rng.uniform(0.85, 1.15) for _ in range(3)]
            if r.get('class') == 'kit': k[0] = 1.0     # kit pieces keep their grid length
            for p in r['parts']: _scale_part(p, k)
            for s in r.get('sockets', []):
                if 'at' in s: s['at'] = [float(x) * f for x, f in zip(s['at'], k)]
        out.append(r)
    return out


def _one(args):
    r, out_dir, opts = args
    done = os.path.join(out_dir, r['id'] + '.report.json')   # written last: a variant built before is kept
    if os.path.exists(done) and os.path.exists(os.path.join(out_dir, r['id'] + '.yda')):
        rep = json.load(open(done))
        return dict(id=r['id'], status=rep['status'], bytes=rep['bytes'], seconds=0, file=rep['file'], kept=True)
    from . import build, blender
    bl = None if opts.pop('no_blender', True) else blender.find()
    try:
        rep = build.build(r, out_dir, blender=bl, log=lambda *x: None, **opts)
        return dict(id=r['id'], status=rep['status'], bytes=rep['bytes'], seconds=rep['total_seconds'], file=rep['file'],
                    cache=rep.get('cache'))
    except Exception as e:   # a variant that cannot be built is reported, the others go on
        return dict(id=r['id'], status='error', error=str(e))


def build_all(recipes, out_dir, jobs=None, **opts):
    os.makedirs(out_dir, exist_ok=True)
    jobs = jobs or max(1, (os.cpu_count() or 2) - 2)
    # One thread of linear algebra each: many processes with many threads each fight over the cores.
    for k in ('OMP_NUM_THREADS', 'OPENBLAS_NUM_THREADS', 'MKL_NUM_THREADS'): os.environ.setdefault(k, '1')
    # Forked, so the workers need not import the command-line script that started them.
    with ProcessPoolExecutor(jobs, mp_context=multiprocessing.get_context('fork')) as ex:
        return list(ex.map(_one, [(r, out_dir, dict(opts)) for r in recipes]))
