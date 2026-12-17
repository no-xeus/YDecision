"""The authoring inspection environment (PA7), the same for every asset kind and every revision.

  setup(frame=None, floor=True, grid=True, lights='studio', background=0.18)
      neutral grey world, a key / fill / rim rig scaled to the frame, a metric grid (1 m and 0.1 m lines) on the floor.
      frame = (centre_blender_xyz, span_m); default: every visible mesh.
  camera(view, frame, size=(w, h), persp=False) -> dict   one camera placed by view name or direction, ortho or perspective;
      the dict (view, location, rotation, ortho_scale, metres_per_px, size) is what reference comparison projects with
  capture(out_dir, views=('front', 'left', 'top', 'three_quarter'), modes=('clay',), frame=None, size=768,
          objects=None, prefix='', sheet=True) -> dict
      renders every view in every mode, writes PNGs, a contact sheet and capture.json with each camera's numbers.
      Fixed frames give identical cameras across revisions; pass the previous capture.json's frame to compare.
  Modes: clay (grey, lit), solid (Workbench), wireframe (edges over grey), material (EEVEE, authored materials),
         full (Cycles, few samples, denoised), albedo, normal, roughness, metallic, ao (the material channel shown flat),
         zebra (reflection stripes), curvature (analysis.curvature colours), silhouette (black on white, for comparisons).
  Native modes (LOD, collision, compressed textures) come from the compiled .yda: `yd-asset preview`, `yd-asset views`
  and the engine's F8 views; this module covers the Blender side.
  exploded(collections, factor=0.5)   move collection groups apart from the assembly centre; restore() puts them back
  material_board(materials, shape='sphere', spacing=0.6) -> objects   comparison surfaces under identical light
"""
import json, math, os
import numpy as np

VIEWS = {   # direction from the target to the eye, Blender axes (nose along +Y), and image-up
    'front': ((0, 1, 0), (0, 0, 1)), 'rear': ((0, -1, 0), (0, 0, 1)), 'left': ((-1, 0, 0), (0, 0, 1)), 'right': ((1, 0, 0), (0, 0, 1)),
    'top': ((0, 0, 1), (0, 1, 0)), 'bottom': ((0, 0, -1), (0, 1, 0)),
    'three_quarter': ((-0.62, 0.62, 0.48), (0, 0, 1)), 'rear_three_quarter': ((0.62, -0.62, 0.48), (0, 0, 1)),
    'under_three_quarter': ((-0.6, 0.6, -0.5), (0, 0, 1)),
}
ORTHO = {'front', 'rear', 'left', 'right', 'top', 'bottom'}
CHANNELS = {'albedo': 'Base Color', 'roughness': 'Roughness', 'metallic': 'Metallic', 'normal': 'Normal'}


def _bpy():
    import bpy
    from mathutils import Vector, Matrix
    return bpy, Vector, Matrix


def visible_meshes():
    bpy, _, _ = _bpy()
    return [o for o in bpy.context.scene.objects if o.type == 'MESH' and o.visible_get() and not o.name.startswith('yd_studio')]


def frame_of(objects=None, pad=1.08):
    bpy, Vector, _ = _bpy()
    obs = objects or visible_meshes()
    pts = np.array([(o.matrix_world @ Vector(c))[:] for o in obs for c in o.bound_box]) if obs else np.zeros((2, 3))
    lo, hi = pts.min(0), pts.max(0)
    return ((lo + hi) / 2).tolist(), float(max(np.max(hi - lo), 1e-3) * pad)


def _engine(scene, want):
    for e in want:
        try:
            scene.render.engine = e
            return e
        except TypeError:
            continue
    return scene.render.engine


def _studio_collection():
    bpy, _, _ = _bpy()
    c = bpy.data.collections.get('yd_studio')
    if c is None:
        c = bpy.data.collections.new('yd_studio'); bpy.context.scene.collection.children.link(c)
    return c


def setup(frame=None, floor=True, grid=True, lights='studio', background=0.18):
    bpy, Vector, _ = _bpy()
    sc = bpy.context.scene
    sc.unit_settings.system = 'METRIC'; sc.unit_settings.scale_length = 1.0
    c, span = frame or frame_of()
    col = _studio_collection()
    for o in list(col.objects): bpy.data.objects.remove(o, do_unlink=True)
    w = sc.world or bpy.data.worlds.new('yd_studio'); sc.world = w
    w.use_nodes = True
    bg = next(n for n in w.node_tree.nodes if n.type == 'BACKGROUND')
    bg.inputs[0].default_value = (background, background, background, 1); bg.inputs[1].default_value = 1.0
    try: sc.view_settings.view_transform = 'Standard'
    except TypeError: pass
    r = max(span, 0.2)
    if lights:
        for name, d, e, size in (('key', (-0.6, 0.5, 0.8), 3.0, 0.6), ('fill', (0.8, 0.4, 0.3), 1.0, 1.0), ('rim', (0.2, -0.9, 0.6), 1.5, 0.4)):
            # Energy grows with the square of the distance, so exposure is the same whatever the frame's size. Calibrated
            # (2026-12-17, EEVEE, Standard view): clay 0.42 reads about 0.5 sRGB in the key light's centre.
            L = bpy.data.lights.new('yd_studio_' + name, 'AREA'); L.size = r * size; L.energy = e * 0.4 * math.pi * (r * 2.2) ** 2
            o = bpy.data.objects.new('yd_studio_' + name, L); col.objects.link(o)
            o.location = Vector(c) + Vector(d).normalized() * r * 2.2
            o.rotation_euler = (Vector(c) - o.location).to_track_quat('-Z', 'Y').to_euler()
    if floor:
        z0 = min((o.matrix_world @ Vector(b)).z for o in visible_meshes() for b in o.bound_box) if visible_meshes() else 0
        me = bpy.data.meshes.new('yd_studio_floor')
        s = r * 6
        me.from_pydata([(-s, -s, 0), (s, -s, 0), (s, s, 0), (-s, s, 0)], [], [(0, 1, 2, 3)])
        o = bpy.data.objects.new('yd_studio_floor', me); col.objects.link(o)
        o.location = (c[0], c[1], z0 - 0.0005)
        o.data.materials.append(_grid_material(grid))
        o['yd_studio'] = True
    return dict(frame=[c, span])


def _grid_material(grid=True):
    bpy, _, _ = _bpy()
    m = bpy.data.materials.get('yd_grid')
    if m: return m
    m = bpy.data.materials.new('yd_grid'); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial')
    bsdf = nt.nodes.new('ShaderNodeBsdfPrincipled'); bsdf.inputs['Roughness'].default_value = 0.9
    nt.links.new(bsdf.outputs[0], out.inputs['Surface'])
    if not grid:
        bsdf.inputs['Base Color'].default_value = (0.3, 0.3, 0.3, 1); return m
    tc = nt.nodes.new('ShaderNodeTexCoord')
    def lines(step, width):
        sep = nt.nodes.new('ShaderNodeSeparateXYZ'); nt.links.new(tc.outputs['Object'], sep.inputs[0])
        acc = None
        for ax in ('X', 'Y'):
            mod = nt.nodes.new('ShaderNodeMath'); mod.operation = 'PINGPONG'; mod.inputs[1].default_value = step / 2
            nt.links.new(sep.outputs[ax], mod.inputs[0])
            lt = nt.nodes.new('ShaderNodeMath'); lt.operation = 'LESS_THAN'; lt.inputs[1].default_value = width
            nt.links.new(mod.outputs[0], lt.inputs[0])
            if acc is None: acc = lt
            else:
                mx = nt.nodes.new('ShaderNodeMath'); mx.operation = 'MAXIMUM'
                nt.links.new(acc.outputs[0], mx.inputs[0]); nt.links.new(lt.outputs[0], mx.inputs[1]); acc = mx
        return acc
    major, minor = lines(1.0, 0.006), lines(0.1, 0.0015)
    mix = nt.nodes.new('ShaderNodeMix'); mix.data_type = 'RGBA'
    mix.inputs['A'].default_value = (0.32, 0.32, 0.32, 1); mix.inputs['B'].default_value = (0.24, 0.24, 0.24, 1)
    nt.links.new(minor.outputs[0], mix.inputs['Factor'])
    mix2 = nt.nodes.new('ShaderNodeMix'); mix2.data_type = 'RGBA'; mix2.inputs['B'].default_value = (0.08, 0.08, 0.08, 1)
    nt.links.new(mix.outputs['Result'], mix2.inputs['A']); nt.links.new(major.outputs[0], mix2.inputs['Factor'])
    nt.links.new(mix2.outputs['Result'], bsdf.inputs['Base Color'])
    return m


def camera(view, frame, size=(768, 768), persp=None):
    bpy, Vector, _ = _bpy()
    sc = bpy.context.scene
    c, span = frame
    if isinstance(view, str):
        d, up = VIEWS[view]
    else:
        d, up = view, (0, 0, 1)
    d = Vector(d).normalized(); up = Vector(up)
    persp = (view not in ORTHO) if persp is None else persp
    cam = bpy.data.objects.get('yd_studio_camera')
    if cam is None:
        cam = bpy.data.objects.new('yd_studio_camera', bpy.data.cameras.new('yd_studio_camera')); _studio_collection().objects.link(cam)
    cd = cam.data
    dist = span * (2.2 if persp else 4.0)
    cam.location = Vector(c) + d * dist
    cam.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
    if abs(d.dot(up)) < 0.99:     # roll so image-up is `up`
        q = (-d).to_track_quat('-Z', 'Y')
        cam_up = q @ Vector((0, 1, 0))
        want = (up - d * up.dot(d)).normalized()
        ang = cam_up.angle(want, 0)
        if cam_up.cross(want).dot(-d) < 0: ang = -ang
        from mathutils import Quaternion
        cam.rotation_euler = (Quaternion(-d, ang) @ q).to_euler()
    cd.clip_start = max(dist - span * 3, 0.001); cd.clip_end = dist + span * 3
    w, h = size
    sc.render.resolution_x, sc.render.resolution_y, sc.render.resolution_percentage = w, h, 100
    if persp:
        cd.type = 'PERSP'; cd.sensor_fit = 'AUTO'
        cd.angle = 2 * math.atan(span * 0.5 / dist) * 1.08
        mpp = None
    else:
        cd.type = 'ORTHO'; cd.ortho_scale = span; cd.sensor_fit = 'AUTO'
        mpp = span / max(w, h)
    sc.camera = cam
    bpy.context.view_layer.update()
    m = cam.matrix_world
    return dict(view=view if isinstance(view, str) else list(view), persp=persp, location=list(cam.location), rotation_euler=list(cam.rotation_euler),
                ortho_scale=None if persp else span, metres_per_px=mpp, size=[w, h], frame=[list(c), span],
                right=list(m.col[0][:3]), up=list(m.col[1][:3]), forward=[-x for x in m.col[2][:3]])


# ---- modes: temporary material overrides, always restored
def _principled(mat):
    if not mat or not mat.use_nodes: return None
    return next((n for n in mat.node_tree.nodes if n.type == 'BSDF_PRINCIPLED'), None)


def _flat(name, build):
    bpy, _, _ = _bpy()
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    o = nt.nodes.new('ShaderNodeOutputMaterial')
    build(nt, o)
    return m


def _channel_copy(mat, channel):
    """A copy of mat whose surface is the chosen Principled input shown as emission (unlit, as stored)."""
    p = _principled(mat)
    m = mat.copy() if mat else None
    if m is None or p is None:
        val = {'albedo': (0.5, 0.5, 0.5, 1), 'roughness': (0.5,) * 3 + (1,), 'metallic': (0, 0, 0, 1), 'normal': (0.5, 0.5, 1, 1), 'ao': (1, 1, 1, 1)}[channel]
        return _flat('yd_ch_' + channel, lambda nt, o: (lambda e: (setattr(e.inputs['Color'], 'default_value', val), nt.links.new(e.outputs[0], o.inputs['Surface'])))(nt.nodes.new('ShaderNodeEmission')))
    nt = m.node_tree
    p2 = next(n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED')
    out = next(n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL')
    e = nt.nodes.new('ShaderNodeEmission')
    if channel == 'ao':
        ao = nt.nodes.new('ShaderNodeAmbientOcclusion'); ao.inputs['Distance'].default_value = 0.3
        nt.links.new(ao.outputs['AO'], e.inputs['Color'])
    elif channel == 'normal':
        g = nt.nodes.new('ShaderNodeNewGeometry')
        src = p2.inputs['Normal'].links[0].from_socket if p2.inputs['Normal'].is_linked else g.outputs['Normal']
        vm = nt.nodes.new('ShaderNodeVectorMath'); vm.operation = 'MULTIPLY_ADD'
        vm.inputs[1].default_value = (0.5,) * 3; vm.inputs[2].default_value = (0.5,) * 3
        nt.links.new(src, vm.inputs[0]); nt.links.new(vm.outputs[0], e.inputs['Color'])
    else:
        inp = p2.inputs[CHANNELS[channel]]
        if inp.is_linked: nt.links.new(inp.links[0].from_socket, e.inputs['Color'])
        else:
            v = inp.default_value
            e.inputs['Color'].default_value = tuple(v) if channel == 'albedo' else (v, v, v, 1)
    nt.links.new(e.outputs[0], out.inputs['Surface'])
    return m


def _override(objects, mode):
    """-> restore() ; swaps every material slot for the mode's material."""
    bpy, _, _ = _bpy()
    saved = [(o, [s.material for s in o.material_slots]) for o in objects]
    made = []
    def put(o, fn):
        if not o.material_slots: o.data.materials.append(None)
        for s in o.material_slots:
            m = fn(s.material)
            s.link = 'OBJECT' if False else s.link
            s.material = m
    if mode == 'clay':
        clay = bpy.data.materials.get('yd_clay') or _flat('yd_clay', lambda nt, o: (lambda b: (setattr(b.inputs['Base Color'], 'default_value', (0.42, 0.42, 0.42, 1)), setattr(b.inputs['Roughness'], 'default_value', 0.55), nt.links.new(b.outputs[0], o.inputs['Surface'])))(nt.nodes.new('ShaderNodeBsdfPrincipled')))
        clay.name = 'yd_clay'
        for o in objects: put(o, lambda m: clay)
    elif mode == 'wireframe':
        def wire(nt, o):
            w = nt.nodes.new('ShaderNodeWireframe'); w.use_pixel_size = True; w.inputs[0].default_value = 1.0
            mix = nt.nodes.new('ShaderNodeMix'); mix.data_type = 'RGBA'
            mix.inputs['A'].default_value = (0.55, 0.55, 0.55, 1); mix.inputs['B'].default_value = (0.02, 0.02, 0.02, 1)
            nt.links.new(w.outputs[0], mix.inputs['Factor'])
            e = nt.nodes.new('ShaderNodeEmission'); nt.links.new(mix.outputs['Result'], e.inputs['Color']); nt.links.new(e.outputs[0], o.inputs['Surface'])
        wm = bpy.data.materials.get('yd_wire') or _flat('yd_wire', wire); wm.name = 'yd_wire'
        for o in objects: put(o, lambda m: wm)
    elif mode == 'silhouette':
        sm = bpy.data.materials.get('yd_sil') or _flat('yd_sil', lambda nt, o: (lambda e: (setattr(e.inputs['Color'], 'default_value', (0, 0, 0, 1)), nt.links.new(e.outputs[0], o.inputs['Surface'])))(nt.nodes.new('ShaderNodeEmission')))
        sm.name = 'yd_sil'
        for o in objects: put(o, lambda m: sm)
    elif mode in ('albedo', 'roughness', 'metallic', 'normal', 'ao'):
        cache = {}
        def ch(m):
            k = m.name if m else None
            if k not in cache: cache[k] = _channel_copy(m, mode); made.append(cache[k])
            return cache[k]
        for o in objects: put(o, ch)
    elif mode == 'zebra':
        from .analysis import zebra_material
        z = zebra_material()
        for o in objects: put(o, lambda m: z)
    elif mode == 'curvature':
        from .analysis import curvature, curvature_material
        for o in objects: curvature(o)
        cm = curvature_material()
        for o in objects: put(o, lambda m: cm)
    def restore():
        for o, mats in saved:
            for s, m in zip(o.material_slots, mats): s.material = m
            if not mats and o.data.materials and o.data.materials[0] is None: o.data.materials.clear()
        for m in made:
            if m.users == 0: bpy.data.materials.remove(m)
    return restore


def _render(path, mode):
    bpy, _, _ = _bpy()
    sc = bpy.context.scene
    want = {'solid': ['BLENDER_WORKBENCH'], 'full': ['CYCLES'], 'material': ['BLENDER_EEVEE', 'BLENDER_EEVEE_NEXT', 'CYCLES']}.get(mode, ['BLENDER_EEVEE', 'BLENDER_EEVEE_NEXT', 'CYCLES'])
    eng = _engine(sc, want)
    if eng == 'CYCLES':
        sc.cycles.samples = 24 if mode == 'full' else 8; sc.cycles.use_denoising = mode == 'full'; sc.cycles.device = 'CPU'
    elif eng.startswith('BLENDER_EEVEE'):
        try: sc.eevee.taa_render_samples = 16
        except AttributeError: pass
    elif eng == 'BLENDER_WORKBENCH':
        sh = sc.display.shading; sh.light = 'STUDIO'; sh.color_type = 'MATERIAL'; sh.show_cavity = True
    world = sc.world
    flat_bg = mode in ('silhouette',)
    old_bg = None
    if flat_bg and world:
        bg = next(n for n in world.node_tree.nodes if n.type == 'BACKGROUND'); old_bg = tuple(bg.inputs[0].default_value); bg.inputs[0].default_value = (1, 1, 1, 1)
    sc.render.image_settings.file_format = 'PNG'; sc.render.image_settings.color_mode = 'RGB'
    sc.render.filepath = path
    sc.render.film_transparent = False
    bpy.ops.render.render(write_still=True)
    if old_bg is not None: bg.inputs[0].default_value = old_bg
    return eng


def capture(out_dir, views=('front', 'left', 'top', 'three_quarter'), modes=('clay',), frame=None, size=768, objects=None,
            prefix='', sheet=True, hide_studio_in=('silhouette',)):
    bpy, _, _ = _bpy()
    os.makedirs(out_dir, exist_ok=True)
    obs = objects or visible_meshes()
    frame = frame or frame_of(obs)
    hidden = [o for o in bpy.context.scene.objects if o.type == 'MESH' and o not in obs and o.visible_get() and not o.get('yd_studio')]
    for o in hidden: o.hide_render = True
    shots = []
    sz = (size, size) if isinstance(size, int) else tuple(size)
    try:
        for mode in modes:
            floor = bpy.data.objects.get('yd_studio_floor')
            if floor: floor.hide_render = mode in hide_studio_in
            restore = _override(obs, mode) if mode not in ('material', 'full', 'solid') else (lambda: None)
            try:
                for v in views:
                    cam = camera(v, frame, sz)
                    name = '%s%s_%s.png' % (prefix, v if isinstance(v, str) else 'dir', mode)
                    eng = _render(os.path.join(out_dir, name), mode)
                    shots.append(dict(file=name, mode=mode, engine=eng, camera=cam))
            finally:
                restore()
    finally:
        for o in hidden: o.hide_render = False
        floor = bpy.data.objects.get('yd_studio_floor')
        if floor: floor.hide_render = False
    tris = sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in obs)
    rep = dict(schema='ydcapture/1', frame=[list(frame[0]), frame[1]], objects=[o.name for o in obs], triangles=tris, shots=shots,
               blender=bpy.app.version_string)
    if sheet and shots:
        rep['sheet'] = contact_sheet(out_dir, [s['file'] for s in shots], os.path.join(out_dir, prefix + 'sheet.png'), cols=len(views))
    with open(os.path.join(out_dir, prefix + 'capture.json'), 'w') as f: json.dump(rep, f, indent=1)
    return rep


def contact_sheet(folder, files, out, cols=4, tile=384):
    bpy, _, _ = _bpy()
    imgs = []
    for f in files:
        im = bpy.data.images.load(os.path.join(folder, f), check_existing=False)
        w, h = im.size
        s = tile / max(w, h); im.scale(max(1, int(w * s)), max(1, int(h * s)))
        px = np.array(im.pixels[:], np.float32).reshape(im.size[1], im.size[0], 4)
        imgs.append(px); bpy.data.images.remove(im)
    rows = (len(imgs) + cols - 1) // cols
    canvas = np.ones((rows * tile, cols * tile, 4), np.float32)
    for i, px in enumerate(imgs):
        r, c = divmod(i, cols)
        y0 = (rows - 1 - r) * tile          # Blender images are bottom-up
        canvas[y0:y0 + px.shape[0], c * tile:c * tile + px.shape[1]] = px
    im = bpy.data.images.new('yd_sheet', cols * tile, rows * tile)
    im.pixels.foreach_set(canvas.ravel()); im.filepath_raw = out; im.file_format = 'PNG'; im.save()
    bpy.data.images.remove(im)
    return os.path.basename(out)


_exploded = {}


def exploded(collections, factor=0.5):
    bpy, Vector, _ = _bpy()
    groups = [bpy.data.collections[c] if isinstance(c, str) else c for c in collections]
    centres = {}
    for g in groups:
        pts = [o.matrix_world.translation for o in g.all_objects]
        centres[g.name] = sum(pts, Vector()) / max(len(pts), 1)
    mid = sum(centres.values(), Vector()) / max(len(centres), 1)
    for g in groups:
        off = (centres[g.name] - mid) * factor
        for o in g.all_objects:
            if o.parent is None:
                _exploded.setdefault(o.name, o.location.copy()); o.location = _exploded[o.name] + off


def restore():
    bpy, _, _ = _bpy()
    for n, loc in _exploded.items():
        if n in bpy.data.objects: bpy.data.objects[n].location = loc
    _exploded.clear()


def material_board(materials, shape='sphere', spacing=0.6, radius=0.22, at=(0, 0, 0)):
    """One object per material, in a row along x, all the same size: for side-by-side comparison renders."""
    bpy, Vector, _ = _bpy()
    import bmesh
    obs = []
    for i, m in enumerate(materials):
        me = bpy.data.meshes.new('yd_board.%d' % i); bm = bmesh.new()
        if shape == 'sphere': bmesh.ops.create_uvsphere(bm, u_segments=48, v_segments=24, radius=radius)
        elif shape == 'cylinder': bmesh.ops.create_cone(bm, cap_ends=True, segments=48, radius1=radius, radius2=radius, depth=radius * 2)
        else:
            bmesh.ops.create_cube(bm, size=radius * 2)
            bmesh.ops.bevel(bm, geom=list(bm.edges), offset=radius * 0.08, segments=3, affect='EDGES')
        bm.to_mesh(me); bm.free()
        for p in me.polygons: p.use_smooth = True
        o = bpy.data.objects.new(me.name, me); bpy.context.scene.collection.objects.link(o)
        o.location = Vector(at) + Vector((i * spacing, 0, radius))
        me.materials.append(m if not isinstance(m, str) else bpy.data.materials[m])
        obs.append(o)
    return obs
