"""yd-asset command line. Output is short and stable so a person or a language model can act on it.

  yd-asset build RECIPE.json [-o DIR] [--texture-max N] [--png] [--no-preview] [--no-blender] [--json]
  yd-asset validate FILE.yda [--json]       re-run the checks on a built asset
  yd-asset info FILE.yda [--json]           header, chunks, groups, LODs and metadata
  yd-asset preview FILE.yda [-o OUT.png]    contact sheet
  yd-asset ops [--json]                     shapes, operations, material layers, presets, classes and their parameters
  yd-asset hull RECIPE.json [--hull NAME] [--rings OUT.json]   layered hull facts; interior rings for yd-craft
  yd-asset mcp                       authoring MCP server on stdio (optional)
  yd-asset bakecheck FILE.yda --high HIGH.obj   the compiled normal map against its high-poly source
  yd-asset uv FILE.yda [-o LAYOUT.png] [--json]   UV facts per material and a layout picture
  yd-asset capabilities | workspace | material | reference | component   production authoring (yda.author_cli)
Exit status: 0 pass or warn, 1 fail, 2 bad input.
"""
import argparse, inspect, json, os, sys


def _summary(rep):
    lines = ['%s: %s (%d pass, %d warn, %d fail)' % (rep['asset'], rep['status'].upper(), rep['counts']['pass'], rep['counts']['warn'], rep['counts']['fail'])]
    if 'file' in rep: lines.append('  %s  %.1f MiB  %.1f s' % (rep['file'], rep['bytes'] / 2 ** 20, rep['total_seconds']))
    if isinstance(rep.get('cache'), str): lines.append('  cache: %s' % rep['cache'])
    elif rep.get('cache'): lines.append('  cache: ' + ', '.join('%s %d/%d' % (k, v['hit'], v['hit'] + v['miss']) for k, v in sorted(rep['cache'].items())))
    lines.append('  LOD faces %s, texture %d px, density median %.0f px/m (target %d)' % (rep['lods'], rep['texture'], rep['density']['median'], rep['density']['target']))
    for c in rep['checks']:
        if c['status'] != 'pass':
            lines.append('  %-4s %-14s %s (value %s, limit %s)' % (c['status'], c['code'], c.get('msg', ''), c.get('value'), c.get('limit')))
    return '\n'.join(lines)


def _ops():
    from . import build, material, spec
    def sig(f):
        out = {}
        for n, p in inspect.signature(f).parameters.items():
            if n == 'm': continue
            out[n] = None if p.default is inspect.Parameter.empty else p.default
        return out
    return dict(
        shapes={k: sig(f) for k, f in build.SHAPES.items()},
        ops={k: sig(f) for k, f in build.OPS.items()},
        uv=['auto', 'box', 'cluster', 'cylinder', 'planar'],
        layers=list(material.LAYERS), presets={k: v for k, v in material.PRESETS.items()},
        classes=spec.CLASSES, part_keys=sorted(spec.RESERVED),
        collision=['parts', 'box', 'proxies', 'hull', 'decompose', 'mesh', 'none'])


def main(argv=None):
    ap = argparse.ArgumentParser(prog='yd-asset', description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest='cmd', required=True)
    b = sub.add_parser('build'); b.add_argument('recipe'); b.add_argument('-o', '--out', default='build/assets')
    b.add_argument('--texture-max', type=int); b.add_argument('--png', action='store_true')
    b.add_argument('--no-preview', action='store_true'); b.add_argument('--no-blender', action='store_true')
    b.add_argument('--json', action='store_true'); b.add_argument('-q', '--quiet', action='store_true')
    b.add_argument('--no-cache', action='store_true', help='compute every stage; store nothing')
    b.add_argument('--force', action='store_true', help='rebuild even if the file is up to date (stages still come from the cache)')
    for name in ('validate', 'info'):
        s = sub.add_parser(name); s.add_argument('file', nargs='+'); s.add_argument('--json', action='store_true')
    p = sub.add_parser('preview'); p.add_argument('file'); p.add_argument('-o', '--out')
    o = sub.add_parser('ops'); o.add_argument('--json', action='store_true')
    c = sub.add_parser('compare', help='the CPU preview against `yd --asset-bench DIR` pictures')
    c.add_argument('bench'); c.add_argument('--assets', default='build/assets'); c.add_argument('--json', action='store_true')
    ins = sub.add_parser('inspect', help="checks of the game's pictures in a folder: blank, exposure, clipping, magenta, holes")
    ins.add_argument('folder'); ins.add_argument('--reference', help='a folder of earlier pictures of the same names, to measure change against')
    ins.add_argument('--json', action='store_true')
    asm = sub.add_parser('assemble', help='an assembly recipe: its components built, its manifest (.yds) written')
    asm.add_argument('recipe'); asm.add_argument('-o', '--out', default='build/assets'); asm.add_argument('--texture-max', type=int)
    asm.add_argument('--no-blender', action='store_true'); asm.add_argument('--json', action='store_true'); asm.add_argument('-q', '--quiet', action='store_true')
    f = sub.add_parser('family', help='many distinct variants of a recipe, for benchmarks')
    f.add_argument('recipe', nargs='+'); f.add_argument('-n', type=int, default=64, help='variants of each recipe')
    f.add_argument('-o', '--out', default='build/assets/family'); f.add_argument('--texture-max', type=int, default=512)
    f.add_argument('--jobs', type=int); f.add_argument('--reshape', type=int, default=4, help='every k-th variant changes shape too')
    f.add_argument('--seed', type=int, default=0); f.add_argument('--blender', action='store_true')
    h = sub.add_parser('hull', help='facts of a layered hull (yda.hull): size, layers, cutouts, closure; interior rings for yd-craft')
    h.add_argument('recipe', help='a recipe with "hulls", or a bare hull spec'); h.add_argument('--hull', help='which of the recipe\'s hulls')
    h.add_argument('--rings', help='write the interior rings (JSON, ydhull/1) for the ship definition\'s "hull" key')
    h.add_argument('--every', type=float, help='one ring per this many metres instead of every grid row')
    vw = sub.add_parser('views', help='orthographic and three-quarter inspection sheet of built files placed together')
    vw.add_argument('file', nargs='+', help='FILE.yda[@x,y,z[@rx,ry,rz]]'); vw.add_argument('-o', '--out', required=True)
    vw.add_argument('--size', type=int, default=512); vw.add_argument('--views', help='comma list of: ' + 'front,rear,top,bottom,left,right,front34,rear34,under34,under_rear34')
    vw.add_argument('--flat', action='store_true', help='untextured grey'); vw.add_argument('--json', action='store_true')
    vw.add_argument('--reference', action='append', default=[], help='VIEW=PNG drawn under that view')
    vw.add_argument('--reference-span', type=float, help='metres across the reference picture (default: the sheet span)')
    vw.add_argument('--focus', help='X,Y,Z@SPAN: frame SPAN metres round that point (close-ups)')
    uvp = sub.add_parser('uv', help='UV facts per material (density, stretch, charts, padding, tangent frames) and a layout picture')
    uvp.add_argument('file'); uvp.add_argument('-o', '--out', help='layout picture (PNG)'); uvp.add_argument('--json', action='store_true')
    sub.add_parser('mcp', help='YDecision authoring MCP server on stdio (optional; Documentation/AuthoringMCP.md)')
    bk = sub.add_parser('bakecheck', help="the compiled normal map against the high-poly it was baked from (inverted, missed, bleeding)")
    bk.add_argument('file'); bk.add_argument('--high', required=True, help='high-poly OBJ or GLB, in the asset frame')
    bk.add_argument('--samples', type=int, default=4000); bk.add_argument('--json', action='store_true')
    from . import author_cli
    author_cli.register(sub)
    a = ap.parse_args(argv)
    if a.cmd in author_cli.COMMANDS: return author_cli.run(a)
    try:
        if a.cmd == 'mcp':
            from . import mcp_server
            return mcp_server.serve()
        if a.cmd == 'bakecheck':
            import numpy as np
            from . import bakecheck, importers
            sc = importers.load(a.high)
            Ps, Ts, o = [], [], 0
            for part in sc.parts: Ps.append(part.P); Ts.append(np.asarray(part.T) + o); o += len(part.P)
            r = bakecheck.check(a.file, np.vstack(Ps), np.vstack(Ts), a.samples)
            print(json.dumps(r) if a.json else '%s: %d samples, hit %.0f%%, angle median %.1f p95 %.1f deg; detail %d: agree %.0f%%, inverted %.0f%%, missed %.0f%%; flat drawn leaning %.1f%% (chart borders %.1f%%, inside %.1f%%); mirrored frames %.0f%%'
                  % (a.file, r['samples'], 100 * r['hit'], r['angle_deg'][0], r['angle_deg'][1], r['detail'], 100 * r['agree'], 100 * r['inverted'], 100 * r['missed'], 100 * r['false_tilt'],
                     100 * r['false_tilt_border'], 100 * r['false_tilt_inner'], 100 * r['mirrored']))
            return 1 if r['inverted'] > 0.05 else 0
        if a.cmd == 'uv':
            from . import uvreport
            r = uvreport.report(a.file, a.out)
            print(json.dumps(r) if a.json else uvreport.summary(r))
            return 0
        if a.cmd == 'views':
            from . import views
            items = [views.parse_item(f) for f in a.file]
            ref = dict(r.split('=', 1) for r in a.reference)
            focus = None
            if a.focus:
                c, sp = a.focus.split('@')
                focus = ([float(v) for v in c.split(',')], float(sp))
            r = views.sheet(items, a.out, a.size, a.views.split(',') if a.views else None, a.flat, ref, a.reference_span, focus)
            print(json.dumps(r) if a.json else '%s: %s m, %d triangles, %.4f m/px, views %s' % (r['out'], r['size_m'], r['triangles'], r['metres_per_pixel'], ','.join(r['views'])))
            return 0
        if a.cmd == 'hull':
            from . import hull
            r = json.load(open(a.recipe))
            hs = r.get('hulls', {'hull': r} if 'stations' in r else {})
            name = a.hull or (next(iter(hs)) if len(hs) == 1 else None)
            if name not in hs: raise ValueError('choose --hull from: %s' % (', '.join(hs) or 'none in this file'))
            H = hull.Hull(hs[name])
            rep = dict(hull=name, recipe=r.get('id'), **H.report())
            if a.rings:
                json.dump(dict(format='ydhull/1', recipe=r.get('id'), hull=name, axes='ship: x right, y up, z back; metres', bounds=rep['bounds'],
                               theta=H.theta.round(6).tolist(), cutouts=rep['cutouts'], layers=rep['layers'], thickness_m=rep['thickness']['declared'],
                               rings=H.interior_rings(a.every)), open(a.rings, 'w'))
                rep['rings'] = a.rings
            print(json.dumps(rep))
            closed = rep['solid']['open_edges'] == 0 and rep['solid']['nonmanifold_edges'] == 0
            return 0 if closed else 1
        if a.cmd == 'build':
            from . import build, blender
            recipe = json.load(open(a.recipe))
            recipe.setdefault('base_dir', os.path.dirname(os.path.abspath(a.recipe)))   # imports are found beside the recipe
            bl = None if a.no_blender else blender.find()
            log = (lambda *x: None) if a.quiet or a.json else (lambda *x: print(*x, file=sys.stderr))
            from .cache import Off
            rep = build.build(recipe, a.out, a.texture_max, preview=not a.no_preview, pngs=a.png, blender=bl, log=log,
                              cache=Off() if a.no_cache else None, force=a.force)
            print(json.dumps(rep, indent=1) if a.json else _summary(rep))
            return 1 if rep['status'] == 'fail' else 0
        if a.cmd == 'inspect':
            from . import inspect
            rows = inspect.folder(a.folder, a.reference)
            if a.json: print(json.dumps(rows, indent=1))
            else:
                for r in rows:
                    extra = ('  against reference: ssim %.3f, edges %.3f, %.1f %% changed' % (r['against']['ssim'], r['against']['edges'], 100 * r['against']['changed'])) if 'against' in r else ''
                    print('%-34s %s  mean %.0f%s' % (r['file'], r['status'].upper(), r['mean_luminance'], extra))
                    for c in r['checks']:
                        if c['status'] != 'pass': print('  fail %-10s %s' % (c['code'], c.get('msg', '')))
            return 1 if any(r['status'] == 'fail' for r in rows) else 0
        if a.cmd == 'assemble':
            from . import assembly, blender
            r = json.load(open(a.recipe))
            log = (lambda *x: None) if a.quiet or a.json else (lambda *x: print(*x, file=sys.stderr))
            rep = assembly.build(r, a.out, os.path.dirname(os.path.abspath(a.recipe)), log=log, texture_max=a.texture_max,
                                 preview=False, blender=None if a.no_blender else blender.find())
            if a.json: print(json.dumps(rep, indent=1))
            else:
                t = rep['totals']
                print('%s: %s, %d instances of %d assets, %d LOD 0 triangles, %.1f MiB of files%s' % (rep['asset'], rep['status'].upper(), t['instances'],
                      t['distinct_assets'], t['lod0_faces'], t['bytes'] / 2 ** 20, '' if rep['rewritten'] else ' (unchanged)'))
                for c in rep['checks']:
                    if c['status'] != 'pass': print('  fail %-10s %s' % (c['code'], c.get('msg', '')))
            return 1 if rep['status'] == 'fail' else 0
        if a.cmd == 'family':
            from . import family
            import time
            t0 = time.time()
            recipes = [v for path in a.recipe for v in family.variants(json.load(open(path)), a.n, a.seed, a.reshape)]
            rows = family.build_all(recipes, a.out, a.jobs, texture_max=a.texture_max, preview=False, no_blender=not a.blender)
            bad = [r for r in rows if r['status'] in ('fail', 'error')]
            summary = dict(assets=len(rows), failed=len(bad), bytes=sum(r.get('bytes', 0) for r in rows), seconds=round(time.time() - t0, 1),
                           files=[os.path.basename(r['file']) for r in rows if 'file' in r])
            with open(os.path.join(a.out, 'family.json'), 'w') as fh: json.dump(dict(summary, rows=rows), fh, indent=1)
            print('%d variants, %d failed, %.1f MiB, %.0f s -> %s' % (len(rows), len(bad), summary['bytes'] / 2 ** 20, summary['seconds'], a.out))
            for r in bad[:10]: print('  %s: %s' % (r['id'], r.get('error', r['status'])))
            return 1 if bad else 0
        if a.cmd == 'validate':
            from . import validate, assembly
            reps = [assembly.check(f) if f.endswith('.yds') else validate.check(f) for f in a.file]
            print(json.dumps(reps if len(reps) > 1 else reps[0], indent=1) if a.json else '\n'.join(_summary(r) for r in reps))
            return 1 if any(r['status'] == 'fail' for r in reps) else 0
        if a.cmd == 'info':
            from . import export
            out = []
            for f in a.file:
                x = export.read(f)
                out.append(dict(file=f, bytes=x['size'], header=x['header'], groups=x['meta'].get('groups'),
                                lods=x['meta']['lods'], texture=x['meta']['texture'], collision=x['meta']['collision'],
                                chunks=[{k: c[k] for k in ('type', 'group', 'index', 'level', 'size', 'offset')} for c in x['chunks']]))
            if a.json: print(json.dumps(out if len(out) > 1 else out[0], indent=1))
            else:
                for i in out:
                    print('%s  %d bytes, %d LODs, %d groups' % (i['file'], i['bytes'], i['header']['lods'], i['header']['groups']))
                    for g, s in enumerate(i['groups']): print('  group %d: %8d bytes at %d' % (g, s['size'], s['offset']))
                    for k, l in enumerate(i['lods']): print('  LOD%d %6d faces  error %.4f m  from %.1f m' % (k, l['faces'], l['error_m'], l['distance_m']))
            return 0
        if a.cmd == 'preview':
            from . import preview
            out = a.out or os.path.splitext(a.file)[0] + '.preview.png'
            print(preview.contact_sheet(a.file, out)); return 0
        if a.cmd == 'compare':
            from . import compare
            rows = compare.compare(a.bench, a.assets)
            if a.json: print(json.dumps(rows, indent=1))
            else:
                for r in rows:
                    print('%-18s %s  silhouettes %.3f alike; %.1f dB in 4 px blocks, %.1f dB per pixel over %d px; SSIM %.3f (%.3f at 2 px); edges %.3f; mean difference %s' % (
                          r['id'], 'ok  ' if r['ok'] else 'FAIL', r['iou'], r['psnr_4px'], r['psnr'], r['pixels'], r['ssim'], r['ssim_2px'], r['edges'], ' '.join('%+.1f' % x for x in r['mean_diff'])))
            return 0 if rows and all(r['ok'] for r in rows) else 1
        if a.cmd == 'ops':
            d = _ops()
            if a.json: print(json.dumps(d, indent=1))
            else:
                for k in ('shapes', 'ops'):
                    print(k + ':')
                    for n, s in d[k].items(): print('  %-12s %s' % (n, ', '.join('%s=%s' % kv for kv in s.items())))
                print('uv: ' + ', '.join(d['uv'])); print('layers: ' + ', '.join(d['layers']))
                print('presets: ' + ', '.join(d['presets'])); print('classes: ' + ', '.join('%s %s' % kv for kv in d['classes'].items()))
                print('collision: ' + ', '.join(d['collision'])); print('part keys: ' + ', '.join(d['part_keys']))
            return 0
    except (ValueError, KeyError, FileNotFoundError, json.JSONDecodeError) as e:
        print('error: %s' % e, file=sys.stderr); return 2


if __name__ == '__main__':
    sys.exit(main())
