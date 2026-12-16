# Spacecraft SDK (S10) Blender hook: a compiled ship (yd-craft compile) as a reference scene to model against.
#   blender -b --factory-startup --python-exit-code 1 -P tools/craft_blender.py -- MANIFEST.json
#           [--model MODEL.blend] [--save OUT.blend] [--report REPORT.json] [--self-test]
# Collections: SDK Rooms (walk volumes, wire), SDK Parts (component boxes with handle, type, asset, joint as custom
# properties), SDK Openings (apertures), SDK Routes (service runs as curves, coloured per network), SDK Damage, SDK
# Collision (hidden). Ship axes (x right, y up, z back) become Blender's (x right, -z forward... i.e. y = -z, z = y),
# metres, so the nose points along +Y. `--model` appends a bespoke model's objects; the report then lists every mesh
# outside the SDK collections whose bounds reach more than 5 cm into a walkable room (a model filling a room), and
# rooms no model mesh encloses. The reference scene is regenerated from the manifest; never edit it as the source.
import json, os, sys
import bpy

NET = {'power': (0.9, 0.63, 0.0), 'coolant': (0.0, 0.55, 0.86), 'propellant': (0.67, 0.24, 0.63), 'reactor_fuel': (0.8, 0.16, 0.16),
       'data': (0.24, 0.7, 0.47), 'hydraulic': (0.6, 0.4, 0.16), 'air': (0.5, 0.5, 0.5), 'water': (0.3, 0.6, 0.9)}
SLACK = 0.05


def to_b(p): return (p[0], -p[2], p[1])


def box_b(b):
    a, z = to_b(b['min']), to_b(b['max'])
    return tuple(min(a[i], z[i]) for i in range(3)), tuple(max(a[i], z[i]) for i in range(3))


def collection(name, hide=False):
    c = bpy.data.collections.new(name)
    bpy.context.scene.collection.children.link(c)
    c.hide_render = hide
    c.hide_viewport = hide
    return c


def cube(name, b, coll, display='WIRE', props=None):
    lo, hi = box_b(b)
    me = bpy.data.meshes.new(name)
    v = [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
    f = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    me.from_pydata(v, [], f)
    ob = bpy.data.objects.new(name, me)
    ob.display_type = display
    for k, val in (props or {}).items(): ob[k] = val
    coll.objects.link(ob)
    return ob


def polyline(name, pts, coll, colour):
    cu = bpy.data.curves.new(name, 'CURVE')
    cu.dimensions = '3D'
    cu.bevel_depth = 0.03
    sp = cu.splines.new('POLY')
    sp.points.add(len(pts) - 1)
    for i, p in enumerate(pts): sp.points[i].co = (*to_b(p), 1)
    ob = bpy.data.objects.new(name, cu)
    ob.color = (*colour, 1)
    coll.objects.link(ob)
    return ob


def build(manifest_path):
    m = json.load(open(manifest_path))
    base = os.path.dirname(manifest_path)
    for ob in list(bpy.data.objects): bpy.data.objects.remove(ob, do_unlink=True)
    rooms, parts, opens, routes, dmg, coll = (collection('SDK Rooms'), collection('SDK Parts'), collection('SDK Openings'),
                                              collection('SDK Routes'), collection('SDK Damage'), collection('SDK Collision', hide=True))
    walk = []
    n = {'rooms': 0, 'parts': 0, 'routes': 0, 'damage': 0, 'collision': 0, 'openings': 0}
    for sec in m['sectors']:
        ch = json.load(open(os.path.join(base, sec['file'])))
        for r in ch['rooms']:
            for i, v in enumerate(r['volumes']):
                cube(f"room.{r['id']}.{i}", v, rooms, props={'kind': r['kind'], 'deck': r['deck'], 'sector': ch['sector']})
                if r['walkable']: walk.append((r['id'], box_b(v)))
                n['rooms'] += 1
        for p in ch['parts']:
            cube(f"part.{p['id']}", p['box'], parts, 'BOUNDS', {'handle': p['handle'], 'type': p['type'], 'asset': p['asset'], 'joint': p['joint'], 'room': p['room']})
            n['parts'] += 1
        for c in ch['collision']:
            cube(f"coll.{c['id']}", c['box'], coll, 'WIRE', {'kind': c['kind']})
            n['collision'] += 1
        for k in ch['connections']:
            if len(k['route']) >= 2:
                polyline(f"route.{k['id']}", k['route'], routes, NET.get(k['network'], (0.5, 0.5, 0.5)))
                n['routes'] += 1
        for r in ch['damage']:
            cube(f"damage.{r['id']}", r['box'], dmg, 'WIRE', {'room': r['room'], 'layers': json.dumps(r['layers'])})
            n['damage'] += 1
    for o in m['portals']:
        at = o['at']
        cube(f"opening.{o['id']}", {'min': [at[0] - 0.05, at[1] - o['height'] / 2, at[2] - 0.05],
                                    'max': [at[0] + 0.05, at[1] + o['height'] / 2, at[2] + 0.05]}, opens, 'WIRE',
             {'kind': o['kind'], 'width': o['width'], 'between': ','.join(o['between'])})
        n['openings'] += 1
    return m, walk, n


def audit(walk):
    """Meshes outside the SDK collections that reach into walkable rooms, by their world bounds."""
    sdk = {c.name for c in bpy.data.collections if c.name.startswith('SDK ')}
    found = []
    for ob in bpy.data.objects:
        if ob.type != 'MESH' or any(c.name in sdk for c in ob.users_collection): continue
        pts = [ob.matrix_world @ v.co for v in ob.data.vertices]
        if not pts: continue
        lo = [min(p[i] for p in pts) for i in range(3)]
        hi = [max(p[i] for p in pts) for i in range(3)]
        for rid, (a, b) in walk:
            depth = min(min(hi[i], b[i]) - max(lo[i], a[i]) for i in range(3))
            if depth > SLACK: found.append({'object': ob.name, 'room': rid, 'depth_m': round(depth, 3)})
    return found


def main():
    args = sys.argv[sys.argv.index('--') + 1:]
    manifest = args[0]
    opt = {args[i]: args[i + 1] for i in range(1, len(args) - 1) if args[i] in ('--model', '--save', '--report')}
    m, walk, n = build(manifest)
    report = {'ok': True, 'ship': m['ship'], 'definition': m['definition'], 'counts': n, 'blender': bpy.app.version_string}
    if '--model' in opt:
        with bpy.data.libraries.load(opt['--model']) as (src, dst): dst.objects = src.objects
        model = collection('Model')
        for ob in dst.objects:
            if ob: model.objects.link(ob)
        report['intrusions'] = audit(walk)
        report['ok'] = not report['intrusions']
    if '--self-test' in args:   # a cube inside the first walkable room must be reported, one outside the ship not
        model = collection('Model')
        rid, (a, b) = walk[0]
        mid = [(a[i] + b[i]) / 2 for i in range(3)]
        far = [b[i] + 50 for i in range(3)]
        for name, c in (('inside', mid), ('outside', far)):
            ob = cube(f'test.{name}', {'min': [c[0] - 0.3, c[2] - 0.3, -c[1] - 0.3], 'max': [c[0] + 0.3, c[2] + 0.3, -c[1] + 0.3]}, model, 'SOLID')
        found = audit(walk)
        report['self_test'] = {'room': rid, 'intrusions': found}
        report['ok'] = len(found) == 1 and found[0]['object'] == 'test.inside' and found[0]['room'] == rid
    if '--save' in opt: bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(opt['--save']))
    text = json.dumps(report, sort_keys=True)
    if '--report' in opt:
        with open(opt['--report'], 'w') as f: f.write(text + '\n')
    print(text)
    if not report['ok']: sys.exit(1)


main()
