# Headless production authoring (yd-asset workspace ...): the workspace scene rebuilt from its saved sources, then steps.
#   blender -b --factory-startup --python-exit-code 1 -P asset/blender/author.py -- JOB.json
# JOB: {"workspace": dir, "report": path, "steps": [
#         {"do": "export", "out": dir, "pieces": [...]},
#         {"do": "figure", "pose": "seated", "eye": [x, y, z]} | {"do": "figure", "pose": "standing", "feet": [x, y, z]},
#         {"do": "capture", "out": dir, "views": [...], "modes": [...], "size": 768, "frame": [[x,y,z], span] (Blender),
#          "focus": {"ship": [x, y, z], "span": m}, "objects": [names] | "pieces": [ids], "prefix": "", "studio": {...}},
#         {"do": "analyse", "objects": [...], "sections": {"axis": "y", "stations": [...]}, "thickness": true, ...},
#         {"do": "save", "path": file}]}
# The live MCP route runs the same ydb functions in a running Blender; nothing here needs a display or the network.
import json, os, sys, time, traceback
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
import bpy
import ydb

job = json.load(open(sys.argv[sys.argv.index('--') + 1]))
report = dict(schema='ydauthor-run/1', blender=bpy.app.version_string, steps=[], ok=True)
t0 = time.time()
try:
    ws = ydb.workspace.open(job['workspace'])
    report['workspace'] = ws.id
    report['rebuild_s'] = round(time.time() - t0, 2)
    report['objects'] = len(bpy.data.objects)
    for st in job.get('steps', []):
        t = time.time(); r = dict(do=st['do'])
        if st['do'] == 'export':
            r['export'] = ydb.workspace.export(ws, st['out'], st.get('pieces'))
        elif st['do'] == 'figure':
            body = ydb.figure.Body(st.get('kinds'))
            posed = ydb.figure.seated(body, st['eye']) if st.get('pose', 'seated') == 'seated' else ydb.figure.standing(body, st.get('feet', [0, 0, 0]), st.get('stature', 0))
            ob = ydb.figure.add_to_scene(posed, st.get('name', 'yd_figure'))
            if st.get('material'): ob.data.materials.append(bpy.data.materials.get(st['material']) or ydb.workspace._names(ws)['material'](st['material']))
            r['measure'] = ydb.figure.measure(posed)
            if st.get('reach'): r['reach'] = dict(zip(st['reach'].keys(), ydb.figure.reach(posed, list(st['reach'].values()))))
            if st.get('reach_foot'): r['reach_foot'] = dict(zip(st['reach_foot'].keys(), ydb.figure.reach_foot(posed, list(st['reach_foot'].values()))))
            ydb_posed = posed
        elif st['do'] == 'capture':
            obs = None
            if st.get('objects'): obs = [bpy.data.objects[n] for n in st['objects'] if n in bpy.data.objects]
            if st.get('pieces'):
                obs = [o for p in st['pieces'] for o in bpy.data.collections['piece.' + p].all_objects if o.type == 'MESH' and not o.get('yd_detail')]
                if st.get('with'): obs += [bpy.data.objects[n] for n in st['with'] if n in bpy.data.objects]
            frame = st.get('frame')
            if st.get('focus'):
                f = st['focus']; frame = [list(ydb.workspace.ship(f['ship'])), f['span']]
            ydb.studio.setup(frame or ydb.studio.frame_of(obs), **st.get('studio', {}))
            r['capture'] = ydb.studio.capture(st['out'], st.get('views', ['front', 'left', 'top', 'three_quarter']), st.get('modes', ['clay']),
                                              frame=frame, size=st.get('size', 768), objects=obs, prefix=st.get('prefix', ''))
        elif st['do'] == 'analyse':
            res = {}
            for n in st.get('objects', []):
                o = bpy.data.objects[n]; a = dict(dimensions=ydb.analysis.dimensions(o), boundaries=ydb.analysis.boundaries(o))
                if st.get('sections'):
                    s = st['sections']
                    a['sections'] = [{k: v for k, v in x.items() if k != 'loops' or st.get('loops')} for x in ydb.analysis.sections(o, s.get('axis', 'y'), s['stations'])]
                if st.get('thickness'): a['thickness'] = ydb.analysis.thickness(o)
                if st.get('curvature'): a['curvature'] = ydb.analysis.curvature(o)
                if st.get('shading'): a['shading_breaks'] = len(ydb.analysis.shading_breaks(o, st.get('angle', 30)))
                res[n] = a
            if st.get('intersections'):
                res['_intersections'] = ydb.analysis.intersections([bpy.data.objects[n] for n in st['intersections']], self_check=False)
            r['analysis'] = res
        elif st['do'] == 'save':
            r['path'] = ydb.workspace.save(ws, st.get('path'))
        else:
            raise ValueError('unknown step %r' % st['do'])
        r['seconds'] = round(time.time() - t, 2)
        report['steps'].append(r)
except Exception as e:
    report['ok'] = False
    report['error'] = dict(type=type(e).__name__, message=str(e), trace=traceback.format_exc()[-3000:])
report['seconds'] = round(time.time() - t0, 2)
text = json.dumps(report, sort_keys=True)
if job.get('report'):
    with open(job['report'], 'w') as f: f.write(text)
print('YDAUTHOR ' + text[:2000])
sys.exit(0 if report['ok'] else 1)
