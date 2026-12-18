# Runs inside Blender for yda/blender.py:  blender -b --factory-startup --python-exit-code 1 -P asset/blender/run.py -- JOB.json
# A job is {"kind": "process" | "bake", "input": npz, "output": npz, ...}. Shapes come and go as NumPy arrays, so the
# NumPy pipeline stays in charge of UVs, materials and the file format; Blender only does what it does best.
#   process: booleans (models/kit.py cut) and bevels of sharp edges   ->  P, T
#   bake:    Cycles, high-poly onto the low-poly UVs: object-space normals and ambient occlusion   ->  normal, ao
import json, math, os, sys
import bpy, bmesh
import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'models'))
sys.dont_write_bytecode = True
import kit

job = json.load(open(sys.argv[sys.argv.index('--') + 1]))
data = np.load(job['input'])


def bm_from(P, T):
    return kit.mesh([tuple(p) for p in P], [tuple(int(i) for i in t) for t in T])


def arrays(bm):
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bm.verts.index_update()
    P = np.array([v.co[:] for v in bm.verts], float)
    T = np.array([[v.index for v in f.verts] for f in bm.faces], np.int64)
    return P, T


def process():
    bm = bm_from(data['P'], data['T'])
    cutters = [bm_from(data['cut%d_P' % i], data['cut%d_T' % i]) for i in range(int(data['cuts']))]
    if cutters: bm = kit.cut(bm, cutters)
    w = float(job.get('bevel', 0))
    if w > 0:
        angle = math.radians(float(job.get('angle', 30)))
        sharp = [e for e in bm.edges if len(e.link_faces) == 2 and e.calc_face_angle(0) > angle]
        bmesh.ops.bevel(bm, geom=sharp, offset=w, segments=int(job.get('segments', 2)), profile=0.5, affect='EDGES', clamp_overlap=True)
    P, T = arrays(bm)
    np.savez(job['output'], P=P, T=T)


def obj(name, P, T, uv=None, normals=None, corner_normals=None):
    """normals: one per point; corner_normals: one per triangle corner, in T's order (split where shading breaks)."""
    me = bpy.data.meshes.new(name)
    me.from_pydata([tuple(p) for p in P], [], [tuple(int(i) for i in t) for t in T])
    if uv is not None:
        layer = me.uv_layers.new(name='uv0')
        loops = np.array([l.vertex_index for l in me.loops])
        layer.data.foreach_set('uv', uv[loops].astype(np.float32).ravel())
    me.update()
    for p in me.polygons: p.use_smooth = True
    if normals is not None:
        loops = np.array([l.vertex_index for l in me.loops])
        me.normals_split_custom_set([tuple(n) for n in normals[loops]])
    if corner_normals is not None:                  # from_pydata keeps faces and their corners in order: loop i is corner i
        me.normals_split_custom_set([tuple(n) for n in np.asarray(corner_normals, float)])
    o = bpy.data.objects.new(name, me)
    bpy.context.collection.objects.link(o)
    return o


def bake():
    size = int(job['size'])
    low = obj('low', data['P'], data['I'], data['UV0'], data['N'])
    high = obj('high', data['hP'], data['hT'], corner_normals=data['hN'] if 'hN' in data else None)
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'
    sc.cycles.device = 'CPU'
    sc.cycles.samples = int(job.get('samples', 32))
    sc.render.bake.margin = int(job.get('margin', 8))
    img = bpy.data.images.new('bake', size, size, float_buffer=True)
    mat = bpy.data.materials.new('bake')
    mat.use_nodes = True
    node = mat.node_tree.nodes.new('ShaderNodeTexImage')
    node.image = img
    mat.node_tree.nodes.active = node
    low.data.materials.append(mat)
    high.data.materials.append(mat)
    for k in ('visible_camera', 'visible_diffuse', 'visible_glossy', 'visible_transmission', 'visible_volume_scatter', 'visible_shadow'):
        setattr(low, k, False)          # the target lies on the source: its own rays must not see it
    bpy.ops.object.select_all(action='DESELECT')
    high.select_set(True); low.select_set(True)
    bpy.context.view_layer.objects.active = low
    out = {}
    for kind in ('NORMAL', 'AO'):
        img.generated_color = (0, 0, 0, 0)
        img.pixels.foreach_set(np.zeros(size * size * 4, np.float32))
        kw = dict(type=kind, use_selected_to_active=True, cage_extrusion=float(job['extrusion']),
                  max_ray_distance=float(job['extrusion']) * 2, use_clear=False, margin=sc.render.bake.margin)
        if kind == 'NORMAL': kw['normal_space'] = 'OBJECT'
        bpy.ops.object.bake(**kw)
        px = np.empty(size * size * 4, np.float32)
        img.pixels.foreach_get(px)
        out[kind] = px.reshape(size, size, 4)      # row 0 is v = 0, as in yda
    np.savez(job['output'], normal=out['NORMAL'][..., :3] * 2 - 1, hit=out['NORMAL'][..., 3], ao=out['AO'][..., 0])


def convert():
    """Any file Blender reads, out as one GLB: meshes with their modifiers applied, materials and images packed."""
    src = job['input_file']
    ext = os.path.splitext(src)[1].lower()
    if ext == '.blend':
        bpy.ops.wm.open_mainfile(filepath=src)
    else:
        bpy.ops.wm.read_factory_settings(use_empty=True)
        # Blender versions differ: 5.0 reads FBX with wm.fbx_import and has no Collada; some builds lack USD or X3D.
        def first(*names):
            for mod, op in names:
                group = getattr(bpy.ops, mod)
                if op in dir(group): return getattr(group, op)
            raise SystemExit('this Blender (%s) has no importer for %s' % (bpy.app.version_string, ext))
        importers = {'.fbx': (('wm', 'fbx_import'), ('import_scene', 'fbx')), '.dae': (('wm', 'collada_import'),),
                     '.ply': (('wm', 'ply_import'),), '.stl': (('wm', 'stl_import'),), '.abc': (('wm', 'alembic_import'),),
                     '.x3d': (('import_scene', 'x3d'),), '.usd': (('wm', 'usd_import'),)}
        key = '.usd' if ext.startswith('.usd') else ext
        if key not in importers: raise SystemExit('no importer for ' + ext)
        first(*importers[key])(filepath=src)
    bpy.ops.export_scene.gltf(filepath=job['output_file'], export_format='GLB', use_selection=False, export_apply=True,
                              export_yup=True, export_image_format='AUTO', export_animations=False)


def image():
    """Any image Blender reads, out as PNG."""
    img = bpy.data.images.load(job['input_file'])
    img.filepath_raw = job['output_file']
    img.file_format = 'PNG'
    img.save()


{'process': process, 'bake': bake, 'convert': convert, 'image': image}[job['kind']]()
