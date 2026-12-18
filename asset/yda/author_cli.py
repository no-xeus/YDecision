"""Production authoring commands of yd-asset (PA1-PA8). One entry point with the existing asset commands: these only add
the authoring layer, and every asset still comes out of yda.build.

Every command prints one JSON object with --json (schema ydauthor/1: {"schema", "command", "ok", "result", "diagnostics":
[{"code", "level", "message"}]}) and a short summary without it. Units are metres, degrees and bytes unless a field says
otherwise. Exit status: 0 ok, 1 checks failed, 2 bad input, 3 an external service or Blender failed.

  yd-asset capabilities                     every authoring operation, its arguments and its schema versions
  yd-asset workspace create|inspect|build|capture|analyse|figure|review|list
  yd-asset material search|acquire|inspect|verify|fetch|list|cache
  yd-asset reference add|annotate|calibrate|compare|list
  yd-asset component search|inspect|list|register
"""
import json, os, sys

SCHEMAS = {'workspace': 'ydws/1', 'material': 'ydmat/1', 'reference': 'ydref/1', 'component': 'ydcomp/1', 'capture': 'ydcapture/1',
           'export': 'ydexport/1', 'output': 'ydauthor/1'}
REPO_ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
COMMANDS = ('capabilities', 'workspace', 'material', 'reference', 'component')


def register(sub):
    sub.add_parser('capabilities', help='authoring operations, arguments and schemas (JSON)').add_argument('--json', action='store_true')

    w = sub.add_parser('workspace', help='authoring workspaces: create, inspect, build, capture, analyse, figure, review')
    ws = w.add_subparsers(dest='op', required=True)
    c = ws.add_parser('create'); c.add_argument('id'); c.add_argument('--kind', required=True); c.add_argument('--title', default='')
    for name in ('inspect', 'list'):
        x = ws.add_parser(name); x.add_argument('id', nargs='?' if name == 'list' else None)
    b = ws.add_parser('build', help='Blender rebuild and export, then each changed piece compiled to .yda')
    b.add_argument('id'); b.add_argument('--piece', action='append'); b.add_argument('--texture-max', type=int); b.add_argument('--no-blender-bake', action='store_true')
    cp = ws.add_parser('capture', help='inspection renders in the standard studio')
    cp.add_argument('id'); cp.add_argument('--views', default='front,left,top,three_quarter'); cp.add_argument('--modes', default='clay')
    cp.add_argument('--size', type=int, default=768); cp.add_argument('--piece', action='append'); cp.add_argument('--focus', help='X,Y,Z@SPAN in ship metres')
    cp.add_argument('--out'); cp.add_argument('--prefix', default=''); cp.add_argument('--figure', help='seated:X,Y,Z (eye) or standing:X,Y,Z (feet)')
    an = ws.add_parser('analyse', help='dimensions, boundaries, sections, thickness, curvature, shading breaks, intersections')
    an.add_argument('id'); an.add_argument('objects', nargs='+'); an.add_argument('--sections', help='AXIS:S1,S2,... (Blender axis, metres)')
    an.add_argument('--thickness', action='store_true'); an.add_argument('--curvature', action='store_true'); an.add_argument('--shading', action='store_true')
    an.add_argument('--intersections', action='store_true'); an.add_argument('--loops', action='store_true')
    fg = ws.add_parser('figure', help='the shared player body, posed seated or standing: measurements and reach')
    fg.add_argument('id'); fg.add_argument('--seated', help='eye X,Y,Z ship metres'); fg.add_argument('--standing', help='feet X,Y,Z')
    fg.add_argument('--reach', help='JSON {name: [x, y, z]} of ship points, or @file.json')
    fg.add_argument('--reach-foot', help='JSON {name: [x, y, z]} of pedal points, or @file.json')
    en = ws.add_parser('engine', help='Vulkan pictures of the built pieces (yd --asset-assembly with aimed shots)')
    en.add_argument('id'); en.add_argument('--shot', action='append', default=[], help='NAME:EX,EY,EZ:AX,AY,AZ in the workspace frame')
    en.add_argument('--lift', type=float, default=0.0, help='metres to raise the pieces above the ground'); en.add_argument('--size')
    rv = ws.add_parser('review', help='record a review decision (visual states need a person or an inspecting agent)')
    rv.add_argument('id'); rv.add_argument('piece'); rv.add_argument('--gate'); rv.add_argument('--state'); rv.add_argument('--by', default='agent')
    rv.add_argument('--notes', default=''); rv.add_argument('--evidence', action='append', default=[])

    m = sub.add_parser('material', help='external PBR materials: search, acquire, inspect, verify, fetch, list, cache')
    ms = m.add_subparsers(dest='op', required=True)
    s = ms.add_parser('search'); s.add_argument('query'); s.add_argument('--provider'); s.add_argument('--category'); s.add_argument('--limit', type=int, default=8)
    a = ms.add_parser('acquire'); a.add_argument('provider'); a.add_argument('id'); a.add_argument('--resolution'); a.add_argument('--purpose', default='')
    a.add_argument('--coverage', help='metres one tile covers, W[,H], when the provider does not say'); a.add_argument('--out')
    for name in ('inspect', 'verify', 'fetch'):
        x = ms.add_parser(name); x.add_argument('id', nargs='+')
    pv = ms.add_parser('preview', help='thumbnails of PROVIDER:ID candidates in one contact sheet, before acquiring')
    pv.add_argument('candidates', nargs='+', help='PROVIDER:ID'); pv.add_argument('-o', '--out', required=True)
    ms.add_parser('list'); ms.add_parser('cache')
    cr = ms.add_parser('credits', help='creators of the external materials, by asset (built files and recipes); unknown sources listed')
    cr.add_argument('--asset', help='only assets whose id contains this'); cr.add_argument('--out', help='write the review sheet (Markdown)')

    r = sub.add_parser('reference', help='reference pictures: add, annotate, calibrate, compare, list')
    rs = r.add_subparsers(dest='op', required=True)
    ra = rs.add_parser('add'); ra.add_argument('workspace'); ra.add_argument('id'); ra.add_argument('file')
    ra.add_argument('--kind', required=True); ra.add_argument('--view', required=True); ra.add_argument('--confidence', default='provisional')
    ra.add_argument('--notes', default=''); ra.add_argument('--crop', help='x0,y0,x1,y1 pixels of the region of the sheet this view occupies')
    rn = rs.add_parser('annotate'); rn.add_argument('workspace'); rn.add_argument('id'); rn.add_argument('--landmark', action='append', default=[],
                                                                                               help='ID@PX,PY[@kind][@confidence]')
    rn.add_argument('--region', action='append', default=[], help='ID@X0,Y0,X1,Y1'); rn.add_argument('--discrepancy', action='append', default=[])
    rc = rs.add_parser('calibrate'); rc.add_argument('workspace'); rc.add_argument('id'); rc.add_argument('--anchor', action='append', default=[],
                                                                                                help='LANDMARK=X,Y,Z ship metres (two or more)')
    rm = rs.add_parser('compare'); rm.add_argument('workspace'); rm.add_argument('id'); rm.add_argument('--capture', help='capture.json from workspace capture')
    rm.add_argument('--landmarks', help='export.json (default: the last build)'); rm.add_argument('--out')
    rl = rs.add_parser('list'); rl.add_argument('workspace')

    k = sub.add_parser('component', help='reusable components: search, inspect, list, register')
    ks = k.add_subparsers(dest='op', required=True)
    q = ks.add_parser('search'); q.add_argument('query', nargs='?', default=''); q.add_argument('--category'); q.add_argument('--max-size', help='metres, the largest dimension')
    q.add_argument('--min-size'); q.add_argument('--interface', help='a socket or interaction kind it must offer'); q.add_argument('--limit', type=int, default=8)
    ki = ks.add_parser('inspect'); ki.add_argument('id')
    ks.add_parser('list')
    kr = ks.add_parser('register'); kr.add_argument('manifest')
    for grp in (ws, ms, rs, ks):
        for sp in grp.choices.values(): sp.add_argument('--json', action='store_true')


def _out(a, command, result, diagnostics=(), ok=True, summary=None):
    d = [x if isinstance(x, dict) else dict(code=x[0], level=x[1], message=x[2]) for x in diagnostics]
    ok = ok and not any(x['level'] == 'error' for x in d)
    if getattr(a, 'json', False):
        print(json.dumps(dict(schema=SCHEMAS['output'], command=command, ok=ok, result=result, diagnostics=d), indent=1, default=str))
    else:
        print(summary if summary is not None else json.dumps(result, indent=1, default=str))
        for x in d: print('  %-5s %-22s %s' % (x['level'], x['code'], x['message']))
    return 0 if ok else 1


def _xyz(s): return [float(v) for v in s.split(',')]


def _progress(a, default):
    """With YD_PROGRESS set (the MCP server sets it), log lines go to stderr even with --json: stdout keeps the one
    JSON result and the server turns each line into a progress notification."""
    if os.environ.get('YD_PROGRESS'): return lambda *x: print(*x, file=sys.stderr, flush=True)
    return default


def capabilities():
    return dict(schemas=SCHEMAS, units='metres, degrees, bytes; ship axes x right, y up, z back (-z forward)',
                exit_status={'0': 'ok', '1': 'checks failed', '2': 'bad input', '3': 'external service or Blender failed'},
                operations={
                    'workspace create ID --kind KIND': 'new workspace under asset/workspaces/ (kinds: see yda.workspace.KINDS)',
                    'workspace inspect ID': 'scripts, pieces, materials, scale constraints, references, review states, last build',
                    'workspace build ID [--piece P]': 'headless Blender rebuild + export; changed pieces compiled to .yda (incremental)',
                    'workspace capture ID [--views] [--modes] [--focus X,Y,Z@SPAN] [--figure seated:X,Y,Z]': 'studio renders, contact sheet, capture.json with cameras',
                    'workspace analyse ID OBJ... [--sections y:S,..] [--thickness] [--curvature] [--shading] [--intersections]': 'surface analysis numbers',
                    'workspace engine ID --shot NAME:EYE:AT [--lift M]': 'Vulkan pictures of the built pieces in the game renderer',
                    'workspace figure ID --seated X,Y,Z [--reach JSON]': 'the shared player body posed; eye, joints, reach to points',
                    'workspace review ID PIECE [--gate A-G] [--state S] [--by agent|creator]': 'review record; production_approved needs --by creator',
                    'material search QUERY [--provider polyhaven|ambientcg]': 'candidates with previews, maps, coverage, licence; nothing downloaded',
                    'material preview PROVIDER:ID ... -o SHEET.png': 'thumbnails of candidates side by side, before acquiring',
                    'material acquire PROVIDER ID [--resolution] [--coverage W,H]': 'download (or reuse), hash, manifest under asset/library/materials',
                    'material inspect|verify|fetch ID': 'provenance and channels | distribution readiness | bring bytes back by hash',
                    'material credits [--asset A] [--out SHEET.md]': 'creators of the external materials, by asset; unknown sources are errors',
                    'material list | cache': 'acquired materials | store usage',
                    'reference add WS ID FILE --kind K --view V': 'register a local reference picture (hash recorded, picture not copied)',
                    'reference annotate WS ID --landmark ID@PX,PY': 'landmarks, regions and discrepancies on a reference',
                    'reference calibrate WS ID --anchor LM=X,Y,Z ...': 'fit pixels to ship metres from anchor landmarks (orthographic views)',
                    'reference compare WS ID': 'landmark errors in metres and region silhouette IoU against a workspace capture',
                    'component search [QUERY] [--category] [--max-size] [--interface]': 'catalogue search by metadata',
                    'component inspect ID | list | register MANIFEST': 'component facts | all | add one',
                    'mcp': 'authoring MCP server on stdio (optional; tools = these commands with --json; Documentation/AuthoringMCP.md)',
                    'bakecheck FILE.yda --high HIGH.obj|.glb': 'the compiled normal map against its high-poly source: angle error, inverted, missed, bleeding (exit 1 if over 5% inverted)',
                    'uv FILE.yda [-o LAYOUT.png]': 'texel density and stretch per material, charts, padding and clean mips, tangent frame errors; layout picture',
                    'build, validate, views, compare, inspect, assemble, family, ops, hull, info, preview': 'the existing asset commands (unchanged)'},
                blender_mcp=dict(optional=True, note='live Blender through MCP uses the same ydb modules; see Documentation/BlenderIntegration.md'))


def run(a):
    try:
        if a.cmd == 'capabilities':
            return _out(a, 'capabilities', capabilities(), summary='\n'.join('%-72s %s' % kv for kv in capabilities()['operations'].items()))
        if a.cmd == 'workspace': return _workspace(a)
        if a.cmd == 'material': return _material(a)
        if a.cmd == 'reference': return _reference(a)
        if a.cmd == 'component': return _component(a)
    except (ValueError, KeyError, FileNotFoundError, json.JSONDecodeError) as e:
        msg = str(e); code = msg.split(':')[0] if msg.split(':')[0].isupper() else 'BAD_INPUT'
        _out(a, a.cmd, None, [(code, 'error', msg)], ok=False); return 2
    except RuntimeError as e:
        msg = str(e); code = msg.split(':')[0] if msg.split(':')[0].replace('_', '').isupper() else 'EXTERNAL'
        _out(a, a.cmd, None, [(code, 'error', msg)], ok=False); return 3
    except Exception as e:   # provider or network failures surface with their codes
        from .library import net
        if isinstance(e, net.NetError):
            _out(a, a.cmd, None, [(e.code, 'error', str(e))], ok=False); return 3
        raise


def _workspace(a):
    from . import workspace as W
    if a.op == 'create':
        ws = W.create(a.id, a.kind, a.title)
        return _out(a, 'workspace create', dict(id=ws['id'], dir=ws['_dir']), summary='created %s' % ws['_dir'])
    if a.op == 'list':
        ids = sorted(d for d in os.listdir(W.ROOT) if os.path.exists(os.path.join(W.ROOT, d, 'workspace.json'))) if os.path.isdir(W.ROOT) else []
        return _out(a, 'workspace list', ids, summary='\n'.join(ids) or '(none)')
    if a.op == 'inspect':
        r = W.inspect(a.id)
        s = ['%s (%s): %s' % (r['id'], r['kind'], r['title']), '  scripts: %s' % ', '.join(r['scripts']),
             '  pieces: %s' % ', '.join('%s [%s]' % (p, r['status'].get(p, {}).get('state', 'unreviewed')) for p in r['pieces']),
             '  references: %s' % ', '.join('%s (%s, %d landmarks%s)' % (x['id'], x['kind'], x['landmarks'], ', calibrated' if x['calibrated'] else '') for x in r['references'])]
        return _out(a, 'workspace inspect', r, summary='\n'.join(s))
    if a.op == 'build':
        r = W.build(a.id, a.piece, a.texture_max, log=_progress(a, None), blender=not a.no_blender_bake)
        diag = []
        for p, x in r['pieces'].items():
            for f in x.get('fails', []): diag.append(('ASSET_' + f, 'error', '%s: check %s failed' % (p, f)))
            for n, why in (x.get('placeholders') or {}).items(): diag.append(('PLACEHOLDER', 'warn', '%s: material %s is a placeholder (%s)' % (p, n, why)))
        s = ['%s: Blender %.1f s, total %.1f s' % (r['workspace'], r['blender_s'], r['seconds'])]
        for p, x in sorted(r['pieces'].items()):
            s.append('  %-14s %-5s %s  %s tris  %s  %.1f s' % (p, x['status'].upper(), 'rebuilt' if x.get('rebuilt') else 'up to date', x.get('triangles'),
                                                         'x'.join('%.3f' % v for v in x.get('size_m', [])), x.get('seconds', 0)))
        return _out(a, 'workspace build', r, diag, summary='\n'.join(s))
    if a.op in ('capture', 'analyse', 'figure'):
        ws = W.load(a.id)
        out = getattr(a, 'out', None) or os.path.join(W.build_dir(ws), 'captures')
        steps = []
        if a.op == 'figure' or getattr(a, 'figure', None):
            spec = a.figure if a.op == 'capture' else ('seated:' + a.seated if a.seated else 'standing:' + (a.standing or '0,0,0'))
            pose, xyz = spec.split(':')
            st = dict(do='figure', pose=pose, material='yd_figure_skin')
            st['eye' if pose == 'seated' else 'feet'] = _xyz(xyz)
            for key in ('reach', 'reach_foot'):
                v = getattr(a, key, None) if a.op == 'figure' else None
                if v: st[key] = json.load(open(v[1:])) if v.startswith('@') else json.loads(v)
            steps.append(st)
        if a.op == 'capture':
            st = dict(do='capture', out=out, views=a.views.split(','), modes=a.modes.split(','), size=a.size, prefix=a.prefix)
            if a.piece: st['pieces'] = a.piece; st['with'] = ['yd_figure'] if a.figure else []
            if a.focus:
                c, sp = a.focus.split('@'); st['focus'] = dict(ship=_xyz(c), span=float(sp))
            steps.append(st)
        if a.op == 'analyse':
            st = dict(do='analyse', objects=a.objects, thickness=a.thickness, curvature=a.curvature, shading=a.shading, loops=a.loops)
            if a.sections:
                ax, ss = a.sections.split(':'); st['sections'] = dict(axis=ax, stations=_xyz(ss))
            if a.intersections: st['intersections'] = a.objects
            steps.append(st)
        rep = W.run(ws, steps)
        res = {s['do']: s for s in rep['steps']}
        if a.op == 'capture':
            c = res['capture']['capture']
            return _out(a, 'workspace capture', c, summary='%d pictures in %s (sheet %s), %d triangles' % (len(c['shots']), out, c.get('sheet'), c['triangles']))
        if a.op == 'figure':
            f = res['figure']
            diag = [('REACH', 'warn', '%s: wrist %.3f m from the %s shoulder, limit %.3f' % (k, v['wrist_distance'], v['side'], f['measure']['reach_limit']))
                    for k, v in (f.get('reach') or {}).items() if not v['reachable']]
            diag += [('REACH_FOOT', 'warn', '%s: %.3f m from the %s hip, leg limit %.3f' % (k, v['distance'], v['side'], v['limit']))
                     for k, v in (f.get('reach_foot') or {}).items() if not v['reachable']]
            return _out(a, 'workspace figure', dict(measure=f['measure'], reach=f.get('reach'), reach_foot=f.get('reach_foot')), diag,
                        summary='eye %s, head top %.3f m, reach limit %.3f m; %d of %d points out of reach' % (f['measure']['eye'], f['measure']['head_top'], f['measure']['reach_limit'], len(diag), len(f.get('reach') or {})))
        return _out(a, 'workspace analyse', res['analyse']['analysis'])
    if a.op == 'engine':
        shots = {}
        for sh in a.shot:
            n, e, t = sh.split(':'); shots[n] = (_xyz(e), _xyz(t))
        r = W.engine(a.id, shots, a.lift, a.size, log=_progress(a, None if a.json else print))
        return _out(a, 'workspace engine', r, summary='\n'.join('%-12s %s' % kv for kv in r.items()))
    if a.op == 'review':
        e = W.review(a.id, a.piece, a.gate, a.state, a.by, a.notes, a.evidence)
        return _out(a, 'workspace review', e, summary='%s %s gate %s -> %s (by %s)' % (a.id, a.piece, a.gate or '-', a.state or '(note)', a.by))


def _material(a):
    from .library import materials as L, store
    if a.op == 'search':
        r = L.search(a.query, a.provider, a.category, a.limit)
        diag = [('PROVIDER_UNAVAILABLE', 'warn', '%s: %s' % kv) for kv in r['errors'].items()]
        s = ['%-6.2f %-9s %-34s %-12s %s%s' % (c['score'], c['provider'], c['id'], 'x'.join('%g' % v for v in c['coverage_m']) + ' m' if c['coverage_m'] else 'scale ?',
                                              c.get('preview') or '', '  [acquired]' if c['cached'] else '') for c in r['results']]
        return _out(a, 'material search', r['results'], diag, ok=bool(r['results']) or not r['errors'], summary='\n'.join(s) or 'no candidates')
    if a.op == 'preview':
        from .library import providers as P
        cands = []
        for c in a.candidates:
            prov, cid = c.split(':', 1)
            cands.append(P.get(prov).info(cid))
        r = L.preview(cands, a.out)
        return _out(a, 'material preview', dict(r, candidates=cands), summary='%s: %s' % (r['sheet'], ', '.join(r['order'])))
    if a.op == 'acquire':
        cov = _xyz(a.coverage) if a.coverage else None
        if cov and len(cov) == 1: cov = cov * 2
        m = L.acquire(a.provider, a.id, a.resolution, a.purpose, a.out, coverage_m=cov, log=_progress(a, lambda *x: None if a.json else print(*x)))
        probs = L.verify(m)
        return _out(a, 'material acquire', L.inspect(m), [(p.split(':')[0], 'warn' if p.startswith('SCALE') else 'error', p) for p in probs],
                    summary='%s -> %s' % (a.id, m['_path']))
    if a.op in ('inspect', 'verify', 'fetch'):
        rows, diag = [], []
        for i in a.id:
            m = L.load(i)
            if a.op == 'fetch': L.fetch(m, log=lambda *x: None)
            rows.append(L.inspect(m))
            for p in rows[-1]['problems']: diag.append((p.split(':')[0], 'warn' if p.startswith('SCALE') else 'error', '%s: %s' % (i, p)))
        return _out(a, 'material ' + a.op, rows if len(rows) > 1 else rows[0], diag,
                    summary='\n'.join('%s: %s, %s, %s, coverage %s (%s), %s' % (r['id'], r['provider'], r['licence'], ','.join(r['channels']), r['coverage_m'],
                                                                             r['coverage_origin'], 'distribution-ready' if r['distribution_ready'] else 'NOT distribution-ready') for r in rows))
    if a.op == 'list':
        rows = []
        for d in L.paths():
            if os.path.isdir(d):
                for f in sorted(os.listdir(d)):
                    if f.endswith('.json'):
                        m = L.load(f[:-5]); rows.append(dict(id=m['id'], title=m['title'], provider=m['provider'], licence=m['licence'], purpose=m.get('purpose'), coverage_m=m.get('coverage_m')))
        return _out(a, 'material list', rows, summary='\n'.join('%-34s %-9s %s' % (r['id'], r['provider'], r['purpose'] or '') for r in rows) or '(none)')
    if a.op == 'credits':
        from .library import credits as C
        r = C.by_asset(REPO_ROOT)
        if a.asset:
            r['assets'] = {k: v for k, v in r['assets'].items() if a.asset in k}
            keep = {u['material'] for v in r['assets'].values() for u in v}
            r['materials'] = {k: v for k, v in r['materials'].items() if k in keep}
            r['unknown'] = [u for u in r['unknown'] if a.asset in u['asset']]
        if a.out:
            with open(a.out, 'w') as f: f.write(C.markdown(r))
            r['sheet'] = a.out
        diag = [('PROVENANCE_UNKNOWN', 'error', '%s: %s names %s, which has no manifest' % (u['asset'], u['material'], u['source'])) for u in r['unknown']]
        lines = []
        for asset, us in r['assets'].items():
            for u in us:
                c = r['materials'][u['material']]
                lines.append('%-36s %-14s %-16s %-10s %s' % (asset, u['used_as'], u['material'], c['publisher'], ', '.join(c['authors']) or '(%s)' % c['author_source']))
        return _out(a, 'material credits', r, diag, ok=not r['unknown'], summary='\n'.join(lines) or '(no external materials in use)')
    if a.op == 'cache':
        u = store.usage()
        return _out(a, 'material cache', u, summary='%s: %d blobs %.1f MiB, %d processed %.1f MiB' % (u['root'], u['blobs']['files'], u['blobs']['bytes'] / 2 ** 20, u['processed']['files'], u['processed']['bytes'] / 2 ** 20))


def _reference(a):
    try: from . import reference as R
    except ImportError: return _out(a, 'reference', None, [('NOT_AVAILABLE', 'error', 'reference tools are not in this build yet')], ok=False)
    return R.cli(a, _out)


def _component(a):
    try: from .library import catalog as C
    except ImportError: return _out(a, 'component', None, [('NOT_AVAILABLE', 'error', 'the component catalogue is not in this build yet')], ok=False)
    return C.cli(a, _out)
