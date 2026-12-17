"""yda.library.catalog: reusable components (PA6): what exists, what it offers, and where it came from.

asset/library/components/<id>.json (schema ydcomp/1):
  id, title, category, tags, description
  asset        {recipe: repo path of the recipe or the generator that writes it, yda: build path of the compiled asset}
  size_m       [x, y, z] in the component's own frame (metres), as last measured from the compiled asset
  frame        what the origin and axes are ("origin on the hinge line; +z out of the panel")
  interfaces   [{kind: hinge|rotary|press|slider|socket|grip|mount|seal, name, axis, travel, positions, notes}]
  materials    recipe material names it needs
  provenance   {source, author, licence}
  status       review state (yda.workspace.STATES)
  used_by      where it is placed now
  variants     ids of components that differ only in colour or detail

Search is deterministic metadata scoring (terms in id, title, tags, category, description; filters on category, size and
interface), no learned embedding. `inspect` re-measures the compiled asset when it exists and reports COMPONENT_STALE
when the manifest no longer matches it.
"""
import json, os
import numpy as np

SCHEMA = 'ydcomp/1'
HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..', '..'))
ROOT = os.path.join(REPO, 'asset', 'library', 'components')
CATEGORIES = ('switch', 'knob', 'button', 'breaker', 'guard', 'gauge', 'handle', 'lever', 'hinge', 'latch', 'fastener', 'seal',
              'panel', 'vent', 'light', 'display', 'seat', 'pipe', 'cable', 'container', 'structure', 'rock', 'module')
INTERFACES = ('hinge', 'rotary', 'press', 'slider', 'socket', 'grip', 'mount', 'seal')
REQUIRED = ('id', 'title', 'category', 'asset', 'interfaces', 'provenance')


def paths():
    extra = [p for p in os.environ.get('YD_COMPONENTS', '').split(os.pathsep) if p]
    return extra + [ROOT]


def all_manifests():
    out = {}
    for d in paths():
        if not os.path.isdir(d): continue
        for f in sorted(os.listdir(d)):
            if f.endswith('.json'):
                with open(os.path.join(d, f)) as fh: m = json.load(fh)
                m['_path'] = os.path.join(d, f)
                out.setdefault(m['id'], m)
    return out


def validate(m):
    p = []
    if m.get('schema') != SCHEMA: p.append('SCHEMA: %r, expected %s' % (m.get('schema'), SCHEMA))
    for k in REQUIRED:
        if k not in m: p.append('FIELD: %s is missing' % k)
    if m.get('category') not in CATEGORIES: p.append('CATEGORY: %r: one of %s' % (m.get('category'), ', '.join(CATEGORIES)))
    for i in m.get('interfaces', []):
        if i.get('kind') not in INTERFACES: p.append('INTERFACE: %r: one of %s' % (i.get('kind'), ', '.join(INTERFACES)))
    if not m.get('provenance', {}).get('licence'): p.append('PROVENANCE: licence unknown; the component is not distribution-ready')
    return p


def _measure(yda):
    from .. import export
    a = export.read(yda); g = a['lods'][0]; P = np.asarray(g['P'], float)
    mats = (a.get('meta') or {}).get('materials')
    return dict(size_m=np.ptp(P, 0).round(4).tolist(), min=P.min(0).round(4).tolist(), max=P.max(0).round(4).tolist(),
                triangles=int(len(g['I']) // 3), materials=[x['name'] if isinstance(x, dict) else x for x in mats] if mats else None)


def _yda(m):
    y = m.get('asset', {}).get('yda')
    if not y: return None
    return y if os.path.isabs(y) else os.path.join(REPO, y)


def inspect(cid):
    ms = all_manifests()
    if cid not in ms: raise ValueError('COMPONENT_UNKNOWN: %r' % cid)
    m = dict(ms[cid]); probs = validate(m)
    y = _yda(m)
    if y and os.path.exists(y):
        meas = _measure(y); m['measured'] = meas
        if m.get('size_m') and np.abs(np.asarray(m['size_m']) - meas['size_m']).max() > 5e-4:
            probs.append('COMPONENT_STALE: the manifest says %s m, the compiled asset is %s m' % (m['size_m'], meas['size_m']))
    elif y:
        probs.append('NOT_BUILT: %s does not exist; build it (%s)' % (m['asset']['yda'], m['asset'].get('build', 'see asset.recipe')))
    m['problems'] = probs
    return m


def search(query='', category=None, max_size=None, min_size=None, interface=None, limit=8):
    terms = [t for t in query.lower().replace('_', ' ').split() if t]
    rows = []
    for cid, m in sorted(all_manifests().items()):
        if category and m.get('category') != category: continue
        size = max(m.get('size_m') or [0])
        if max_size is not None and size > float(max_size): continue
        if min_size is not None and size < float(min_size): continue
        kinds = {i.get('kind') for i in m.get('interfaces', [])}
        if interface and interface not in kinds: continue
        hay = {'id': cid.replace('_', ' ').lower(), 'title': m.get('title', '').lower(), 'tags': ' '.join(m.get('tags', [])).lower(),
               'category': m.get('category', ''), 'description': m.get('description', '').lower(), 'interfaces': ' '.join(sorted(kinds))}
        w = {'id': 3, 'title': 2, 'tags': 2, 'category': 2, 'interfaces': 1.5, 'description': 1}
        score = sum(max((w[k] for k, v in hay.items() if t in v.split() or t in v), default=0) for t in terms) / max(len(terms), 1) / 3 if terms else 1.0
        if terms and score == 0: continue
        rows.append(dict(id=cid, title=m.get('title'), category=m.get('category'), size_m=m.get('size_m'), interfaces=sorted(kinds),
                         status=m.get('status', 'unreviewed'), licence=m.get('provenance', {}).get('licence'), score=round(score, 3)))
    rows.sort(key=lambda r: (-r['score'], r['id']))
    return rows[:limit]


def register(path, measure=True):
    with open(path) as f: m = json.load(f)
    p = [x for x in validate(m) if not x.startswith('PROVENANCE')]
    if p: raise ValueError('; '.join(p))
    y = _yda(m)
    if measure and y and os.path.exists(y): m['size_m'] = _measure(y)['size_m']
    os.makedirs(ROOT, exist_ok=True)
    dst = os.path.join(ROOT, m['id'] + '.json')
    with open(dst, 'w') as f: json.dump(m, f, indent=1); f.write('\n')
    return dst


def cli(a, out):
    if a.op == 'search':
        r = search(a.query, a.category, a.max_size, a.min_size, a.interface, a.limit)
        return out(a, 'component search', r, summary='\n'.join('%-5.2f %-28s %-10s %-22s %s' % (x['score'], x['id'], x['category'], 'x'.join('%.3f' % v for v in x['size_m'] or []),
                                                                                         ','.join(x['interfaces'])) for x in r) or 'no components')
    if a.op == 'list':
        r = search('', limit=10 ** 6)
        return out(a, 'component list', r, summary='\n'.join('%-28s %-10s %s' % (x['id'], x['category'], x['title']) for x in r) or '(none)')
    if a.op == 'inspect':
        m = inspect(a.id)
        return out(a, 'component inspect', {k: v for k, v in m.items() if k != '_path'},
                   [(p.split(':')[0], 'warn', p) for p in m['problems']], summary=json.dumps({k: v for k, v in m.items() if k not in ('_path',)}, indent=1))
    if a.op == 'register':
        d = register(a.manifest)
        return out(a, 'component register', dict(file=d), summary='registered %s' % d)
