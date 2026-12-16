"""yda.assembly: large things made of reusable components: a depot of kit walls and props, a ship's deck of modules.

An assembly recipe names its components once and places them as many times as it likes; components are recipes
(built here, through the cache), built .yda files, or other assemblies (flattened, their names prefixed). The result
is a manifest, <id>.yds, that the engine reads (asset/runtime/yda_assembly.h) and the .yda files it names.
{
  "id": "depot", "kind": "assembly", "description": "...",
  "components": {"wall": "../wall_module.json", "drum": {"asset": "drum_fuel.yda"}, "row": {"assembly": "row.json"}},
  "instances": [
    {"name": "wall_a", "component": "wall", "at": [0, 0, 0], "rot": [0, 90, 0], "scale": 1},
    {"name": "wall_b", "component": "wall", "attach": {"socket": "left", "to": "wall_a.right"}},   # socket to socket
    {"name": "drums", "component": "drum", "at": [1, 0, 2], "array": {"count": 3, "step": [0.7, 0, 0]}}
  ],
  "sockets": [{"name": "east", "from": "wall_b.right"}]        # what this assembly offers those that use it
}
Attaching turns the instance so that its socket points against the target's and puts the two sockets together.
Paths are relative to the recipe.

Stable metadata: each instance has a key, the digest of the assembly id and its name path ("row/wall_a"), so keys stay
the same when instances are added, removed or reordered; each component records the content digest of its file, so a
consumer can tell which ones changed. The manifest has a build key like a .yda's; an assembly whose components and
recipe are unchanged is not rewritten.

build(recipe, out_dir, base_dir, **build options) -> report    check(path) -> report
"""
import hashlib, json, os, re
import numpy as np
from . import VERSION, export, spec

FORMAT = 'yds1'


def _quat(Rm):
    t = np.trace(Rm)
    if t > 0:
        s = np.sqrt(t + 1) * 2; return np.array([(Rm[2, 1] - Rm[1, 2]) / s, (Rm[0, 2] - Rm[2, 0]) / s, (Rm[1, 0] - Rm[0, 1]) / s, s / 4])
    i = int(np.argmax(np.diag(Rm))); j, k = (i + 1) % 3, (i + 2) % 3
    s = np.sqrt(1 + Rm[i, i] - Rm[j, j] - Rm[k, k]) * 2
    q = np.zeros(4); q[i] = s / 4; q[j] = (Rm[j, i] + Rm[i, j]) / s; q[k] = (Rm[k, i] + Rm[i, k]) / s; q[3] = (Rm[k, j] - Rm[j, k]) / s
    return q / np.linalg.norm(q)


def _rot(deg):
    rx, ry, rz = np.radians(deg)
    X = np.array([[1, 0, 0], [0, np.cos(rx), -np.sin(rx)], [0, np.sin(rx), np.cos(rx)]])
    Y = np.array([[np.cos(ry), 0, np.sin(ry)], [0, 1, 0], [-np.sin(ry), 0, np.cos(ry)]])
    Z = np.array([[np.cos(rz), -np.sin(rz), 0], [np.sin(rz), np.cos(rz), 0], [0, 0, 1]])
    return Z @ Y @ X


def _between(a, b):
    """The smallest rotation taking unit a to unit b; half a turn about +y (or x) when they are opposite."""
    a, b = a / np.linalg.norm(a), b / np.linalg.norm(b)
    v, c = np.cross(a, b), float(np.dot(a, b))
    if c < -1 + 1e-9:
        axis = np.array([0, 1, 0.]) if abs(a[1]) < 0.9 else np.array([1, 0, 0.])
        axis = axis - a * np.dot(axis, a); axis /= np.linalg.norm(axis)
        return 2 * np.outer(axis, axis) - np.eye(3)
    K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + K + K @ K / (1 + c)


class Placed:
    def __init__(self, path, component, file, R, at, scale, sockets, digest, asset_id):
        self.path, self.component, self.file, self.R, self.at, self.scale = path, component, file, R, np.asarray(at, float), float(scale)
        self.sockets, self.digest, self.asset_id = sockets, digest, asset_id   # sockets: name -> (at, dir) in the assembly

    def socket(self, name):
        if name not in self.sockets: raise ValueError('%s has no socket %r; it has %s' % (self.path, name, ', '.join(self.sockets) or 'none'))
        return self.sockets[name]


def _component_file(c, base, out_dir, opts, log, depth):
    """-> ('asset', path) or ('assembly', [Placed], sockets)."""
    if isinstance(c, str): c = {'recipe': c} if c.endswith('.json') else {'asset': c}
    if 'asset' in c:
        p = c['asset'] if os.path.isabs(c['asset']) else os.path.join(base, c['asset'])
        if not os.path.exists(p): raise FileNotFoundError('component asset %s not found' % p)
        return 'asset', p
    if 'recipe' in c:
        from . import build
        p = c['recipe'] if os.path.isabs(c['recipe']) else os.path.join(base, c['recipe'])
        r = json.load(open(p)); r.setdefault('base_dir', os.path.dirname(os.path.abspath(p)))
        if r.get('kind') == 'assembly': return _component_file({'assembly': p}, base, out_dir, opts, log, depth)
        rep = build.build(r, out_dir, log=log, **opts)
        if rep['status'] == 'fail': raise ValueError('component %s fails validation: %s' % (p, [x['code'] for x in rep['checks'] if x['status'] == 'fail']))
        return 'asset', rep['file']
    if 'assembly' in c:
        p = c['assembly'] if os.path.isabs(c['assembly']) else os.path.join(base, c['assembly'])
        if depth > 8: raise ValueError('assemblies nest deeper than 8: a cycle? (%s)' % p)
        r = json.load(open(p))
        placed, sockets, _ = _layout(r, os.path.dirname(os.path.abspath(p)), out_dir, opts, log, depth + 1)
        return 'assembly', placed, sockets
    raise ValueError('a component is {"recipe": ...}, {"asset": ...} or {"assembly": ...}, not %r' % c)


def _asset_facts(path):
    meta = export.meta_of(path)
    socks = {s['name']: (np.asarray(s.get('at', [0, 0, 0]), float), np.asarray(s.get('dir', [0, 0, 1]), float)) for s in meta.get('sockets', [])}
    digest = meta.get('content', {}).get('asset') or hashlib.blake2b(open(path, 'rb').read(), digest_size=16).hexdigest()
    return socks, digest, meta['id'], meta


def _layout(r, base, out_dir, opts, log, depth=0):
    if r.get('kind') != 'assembly': raise ValueError('%s: not an assembly (kind must be "assembly")' % r.get('id'))
    if not spec.ID.match(r.get('id', '')): raise ValueError('assembly id %r: lowercase snake_case' % r.get('id'))
    comps = {}
    for name, c in r.get('components', {}).items(): comps[name] = _component_file(c, base, out_dir, opts, log, depth)
    placed, by_name = [], {}
    pending = []
    for inst in r.get('instances', []):
        n = inst.get('array', {}).get('count', 1)
        for i in range(int(n)):
            x = dict(inst); x['name'] = inst['name'] if n == 1 else '%s_%d' % (inst['name'], i)
            if n > 1: x['at'] = list(np.asarray(inst.get('at', [0, 0, 0]), float) + np.asarray(inst['array']['step'], float) * i)
            pending.append(x)
    names = [x['name'] for x in pending]
    dup = {n for n in names if names.count(n) > 1}
    if dup: raise ValueError('assembly %s: instance names must be unique: %s' % (r['id'], ', '.join(sorted(dup))))
    for _round in range(len(pending) + 1):   # attachments in any order, as long as what they attach to is placed
        left = []
        for x in pending:
            if x['component'] not in comps: raise ValueError('instance %s: no component %r; there are %s' % (x['name'], x['component'], ', '.join(comps)))
            att = x.get('attach')
            if att and att['to'].split('.')[0] not in by_name: left.append(x); continue
            s = float(x.get('scale', 1))
            R = _rot(x.get('rot', [0, 0, 0]))
            at = np.asarray(x.get('at', [0, 0, 0]), float)
            kind = comps[x['component']]
            if kind[0] == 'asset':
                socks, digest, aid, _ = _asset_facts(kind[1])
            else:
                socks, digest, aid = kind[2], None, None
            if att:
                tgt_name, _, tgt_sock = att['to'].rpartition('.')
                t_at, t_dir = by_name[tgt_name].socket(tgt_sock)
                if att['socket'] not in socks: raise ValueError('instance %s: component %s has no socket %r; it has %s' % (x['name'], x['component'], att['socket'], ', '.join(socks) or 'none'))
                s_at, s_dir = socks[att['socket']]
                # First turn its socket against the target's, then about that line by "turn" degrees, then meet.
                R = _between(R @ s_dir, -t_dir) @ R
                if att.get('turn'):
                    a = np.radians(float(att['turn'])); k = -t_dir / np.linalg.norm(t_dir)
                    K = np.array([[0, -k[2], k[1]], [k[2], 0, -k[0]], [-k[1], k[0], 0]])
                    R = (np.eye(3) + np.sin(a) * K + (1 - np.cos(a)) * K @ K) @ R
                at = t_at - R @ (s_at * s) + float(att.get('gap', 0.0)) * t_dir / np.linalg.norm(t_dir)   # gap: apart along the target's socket
            world = {k: (R @ (a_ * s) + at, R @ d_) for k, (a_, d_) in socks.items()}
            if kind[0] == 'asset':
                p = Placed(x['name'], x['component'], kind[1], R, at, s, world, digest, aid)
                placed.append(p); by_name[x['name']] = p
            else:   # an assembly: its instances, moved with it, under its name
                for q in kind[1]:
                    placed.append(Placed(x['name'] + '/' + q.path, q.component, q.file, R @ q.R, R @ (q.at * s) + at, q.scale * s,
                                         {k: (R @ (a_ * s) + at, R @ d_) for k, (a_, d_) in q.sockets.items()}, q.digest, q.asset_id))
                by_name[x['name']] = Placed(x['name'], x['component'], None, R, at, s, world, None, None)
        if not left: break
        if len(left) == len(pending):
            raise ValueError('assembly %s: attachments that cannot be placed (a cycle, or a target that does not exist): %s'
                             % (r['id'], ', '.join('%s -> %s' % (x['name'], x['attach']['to']) for x in left)))
        pending = left
    sockets = {}
    for s in r.get('sockets', []):
        who, _, name = s['from'].rpartition('.')
        if who not in by_name: raise ValueError('assembly socket %s: no instance %r' % (s['name'], who))
        sockets[s['name']] = by_name[who].socket(name)
    return placed, sockets, comps


def build(recipe, out_dir, base_dir='.', log=print, **opts):
    os.makedirs(out_dir, exist_ok=True)
    placed, sockets, comps = _layout(recipe, base_dir, out_dir, opts, log)
    files = sorted({p.file for p in placed})
    lo, hi = np.full(3, np.inf), np.full(3, -np.inf)
    tris, components = 0, []
    for f in files:
        _, digest, aid, meta = _asset_facts(f)
        components.append(dict(file=os.path.relpath(f, out_dir), id=aid, asset_digest=digest, lod0_faces=meta['lods'][0]['faces'],
                               bytes=os.path.getsize(f), **{'class': meta.get('class')}))
    by_file = {c['file']: c for c in components}
    instances = []
    for p in placed:
        rel = os.path.relpath(p.file, out_dir)
        _, _, _, meta = _asset_facts(p.file)
        b = np.array([meta['bounds']['min'], meta['bounds']['max']])
        corners = np.array([[b[i, 0], b[j, 1], b[k, 2]] for i in (0, 1) for j in (0, 1) for k in (0, 1)]) * p.scale
        w = corners @ p.R.T + p.at
        lo, hi = np.minimum(lo, w.min(0)), np.maximum(hi, w.max(0))
        tris += by_file[rel]['lod0_faces']
        q = _quat(p.R)
        key = hashlib.blake2b(('%s/%s' % (recipe['id'], p.path)).encode(), digest_size=8).hexdigest()
        instances.append(dict(key=key, name=p.path, component=p.component, file=rel, px=float(p.at[0]), py=float(p.at[1]), pz=float(p.at[2]),
                              qx=float(q[0]), qy=float(q[1]), qz=float(q[2]), qw=float(q[3]), s=p.scale))
    man = dict(format=FORMAT, id=recipe['id'], description=recipe.get('description', ''), tool=dict(name='yd-asset', version=VERSION),
               units='m', up='+y', bounds=dict(min=lo.tolist(), max=hi.tolist()),
               sockets=[dict(name=n, at=a.tolist(), dir=d.tolist()) for n, (a, d) in sockets.items()],
               components=components, instances=instances,
               totals=dict(instances=len(instances), distinct_assets=len(components), lod0_faces=tris,
                           bytes=sum(c['bytes'] for c in components)))
    # The build key covers what was laid out, nested assemblies included, and the content of every component.
    man['build_key'] = hashlib.blake2b(json.dumps(man, sort_keys=True).encode(), digest_size=16).hexdigest()
    path = os.path.join(out_dir, recipe['id'] + '.yds')
    old = None
    if os.path.exists(path):
        try: old = json.load(open(path))
        except ValueError: old = None
    if not old or old.get('build_key') != man['build_key']:
        with open(path, 'w') as f: json.dump(man, f, indent=1)
    rep = check(path)
    rep.update(file=path, rewritten=not old or old.get('build_key') != man['build_key'])
    return rep


def check(path):
    """The manifest against its files: present, unchanged since it was written, keys unique, transforms sound."""
    man = json.load(open(path))
    base = os.path.dirname(path)
    out = []
    add = lambda code, ok, msg='', value=None: out.append(dict(code=code, status='pass' if ok else 'fail', **({'msg': msg} if not ok else {}), **({'value': value} if value is not None else {})))
    add('FORMAT', man.get('format') == FORMAT, 'not a %s manifest' % FORMAT)
    keys = [i['key'] for i in man.get('instances', [])]
    add('KEYS', len(keys) == len(set(keys)) and all(re.match('^[0-9a-f]{16}$', k) for k in keys), 'instance keys must be unique', len(keys))
    changed, missing = [], []
    for c in man.get('components', []):
        f = os.path.join(base, c['file'])
        if not os.path.exists(f): missing.append(c['file']); continue
        if _asset_facts(f)[1] != c['asset_digest']: changed.append(c['file'])
    add('COMPONENTS', not missing and not changed, 'missing %s; changed since written %s' % (missing, changed), len(man.get('components', [])))
    files = {c['file'] for c in man.get('components', [])}
    sound = all(i['file'] in files and abs(np.linalg.norm([i['qx'], i['qy'], i['qz'], i['qw']]) - 1) < 1e-4 and i['s'] > 0
                and all(np.isfinite([i['px'], i['py'], i['pz']])) for i in man.get('instances', []))
    add('INSTANCES', sound, 'instances must name a component, with a unit rotation and a positive scale')
    status = 'fail' if any(c['status'] == 'fail' for c in out) else 'pass'
    return dict(asset=man.get('id'), status=status, checks=out, counts={'pass': sum(c['status'] == 'pass' for c in out), 'warn': 0,
                'fail': sum(c['status'] == 'fail' for c in out)}, totals=man.get('totals'))
