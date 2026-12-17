"""Workspaces inside Blender: one scene rebuilt from saved sources, the same way headless and live.

A workspace (asset/workspaces/<id>/workspace.json, schema ydws/1) names ordered modelling scripts. Each script is run
with these names defined: bpy, bmesh, np, ydb, ws (the Workspace), piece(name) -> the collection piece.<name>,
material(name) -> a Blender material of that name (assigned by the workspace's material map at export),
landmark(id, ship_xyz) -> an empty lm.<id>, socket(name, ship_xyz, ship_dir), ship(x, y, z) -> Blender coordinates.

  open(path, rebuild=True) -> Workspace         clears the scene and runs the scripts (or opens source.blend if named)
  op(ws, name, code, keep=True, note='')        run code now; journal it; with keep, save it as the next script so a
                                                rebuild reproduces it (the live scene is never the only copy)
  journal(ws, entry)                            append to journal.jsonl (time, Blender version, scene digest)
  save(ws, path=None)                           .blend snapshot: into the build tree by default
  export(ws, out_dir, pieces=None) -> dict      every piece collection as one GLB (modifiers applied, ship axes),
                                                written only when its bytes change, plus export.json: dimensions,
                                                triangles, materials, landmarks, sockets and SDK bindings per piece
  digest() -> per-object mesh digests (what changed between two states)
"""
import builtins, datetime, hashlib, json, os, sys
_ASSET = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
if _ASSET not in sys.path: sys.path.append(_ASSET)      # yda (references, materials) for workspace scripts
import numpy as np

_open = builtins.open

SCRIPT_NAMES = ('bpy', 'bmesh', 'np', 'ydb', 'ws', 'piece', 'material', 'landmark', 'socket', 'ship')


class Workspace:
    def __init__(self, path):
        self.path = os.path.abspath(path)
        with _open(os.path.join(self.path, 'workspace.json')) as f: self.spec = json.load(f)
        if self.spec.get('schema') != 'ydws/1': raise ValueError('%s: not a ydws/1 workspace' % path)
        self.id = self.spec['id']

    def scripts(self):
        return [os.path.join(self.path, s) for s in self.spec.get('source', {}).get('scripts', [])]


def _bpy():
    import bpy, bmesh
    return bpy, bmesh


def ship(x, y=None, z=None):
    if y is None: x, y, z = x
    return (x, -z, y)


def _collection(name):
    bpy, _ = _bpy()
    sc = bpy.context.scene
    c = next((x for x in sc.collection.children_recursive if x.name == name or x.get('yd_name') == name), None)
    if c is None:
        c = bpy.data.collections.new(name); c['yd_name'] = name; sc.collection.children.link(c)
    return c


def _names(ws):
    bpy, bmesh = _bpy()
    import ydb
    def piece(name): return _collection('piece.' + name)
    def material(name):
        m = bpy.data.materials.get(name)
        if m is None:
            m = bpy.data.materials.new(name); m.use_nodes = True
            col = ws.spec.get('materials', {}).get(name, {}).get('preview_colour')
            p = next(n for n in m.node_tree.nodes if n.type == 'BSDF_PRINCIPLED')
            if col: p.inputs['Base Color'].default_value = (*col, 1)
        return m
    def landmark(id, at, collection='landmarks'):
        o = bpy.data.objects.new('lm.' + id, None); o.empty_display_type = 'SPHERE'; o.empty_display_size = 0.03
        o.location = ship(at); _collection(collection).objects.link(o); o['yd_landmark'] = id
        return o
    def socket(name, at, direction=(0, 0, -1), collection='sockets'):
        o = bpy.data.objects.new('socket.' + name, None); o.empty_display_type = 'SINGLE_ARROW'; o.empty_display_size = 0.1
        o.location = ship(at); o['yd_socket'] = name; o['yd_dir'] = list(direction)
        _collection(collection).objects.link(o)
        return o
    return dict(bpy=bpy, bmesh=bmesh, np=np, ydb=ydb, ws=ws, piece=piece, material=material, landmark=landmark, socket=socket, ship=ship)


def clear(scene=None):
    """Headless: empty the whole file. Live: only the workspace's own scene, so the user's other work is untouched."""
    bpy, _ = _bpy()
    if scene is not None:
        for o in list(scene.objects):
            if len(o.users_scene) <= 1: bpy.data.objects.remove(o, do_unlink=True)
        for c in list(scene.collection.children_recursive): bpy.data.collections.remove(c)
        for blocks in (bpy.data.meshes, bpy.data.curves):
            for b in list(blocks):
                if b.users == 0: blocks.remove(b)
        return
    for o in list(bpy.data.objects): bpy.data.objects.remove(o, do_unlink=True)
    for c in list(bpy.data.collections): bpy.data.collections.remove(c)
    for blocks in (bpy.data.meshes, bpy.data.materials, bpy.data.curves, bpy.data.images, bpy.data.lights, bpy.data.cameras):
        for b in list(blocks):
            if b.users == 0: blocks.remove(b)


def run_script(ws, path, names=None):
    """Run one modelling step. With `names` (one dict for the whole rebuild) the steps share a namespace, as cells of
    a notebook: a later step sees what an earlier one defined."""
    with _open(path) as f: src = f.read()
    g = names if names is not None else _names(ws)
    g['__file__'] = path; g['__name__'] = '__ydws__'
    exec(compile(src, path, 'exec'), g)
    return g


def open(path, rebuild=True):
    bpy, _ = _bpy()
    ws = Workspace(path)
    if not rebuild: return ws
    blend = ws.spec.get('source', {}).get('blend')
    if blend:
        bpy.ops.wm.open_mainfile(filepath=os.path.join(ws.path, blend))
    elif bpy.app.background:
        clear()
    else:
        name = 'ydws.' + ws.id
        sc = bpy.data.scenes.get(name) or bpy.data.scenes.new(name)
        bpy.context.window.scene = sc
        clear(sc)
    names = _names(ws)
    for s in ws.scripts(): run_script(ws, s, names)
    ws.names = names          # live ops continue in the same namespace
    return ws


def digest():
    bpy, _ = _bpy()
    out = {}
    for o in bpy.data.objects:
        if o.type != 'MESH': continue
        h = hashlib.blake2b(digest_size=8)
        P = np.empty(len(o.data.vertices) * 3, np.float32); o.data.vertices.foreach_get('co', P)
        h.update(np.round(P, 5).tobytes()); h.update(np.array(o.matrix_world, np.float32).round(5).tobytes())
        out[o.name] = h.hexdigest()
    return out


def journal(ws, entry):
    bpy, _ = _bpy()
    e = dict(time=datetime.datetime.now().isoformat(timespec='seconds'), blender=bpy.app.version_string, **entry)
    with _open(os.path.join(ws.path, 'journal.jsonl'), 'a') as f:
        f.write(json.dumps(e, sort_keys=True) + '\n')
    return e


def op(ws, name, code, keep=True, note=''):
    """Run one modelling step in the live scene, journal it, and keep it as a script so it is reproducible."""
    before = digest()
    g = getattr(ws, 'names', None) or _names(ws)
    exec(compile(code, '<op %s>' % name, 'exec'), g)
    after = digest()
    changed = sorted(k for k in set(before) | set(after) if before.get(k) != after.get(k))
    script = None
    if keep:
        scripts = ws.spec.setdefault('source', {}).setdefault('scripts', [])
        n = 10 * (len(scripts) + 1)
        script = 'scripts/%03d_%s.py' % (n, ''.join(c if c.isalnum() else '_' for c in name.lower()))
        with _open(os.path.join(ws.path, script), 'w') as f:
            f.write('# %s (kept from an interactive step%s)\n%s\n' % (name, ': ' + note if note else '', code))
        scripts.append(script)
        with _open(os.path.join(ws.path, 'workspace.json'), 'w') as f: json.dump(ws.spec, f, indent=1); f.write('\n')
    return journal(ws, dict(kind='op', name=name, note=note, script=script, changed=changed,
                            code_sha=hashlib.sha256(code.encode()).hexdigest()[:16]))


def save(ws, path=None):
    bpy, _ = _bpy()
    path = path or os.path.join(ws.path, '..', '..', '..', 'build', 'workspaces', ws.id, ws.id + '.blend')
    path = os.path.normpath(path)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=path, copy=True)
    return path


def _ship_pts(o):
    import bpy
    dg = bpy.context.evaluated_depsgraph_get()
    e = o.evaluated_get(dg); me = e.to_mesh()
    P = np.array([(o.matrix_world @ v.co)[:] for v in me.vertices]) if len(me.vertices) else np.zeros((0, 3))
    tris = sum(len(p.vertices) - 2 for p in me.polygons)
    mats = sorted({s.material.name for s in o.material_slots if s.material})
    e.to_mesh_clear()
    return (np.column_stack([P[:, 0], P[:, 2], -P[:, 1]]) if len(P) else P), tris, mats


def glb_digest(path):
    """Order-free digest of a GLB's geometry: each primitive's material, attributes as vertex rows and its triangles
    rotated to their lowest index, sorted. Same digest, same surface."""
    import struct
    b = _open(path, 'rb').read()
    n = struct.unpack('<I', b[12:16])[0]
    j = json.loads(b[20:20 + n]); binary = b[20 + n + 8:]
    def acc(i):
        a = j['accessors'][i]; v = j['bufferViews'][a['bufferView']]
        dt = {5126: np.float32, 5121: np.uint8, 5123: np.uint16, 5125: np.uint32}[a['componentType']]
        k = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}[a['type']]
        return np.frombuffer(binary, dt, a['count'] * k, v.get('byteOffset', 0) + a.get('byteOffset', 0)).reshape(-1, k)
    h = hashlib.sha256()
    prims = []
    for node in sorted(j.get('nodes', []), key=lambda x: x.get('name', '')):
        if 'mesh' not in node: continue
        for pr in j['meshes'][node['mesh']]['primitives']:
            attrs = {k: acc(v) for k, v in sorted(pr['attributes'].items())}
            V = np.concatenate([a.astype(np.float64) for a in attrs.values()], 1)
            T = acc(pr['indices']).reshape(-1, 3) if 'indices' in pr else np.arange(len(V)).reshape(-1, 3)
            # triangles as vertex rows (indices themselves may be renumbered), each rotated to its smallest row
            rows = [tuple(map(tuple, V[t])) for t in T]
            rows = sorted(min(r[i:] + r[:i] for i in range(3)) for r in rows)
            mat = j['materials'][pr['material']]['name'] if 'material' in pr else ''
            prims.append((node.get('name', ''), mat, rows))
    for name, mat, rows in sorted(prims, key=lambda x: (x[0], x[1])):
        h.update(name.encode()); h.update(mat.encode()); h.update(np.asarray(rows, np.float64).tobytes())
    return h.hexdigest()


def export(ws, out_dir, pieces=None):
    bpy, _ = _bpy()
    os.makedirs(out_dir, exist_ok=True)
    bpy.context.view_layer.update()
    rep = dict(schema='ydexport/1', workspace=ws.id, pieces={}, landmarks={}, sockets={}, blender=bpy.app.version_string)
    for o in bpy.data.objects:
        if o.get('yd_landmark'): rep['landmarks'][o['yd_landmark']] = [round(v, 5) for v in (o.matrix_world.translation.x, o.matrix_world.translation.z, -o.matrix_world.translation.y)]
        if o.get('yd_socket'): rep['sockets'][o['yd_socket']] = dict(at=[round(v, 5) for v in (o.matrix_world.translation.x, o.matrix_world.translation.z, -o.matrix_world.translation.y)], dir=list(o['yd_dir']))
    for c in bpy.data.collections:
        if not c.name.startswith('piece.'): continue
        pid = c.name[6:]
        if pieces and pid not in pieces: continue
        obs = [o for o in c.all_objects if o.type in ('MESH', 'CURVE') and not o.get('yd_detail')]
        high = [o for o in c.all_objects if o.type == 'MESH' and o.get('yd_detail') == 'high']
        pts, tris, mats, binds = [], 0, set(), {}
        for o in obs:
            P, t, m = _ship_pts(o); pts.append(P); tris += t; mats |= set(m)
            for k in ('yd_joint', 'yd_component', 'yd_control', 'yd_damage_region'):
                if o.get(k): binds.setdefault(k[3:], {})[o.name] = o[k]
        P = np.concatenate(pts) if pts else np.zeros((1, 3))
        files = {}
        for kind, group in (('low', obs), ('high', high)):
            if not group: continue
            path = os.path.join(out_dir, '%s%s.glb' % (pid, '' if kind == 'low' else '.high'))
            tmp = path + '.tmp.glb'
            bpy.ops.object.select_all(action='DESELECT')
            for o in group: o.select_set(True)
            bpy.context.view_layer.objects.active = group[0]
            bpy.ops.export_scene.gltf(filepath=tmp, export_format='GLB', use_selection=True, export_apply=True, export_yup=True,
                                      export_animations=False, export_materials='EXPORT', export_image_format='NONE')
            # Blender's face order can differ between runs of the same script; compare the geometry, not the bytes,
            # so an unchanged piece keeps its file (and its .yda build key)
            changed = not os.path.exists(path) or glb_digest(tmp) != glb_digest(path)
            if changed: os.replace(tmp, path)
            else: os.remove(tmp)
            files[kind] = dict(file=os.path.basename(path), sha256=hashlib.sha256(_open(path, 'rb').read()).hexdigest(), changed=changed)
        rep['pieces'][pid] = dict(objects=[o.name for o in obs], detail_objects=[o.name for o in high], triangles=tris, materials=sorted(mats),
                                  min=P.min(0).round(4).tolist(), max=P.max(0).round(4).tolist(), size=np.ptp(P, 0).round(4).tolist(),
                                  binds=binds, files=files)
    with _open(os.path.join(out_dir, 'export.json'), 'w') as f: json.dump(rep, f, indent=1, sort_keys=True)
    return rep
