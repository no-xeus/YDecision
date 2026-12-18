"""yda.workspace: persistent, editable authoring workspaces (Production Authoring SDK, PA1).

asset/workspaces/<id>/                    committed: editable sources and records
  workspace.json     ydws/1: kind, requirements, scale constraints, references, source scripts, pieces, materials, reviews
  scripts/*.py       ordered modelling steps (ydb), run the same headless and in a live Blender
  references/*.json  annotations of each reference (landmarks, curves, regions, discrepancies); the pictures stay local
  journal.jsonl      interactive operations, with what they changed
  evidence/          accepted pictures (PNG is an LFS type)
build/workspaces/<id>/                    generated, never committed
  export/<piece>.glb, export.json         from Blender (ship axes, metres)
  recipes/<piece>.json                    yd-asset recipes that import those GLBs
  assets/<piece>.yda (+ report, preview)  the native assets, built through the shared stage cache
  captures/...                            inspection renders

Pieces build independently: a piece whose GLB and recipe are unchanged is not rebuilt (yda.build's build key), so editing
one switch rebuilds that switch only. Materials: workspace "materials" maps each Blender material name to a recipe
material ({"spec": preset name or yda.material spec or {"source": library id, ...}}). A material without a mapping is
an error: nothing is silently substituted. Placeholders must say so ({"spec": ..., "placeholder": "why"}), and an asset
using one is never more than technically validated.

Review states (VisualAcceptance.md): unreviewed, work_in_progress, technically_validated, visual_review_required,
visually_accepted, production_approved. Gates A-G. A passing validator moves a piece at most to technically_validated;
the visual states are set by people (`review`), and production_approved only with by="creator".
"""
import datetime, json, os, subprocess, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, '..', '..'))
ROOT = os.path.join(REPO, 'asset', 'workspaces')
AUTHOR = os.path.join(REPO, 'asset', 'blender', 'author.py')
SCHEMA = 'ydws/1'
KINDS = ('spacecraft', 'ground_vehicle', 'architecture', 'equipment', 'cybernetic', 'furniture', 'machinery', 'vegetation', 'rock',
         'interior', 'modular', 'prop')
STATES = ('unreviewed', 'work_in_progress', 'technically_validated', 'visual_review_required', 'visually_accepted', 'production_approved')
GATES = {'A': 'scale', 'B': 'primary form', 'C': 'secondary geometry', 'D': 'close-up geometry', 'E': 'materials',
         'F': 'native integration', 'G': 'functional integration'}
REF_KINDS = ('orthographic', 'perspective', 'photo', 'concept', 'unknown')
CONFIDENCE = ('confirmed', 'inferred', 'provisional')


def path(id_or_path):
    if os.path.isdir(id_or_path) and os.path.exists(os.path.join(id_or_path, 'workspace.json')): return os.path.abspath(id_or_path)
    p = os.path.join(ROOT, id_or_path)
    if not os.path.exists(os.path.join(p, 'workspace.json')): raise ValueError('no workspace %r (looked in %s)' % (id_or_path, ROOT))
    return p


def load(id_or_path):
    p = path(id_or_path)
    with open(os.path.join(p, 'workspace.json')) as f: ws = json.load(f)
    if ws.get('schema') != SCHEMA: raise ValueError('%s: schema %r, expected %s' % (p, ws.get('schema'), SCHEMA))
    ws['_dir'] = p
    return ws


def save(ws):
    d = ws['_dir']
    with open(os.path.join(d, 'workspace.json'), 'w') as f:
        json.dump({k: v for k, v in ws.items() if not k.startswith('_')}, f, indent=1); f.write('\n')


def build_dir(ws): return os.path.join(os.environ.get('YD_WORKSPACE_BUILD') or os.path.join(REPO, 'build', 'workspaces'), ws['id'])


def create(id, kind, title='', description='', root=None):
    from .spec import ID
    if not ID.match(id): raise ValueError('workspace id %r: lowercase snake_case, 3-48 characters' % id)
    if kind not in KINDS: raise ValueError('kind %r: one of %s' % (kind, ', '.join(KINDS)))
    d = os.path.join(root or ROOT, id)
    if os.path.exists(d): raise ValueError('workspace %s already exists' % d)
    for sub in ('scripts', 'references', 'evidence'): os.makedirs(os.path.join(d, sub))
    with open(os.path.join(d, 'scripts', '010_start.py'), 'w') as f:
        f.write("# First modelling step. Names: bpy, bmesh, np, ydb, ws, piece, material, landmark, socket, ship.\n"
                "# Make collections piece.<id> (piece('body')) and give every object a material named in workspace.json.\n")
    ws = dict(schema=SCHEMA, id=id, kind=kind, title=title, description=description, created=datetime.date.today().isoformat(),
              requirements=[], scale=[], references=[], source=dict(scripts=['scripts/010_start.py']), pieces={}, materials={},
              export=dict(texture_max=1024), reviews=[], _dir=d)
    save(ws)
    return ws


def _blender():
    from . import blender
    b = blender.find()
    if b is None: raise RuntimeError('this needs Blender (set YD_BLENDER or put blender on the PATH)')
    return b


def run(ws, steps, report=None, timeout=1800):
    """Headless Blender: rebuild the workspace scene from its sources, then the steps (ydb). -> report dict."""
    b = _blender()
    with tempfile.TemporaryDirectory(prefix='ydws-') as t:
        rp = report or os.path.join(t, 'report.json')
        job = os.path.join(t, 'job.json')
        with open(job, 'w') as f: json.dump(dict(workspace=ws['_dir'], report=rp, steps=steps), f)
        r = subprocess.run([b.exe, '-b', '--factory-startup', '--python-exit-code', '1', '-P', AUTHOR, '--', job],
                           capture_output=True, text=True, timeout=timeout)
        if not os.path.exists(rp):
            raise RuntimeError('Blender did not report:\n' + (r.stdout + r.stderr)[-3000:])
        with open(rp) as f: rep = json.load(f)
    if not rep.get('ok'):
        e = rep.get('error', {})
        raise RuntimeError('WORKSPACE_SCRIPT: %s: %s\n%s' % (e.get('type'), e.get('message'), e.get('trace', '')[-1500:]))
    return rep


def _material(ws, name, piece):
    m = ws.get('materials', {}).get(name)
    if m is None:
        raise ValueError('MATERIAL_UNMAPPED: piece %s uses Blender material %r, which workspace.json "materials" does not map; '
                         'map it to a preset, a yda.material spec or a library source' % (piece, name))
    return m['spec'], m.get('placeholder')


def recipe_for(ws, pid, info, export_dir):
    p = ws.get('pieces', {}).get(pid, {})
    mats, holders = {}, {}
    for name in info['materials']:
        spec, ph = _material(ws, name, pid)
        mats[name] = spec
        if ph: holders[name] = ph
    if not mats: raise ValueError('MATERIAL_UNMAPPED: piece %s has no materials; give its objects materials' % pid)
    rid = p.get('asset_id') or ('%s_%s' % (ws['id'], pid))[:48]
    r = {'id': rid, 'class': p.get('class', 'prop'), 'description': p.get('description', '%s: %s' % (ws.get('title', ws['id']), pid)),
         'provenance': dict(source='workspace %s' % ws['id'], author='yd-asset workspace', licence=p.get('licence', 'project'),
                            workspace=ws['id'], piece=pid, placeholders=holders),
         'materials': mats,
         'parts': [{'name': pid, 'shape': 'import', 'file': os.path.join(export_dir, info['files']['low']['file']),
                    'materials': {n: n for n in mats}, 'smooth': p.get('smooth', 40),
                    'uv': p.get('uv', 'cluster')}],     # Blender's UV layers are kept only when the piece says they are authored ("uv": "keep")
         'pivot': p.get('pivot', 'origin'), 'texture': dict(p.get('texture', {})),
         'collision': p.get('collision', {'mode': 'hull'})}
    for k in ('lod', 'bake', 'sockets', 'surface'):
        if k in p: r[k] = p[k]
    if 'high' in info['files']:
        r.setdefault('bake', {})['source'] = {'file': os.path.join(export_dir, info['files']['high']['file'])}
    return r


def build(id_or_path, pieces=None, texture_max=None, log=print, blender=True):
    """Blender rebuild + export, then each piece compiled to .yda. -> dict with per-piece status and timings."""
    from . import build as B, blender as BL
    ws = load(id_or_path)
    out = build_dir(ws)
    exp = os.path.join(out, 'export'); rec = os.path.join(out, 'recipes'); ast = os.path.join(out, 'assets')
    for d in (exp, rec, ast): os.makedirs(d, exist_ok=True)
    t0 = time.time()
    rep = run(ws, [dict(do='export', out=exp, pieces=pieces)])
    export = rep['steps'][0]['export']
    res = dict(workspace=ws['id'], blender_s=rep['seconds'], pieces={}, landmarks=export['landmarks'], sockets=export['sockets'])
    bl = BL.find() if blender else None
    tm = texture_max or ws.get('export', {}).get('texture_max')
    for pid, info in sorted(export['pieces'].items()):
        t = time.time()
        if 'low' not in info['files']:
            res['pieces'][pid] = dict(status='empty', note='no mesh objects in piece.%s' % pid); continue
        r = recipe_for(ws, pid, info, exp)
        rp = os.path.join(rec, pid + '.json')
        with open(rp, 'w') as f: json.dump(r, f, indent=1, sort_keys=True)
        r['base_dir'] = rec
        b = B.build(r, ast, texture_max=tm, preview=True, blender=bl, log=lambda *a: log(*a) if log else None)
        fails = [c['code'] for c in b['checks'] if c['status'] == 'fail']
        warns = [c['code'] for c in b['checks'] if c['status'] == 'warn']
        res['pieces'][pid] = dict(asset=r['id'], file=b.get('file'), status=b['status'], fails=fails, warns=warns, lods=b.get('lods'),
                                  rebuilt=b.get('cache') != 'up to date', glb_changed=info['files']['low']['changed'],
                                  placeholders=r['provenance']['placeholders'], size_m=info['size'], triangles=info['triangles'],
                                  binds=info['binds'], seconds=round(time.time() - t, 2))
        _auto_state(ws, pid, 'pass' if b['status'] != 'fail' else 'fail', bool(r['provenance']['placeholders']))
    save(ws)
    res['seconds'] = round(time.time() - t0, 2)
    with open(os.path.join(out, 'build.json'), 'w') as f: json.dump(res, f, indent=1)
    return res


def _auto_state(ws, pid, result, placeholder):
    """Tools move a piece only between unreviewed / work_in_progress / technically_validated, never into visual states."""
    st = ws.setdefault('status', {}).setdefault(pid, dict(state='unreviewed', gates={}))
    if st['state'] in ('visual_review_required', 'visually_accepted', 'production_approved'):
        if result == 'fail':
            st['state'] = 'work_in_progress'; st.setdefault('notes', []).append('%s: native build failed after visual review; review again' % _now())
        return
    st['state'] = 'technically_validated' if result == 'pass' else 'work_in_progress'
    st['placeholder_materials'] = placeholder


def _now(): return datetime.datetime.now().isoformat(timespec='seconds')


def review(id_or_path, piece, gate=None, state=None, by='agent', notes='', evidence=()):
    ws = load(id_or_path)
    if state and state not in STATES: raise ValueError('state %r: one of %s' % (state, ', '.join(STATES)))
    if gate and gate not in GATES: raise ValueError('gate %r: one of %s' % (gate, ', '.join('%s (%s)' % kv for kv in GATES.items())))
    if state == 'production_approved' and by != 'creator':
        raise ValueError('REVIEW_AUTHORITY: production approval is a creator decision (by="creator")')
    if state == 'visually_accepted' and by == 'tool':
        raise ValueError('REVIEW_AUTHORITY: a tool cannot accept visually; a person or an agent that inspected the images can')
    st = ws.setdefault('status', {}).setdefault(piece, dict(state='unreviewed', gates={}))
    if state in ('visually_accepted', 'production_approved') and st.get('placeholder_materials'):
        raise ValueError('PLACEHOLDER: piece %s still uses placeholder materials' % piece)
    entry = dict(time=_now(), piece=piece, gate=gate, state=state, by=by, notes=notes, evidence=list(evidence))
    ws.setdefault('reviews', []).append(entry)
    if gate: st['gates'][gate] = dict(state=state or st['gates'].get(gate, {}).get('state', 'unreviewed'), by=by, time=entry['time'], notes=notes)
    if state and not gate: st['state'] = state
    elif state and gate and state in ('visual_review_required', 'work_in_progress'): st['state'] = state
    save(ws)
    return entry


def engine(id_or_path, shots, lift=0.0, size=None, exe=None, log=print, layout=None, name='engine', render=True):
    """Vulkan pictures of the built pieces together, in their own frame (ship axes, lifted `lift` metres so a hull's belly
    clears the ground): an assembly of the workspace's recipes, `yd --asset-assembly` with aimed shots
    ({name: (eye, at)} in that frame). `layout` ({"components": {name: piece id or recipe path from the repo},
    "instances": [assembly instances, attach included]}) places them with other components instead: a door in a wall.
    Needs a built workspace and build/yd. -> {name: picture}"""
    ws = load(id_or_path); out = build_dir(ws)
    with open(os.path.join(out, 'build.json')) as f: last = json.load(f)
    comps, inst = {}, []
    built = {pid for pid, info in last['pieces'].items() if info.get('status') not in (None, 'empty', 'fail')}
    if layout is None:
        for pid in sorted(built):
            comps[pid] = os.path.join(out, 'recipes', pid + '.json')
            inst.append({'name': pid, 'component': pid, 'at': [0, lift, 0]})
    else:
        for cname, src in layout['components'].items():
            if src in ws['pieces'] and src not in built: raise RuntimeError('ENGINE: piece %s is not built' % src)
            comps[cname] = os.path.join(out, 'recipes', src + '.json') if src in ws['pieces'] else os.path.join(REPO, src)
        for i in layout['instances']:
            i = dict(i)
            if 'at' in i: i['at'] = [i['at'][0], i['at'][1] + lift, i['at'][2]]
            inst.append(i)
    asm = {'id': ws['id'] + '_' + name, 'kind': 'assembly', 'description': 'workspace %s pieces for engine inspection' % ws['id'],
           'components': comps, 'instances': inst}
    eng = os.path.join(out, name); os.makedirs(eng, exist_ok=True)
    ap = os.path.join(eng, 'assembly.json')
    with open(ap, 'w') as f: json.dump(asm, f, indent=1)
    import subprocess, sys
    tm = ws.get('export', {}).get('texture_max', 1024)
    a = subprocess.run([sys.executable, '-B', os.path.join(REPO, 'asset', 'yd-asset'), 'assemble', ap, '-o', eng, '--texture-max', str(tm)],
                       capture_output=True, text=True)
    if a.returncode: raise RuntimeError('ASSEMBLE: %s\n%s' % (ap, (a.stdout + a.stderr)[-2000:]))
    if not render: return dict(assembly=ap, report=(a.stdout.strip().splitlines() or [''])[-1])
    yds = os.path.join(eng, asm['id'] + '.yds')
    args = [exe or os.path.join(REPO, 'build', 'yd'), '--assets', eng, '--asset-assembly', yds, os.path.join(eng, 'pictures')]
    if size: args[1:1] = ['--size', size]
    f = lambda p: ','.join('%g' % v for v in (p[0], p[1] + lift, p[2]))      # workspace frame -> assembly frame
    for name, (eye, at) in shots.items(): args += ['--assembly-shot', '%s:%s:%s' % (name, f(eye), f(at))]
    r = subprocess.run(args, capture_output=True, text=True)
    if r.returncode: raise RuntimeError('ENGINE: yd failed:\n' + (r.stdout + r.stderr)[-2000:])
    if log: log((r.stdout.strip().splitlines() or [''])[-1])
    return {n: os.path.join(eng, 'pictures', 'assembly_%s.png' % n) for n in list(shots) + ['overview', 'eye']}


def inspect(id_or_path):
    ws = load(id_or_path)
    out = build_dir(ws)
    last = None
    if os.path.exists(os.path.join(out, 'build.json')):
        with open(os.path.join(out, 'build.json')) as f: last = json.load(f)
    refs = []
    for r in ws.get('references', []):
        a = os.path.join(ws['_dir'], r.get('annotations', 'references/%s.json' % r['id']))
        n = 0
        if os.path.exists(a):
            with open(a) as f: n = len(json.load(f).get('landmarks', []))
        local = r.get('file') and os.path.exists(os.path.join(REPO, r['file']) if not os.path.isabs(r['file']) else r['file'])
        refs.append(dict(id=r['id'], kind=r.get('kind'), view=r.get('view'), confidence=r.get('confidence'), landmarks=n,
                         calibrated=bool(r.get('calibration')), available_here=bool(local)))
    return dict(id=ws['id'], kind=ws['kind'], title=ws.get('title'), scripts=ws.get('source', {}).get('scripts', []),
                pieces=sorted(set(ws.get('pieces', {})) | set((last or {}).get('pieces', {}))), materials=ws.get('materials', {}),
                scale=ws.get('scale', []), references=refs, status=ws.get('status', {}), reviews=len(ws.get('reviews', [])),
                last_build=last, build_dir=out)
