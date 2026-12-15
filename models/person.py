# Builds the living half of the person and writes models/person.bin, which models/body.py puts together with the machine parts:
#   blender -b -P models/person.py            then  blender -b --factory-startup -P models/body.py
# Needs the MPFB add-on with its system asset pack (MakeHuman, CC0). The body belongs to the skeleton in models/skeleton.json.
# Faces, hair and clothes follow the design guide (README, "The person"): faces at the top, clothes in models/clothes.py.
import bpy, bmesh, json, math, os, pickle, random, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.dont_write_bytecode = True
from mathutils import Vector as V, Matrix, noise
from mathutils.bvhtree import BVHTree
import addon_utils
addon_utils.enable('bl_ext.user_default.mpfb', default_set=False)
from bl_ext.user_default.mpfb.services.humanservice import HumanService
from bl_ext.user_default.mpfb.services.targetservice import TargetService
from bl_ext.user_default.mpfb.services.locationservice import LocationService

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = LocationService.get_user_data()
TARGETS = LocationService.get_mpfb_data('targets')
SKEL = json.load(open(os.path.join(HERE, 'skeleton.json')))
BONES = ['pelvis', 'spine_01', 'spine_02', 'spine_03', 'neck_01', 'head', 'clavicle_l', 'upperarm_l', 'lowerarm_l', 'hand_l', 'clavicle_r', 'upperarm_r', 'lowerarm_r', 'hand_r',
         'thigh_l', 'calf_l', 'foot_l', 'ball_l', 'thigh_r', 'calf_r', 'foot_r', 'ball_r']
at = lambda b: np.array(SKEL[b]['at'])

# The body whose skeleton the recordings are fitted to. Changing it means fitting them again (tools/fit_motion.py on `main`).
BODY = {'gender': 1.0, 'age': 0.54, 'muscle': 0.68, 'weight': 0.47, 'proportions': 0.7, 'height': 0.5, 'cupsize': 0.5, 'firmness': 0.5, 'race': {'asian': 0.0, 'caucasian': 1.0, 'african': 0.0}}
# Faces of our own: what they are made from, then what makes each of them somebody. 'l-' stands for both sides unless a side is named.
FACES = {
    'Adisa': dict(macro=dict(gender=0.12, age=0.60, muscle=0.55, weight=0.48, race={'asian': 0.22, 'caucasian': 0.20, 'african': 0.58}), skin='middleage_african_female', light=(1.10, 1.50, 1.75),
                  shape={'cheek/l-cheek-bones-incr': 0.45, 'chin/chin-jaw-drop-decr': 0.25, 'nose/nose-scale-horiz-decr': 0.2, 'nose/nose-hump-incr': 0.25, 'eyes/l-eye-eyefold-down': 0.25,
                         'eyebrows/eyebrows-trans-down': 0.2, 'chin/chin-width-incr': 0.2, 'asym/asym-mouth-2-l': 0.25, 'asym/asym-brown-1-r': 0.3}, hair='tied', hue=(0.030, 0.019, 0.014)),
    'Maren': dict(macro=dict(gender=0.10, age=0.90, muscle=0.45, weight=0.40, race={'asian': 0.15, 'caucasian': 0.80, 'african': 0.05}), skin='old_caucasian_female', light=0.92,
                  shape={'nose/nose-hump-incr': 0.5, 'nose/nose-scale-vert-incr': 0.3, 'chin/chin-prominent-incr': 0.35, 'cheek/l-cheek-volume-decr': 0.35, 'mouth/mouth-scale-horiz-incr': 0.3,
                         'eyes/l-eye-bag-incr': 0.3, 'asym/asym-mouth-1-r': 0.35, 'asym/asym-eye-2-l': 0.3}, hair='curls', hue=(0.46, 0.44, 0.43)),
    'Teodor': dict(macro=dict(gender=0.98, age=0.76, muscle=0.75, weight=0.66, race={'asian': 0.30, 'caucasian': 0.60, 'african': 0.10}), skin='middleage_caucasian_male', light=0.72,
                  shape={'chin/chin-width-incr': 0.5, 'eyebrows/eyebrows-trans-forward': 0.5, 'nose/nose-scale-horiz-incr': 0.4, 'nose/nose-curve-convex': 0.3, 'head/head-square': 0.4,
                         'neck/neck-scale-horiz-incr': 0.4, 'asym/asym-nose-1-l': 0.4, 'ears/l-ear-wing-incr': 0.4}, hair='cropped', hue=(0.20, 0.17, 0.15)),
}

# As in models/body.py and shaders/suit.frag.
SKIN, HAIR, FABRIC, LEATHER, EYE = 15, 16, 17, 18, 19

flip = lambda a: np.stack([a[..., 0], a[..., 2], -a[..., 1]], -1)     # Blender's axes to ours: y up, facing +z
srgb = lambda c: np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)

def tidy():
    for o in list(bpy.data.objects): bpy.data.objects.remove(o, do_unlink=True)

def tall(o):
    g = o.vertex_groups['body'].index
    zs = [v.co.z for v in o.evaluated_get(bpy.context.evaluated_depsgraph_get()).data.vertices if any(x.group == g for x in v.groups)]
    return max(zs) - min(zs)

def human(macro, height, shape={}):
    look = dict(BODY, **macro)
    low, high = 0.1, 0.9
    for _ in range(9):                                        # the slider is not in metres
        look['height'] = (low + high) / 2
        o = HumanService.create_human(macro_detail_dict=look, feet_on_ground=False)
        low, high = (look['height'], high) if tall(o) < height else (low, look['height'])
        bpy.data.objects.remove(o, do_unlink=True)
    o = HumanService.create_human(macro_detail_dict=look, feet_on_ground=True)
    for name, w in shape.items():
        kind, _, what = name.partition('/')
        for n in ([what] + (['r' + what[1:]] if what.startswith('l-') else [])):
            path = os.path.join(TARGETS, kind, n + '.target.gz')
            if not os.path.exists(path):
                near = [f for f in os.listdir(os.path.join(TARGETS, kind)) if f[:8] == n[:8]]
                raise SystemExit('no target %s; there are %s' % (n, near))
            TargetService.load_target(o, path, weight=w, name=n)
    rig = HumanService.add_builtin_rig(o, 'game_engine')
    return o, rig

def settle(o):
    bpy.context.view_layer.objects.active = o
    if o.data.shape_keys:
        o.shape_key_add(name='now', from_mix=True)
        for k in list(o.data.shape_keys.key_blocks)[:-1]: o.shape_key_remove(k)
        o.shape_key_remove(o.data.shape_keys.key_blocks[0])
    for m in list(o.modifiers): o.modifiers.remove(m)

def joints(rig): return {b.name: flip(np.array(rig.matrix_world @ b.head_local)) for b in rig.data.bones}

def picture(path, size=2048):
    im = bpy.data.images.load(path)
    if im.size[0] != size: im.scale(size, size)
    a = np.empty(size * size * 4, np.float32)
    im.pixels.foreach_get(a)
    bpy.data.images.remove(im)
    return a.reshape(size, size, 4)

def look_up(pic, uv):
    n = pic.shape[0]
    x, y = np.clip(uv[:, 0] % 1 * n - 0.5, 0, n - 1.001), np.clip(uv[:, 1] % 1 * n - 0.5, 0, n - 1.001)
    i, j = x.astype(int), y.astype(int)
    u, v = (x - i)[:, None], (y - j)[:, None]
    return (pic[j, i] * (1 - u) + pic[j, i + 1] * u) * (1 - v) + (pic[j + 1, i] * (1 - u) + pic[j + 1, i + 1] * u) * v

class Cut:
    """Some surface as triangles: P points, N normals (one per point), T triangles, C a colour per corner, W shares per point and bone."""
    def __init__(s, P, N, T, C, W): s.P, s.N, s.T, s.C, s.W = P, N, T, C, W
    def keep(s, on): return Cut(s.P, s.N, s.T[on], s.C[on], s.W)
    def mid(s): return s.P[s.T].mean(1)

def grab(o, pic=None, level=1, only=None, bones=BONES):
    """The object as it is once made finer; what `only` (a vertex group) leaves out goes."""
    if level:
        m = o.modifiers.new('fine', 'SUBSURF')
        m.levels = m.render_levels = level
    bpy.context.view_layer.update()
    me = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    me.calc_loop_triangles()
    n = len(me.vertices)
    P, N = np.empty(n * 3), np.empty(n * 3)
    me.vertices.foreach_get('co', P), me.vertices.foreach_get('normal', N)
    names = {g.index: g.name for g in o.vertex_groups}
    W, on = np.zeros((n, len(bones))), np.ones(n, bool) if only is None else np.zeros(n, bool)
    where = {b: i for i, b in enumerate(bones)}
    for v in me.vertices:
        for g in v.groups:
            name = names[g.group]
            if name == only and g.weight > 0.5: on[v.index] = True
            if name in where: W[v.index, where[name]] += g.weight
            elif len(bones) == len(BONES) and name.split('_')[0] in ('thumb', 'index', 'middle', 'ring', 'pinky') and name[-2:] in ('_l', '_r'): W[v.index, where['hand' + name[-2:]]] += g.weight
    t = len(me.loop_triangles)
    T, L = np.empty(t * 3, int), np.empty(t * 3, int)
    me.loop_triangles.foreach_get('vertices', T), me.loop_triangles.foreach_get('loops', L)
    C = np.ones((t * 3, 4), np.float32)
    if pic is not None:
        uv = np.empty(len(me.loops) * 2)
        me.uv_layers[0].data.foreach_get('uv', uv)
        C = look_up(pic, uv.reshape(-1, 2)[L])
    T = T.reshape(-1, 3)
    c = Cut(flip(P.reshape(-1, 3)), flip(N.reshape(-1, 3)), T, C.reshape(-1, 3, 4), W / np.maximum(W.sum(1, keepdims=True), 1e-9))
    return c.keep(on[T].all(1))

def closed_hands(o, rig):
    """Bends the fingers as round a stick, like those in models/body.py: for each point of `o`, where it goes (our axes)."""
    J = joints(rig)
    n = len(o.data.vertices)
    P = np.empty(n * 3)
    o.data.vertices.foreach_get('co', P)
    P = flip(P.reshape(-1, 3))
    names = {g.index: g.name for g in o.vertex_groups}
    move = {}
    for s in ('_l', '_r'):
        wr = J['hand' + s]
        unit = lambda v: v / np.linalg.norm(v)
        along = unit(J['middle_01' + s] - wr)
        across = J['index_01' + s] - J['pinky_01' + s]
        across = unit(across - along * along.dot(across))
        back = np.cross(across, along)
        if back[1] < 0: back = -back
        for f, curl in (('index', 21), ('middle', 24), ('ring', 26), ('pinky', 28), ('thumb', 12)):
            axis = unit(across * 0.4 + back * 0.6 - along * 0.2) if f == 'thumb' else across
            if (np.array(Matrix.Rotation(0.3, 3, V(axis))) @ along).dot(back) > 0: axis = -axis
            q = [J['%s_01%s' % (f, s)]]
            for i in (1, 2, 3):
                b = '%s_0%d%s' % (f, i, s)
                R = np.array(Matrix.Rotation(math.radians(curl * i), 3, V(axis)))
                move[b] = (R, q[-1] - R @ J[b])
                if i < 3: q.append(q[-1] + R @ (J['%s_0%d%s' % (f, i + 1, s)] - J[b]))
    Q = P.copy()
    for v in o.data.vertices:
        ws = [(names[g.group], g.weight) for g in v.groups if g.weight > 0]
        mine = [(b, w) for b, w in ws if b in move]
        if not mine: continue
        rest = sum(w for b, w in ws if b in SKEL and b not in move)
        total = rest + sum(w for _, w in mine)
        Q[v.index] = (P[v.index] * rest + sum(w * (move[b][0] @ P[v.index] + move[b][1]) for b, w in mine)) / total
    back_again = np.stack([Q[:, 0], -Q[:, 2], Q[:, 1]], -1)
    o.data.vertices.foreach_set('co', back_again.ravel())
    o.data.update()

pieces = []                      # dicts: name, mat, P, N (per corner), C (per corner), W (per corner), a rank for what lies on top
def give(name, mat, cut, colour=None, gloss=None):
    """Hands a surface over. Colours are kept as the eye sees them (sRGB); their fourth value says how the stuff is worn or how wet it is."""
    C = cut.C.copy() if colour is None else np.broadcast_to(np.array([*colour, 1.0]), (*cut.T.shape, 4)).copy()
    if gloss is not None: C[..., 3] = gloss if np.isscalar(gloss) else gloss[cut.T]
    pieces.append(dict(name=name, mat=mat, P=cut.P[cut.T], N=cut.N[cut.T], C=C, W=cut.W[cut.T]))
    print('  %-22s %6d triangles' % (name, len(cut.T)))

def tubes(paths, sides=5):
    """Many thin things at once. paths: (points, half widths, half thicknesses, the way the broad side looks, colour, colour at the tip)"""
    P, N, T, C = [], [], [], []
    n = 0
    for pts, wide, thick, face, c0, c1 in paths:
        pts = np.asarray(pts)
        d = np.gradient(pts, axis=0)
        d /= np.linalg.norm(d, axis=1, keepdims=True) + 1e-12
        f = np.asarray(face) - d * (np.asarray(face) * d).sum(1, keepdims=True)
        f /= np.linalg.norm(f, axis=1, keepdims=True) + 1e-12
        s = np.cross(d, f)
        a = np.arange(sides) * math.tau / sides + 0.3
        k = len(pts)
        ca, sa = np.cos(a)[None, :, None], np.sin(a)[None, :, None]
        w, h = np.asarray(wide)[:, None, None], np.asarray(thick)[:, None, None]
        P.append((pts[:, None] + s[:, None] * ca * w + f[:, None] * sa * h).reshape(-1, 3))
        m = s[:, None] * ca / np.maximum(w, 1e-5) + f[:, None] * sa / np.maximum(h, 1e-5)
        N.append((m / np.linalg.norm(m, axis=2, keepdims=True)).reshape(-1, 3))
        i, j = np.meshgrid(np.arange(k - 1), np.arange(sides), indexing='ij')
        q = np.stack([i * sides + j, i * sides + (j + 1) % sides, (i + 1) * sides + (j + 1) % sides, (i + 1) * sides + j], -1).reshape(-1, 4)
        t = np.concatenate([q[:, [0, 1, 2]], q[:, [0, 2, 3]]])
        T.append(t + n)
        n += k * sides
        mix = np.linspace(0, 1, k)[:, None, None]
        C.append(np.broadcast_to(np.array(c0) * (1 - mix) + np.array(c1) * mix, (k, sides, 3)).reshape(-1, 3))
    P, N, T, C = map(np.concatenate, (P, N, T, C))
    # Outwards: the normals say which way round.
    g = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
    wrong = (g * N[T].sum(1)).sum(1) < 0
    T[wrong] = T[wrong][:, [0, 2, 1]]
    return Cut(P, N, T, np.concatenate([C, np.ones((len(C), 1))], 1)[T], None)
encode = lambda c: np.where(np.asarray(c) <= 0.0031308, np.asarray(c) * 12.92, 1.055 * np.asarray(c, float) ** (1 / 2.4) - 0.055)

def read(name): exec(compile(open(os.path.join(HERE, name)).read(), name, 'exec'), globals())
read('hair.py')

def face(name, who):
    print(name)
    tidy()
    rng = np.random.default_rng(sum(map(ord, name)))
    o, rig = human(who['macro'], 1.74, who['shape'])
    J = joints(rig)
    eyes = HumanService.add_mhclo_asset(os.path.join(DATA, 'eyes', 'high-poly', 'high-poly.mhclo'), o, asset_type='Eyes', subdiv_levels=0, material_type='GAMEENGINE')
    lashes = HumanService.add_mhclo_asset(os.path.join(DATA, 'eyelashes', 'eyelashes01', 'eyelashes01.mhclo'), o, asset_type='Eyelashes', subdiv_levels=0, material_type='GAMEENGINE')
    for x in (o, eyes, lashes): settle(x)
    skin = os.path.join(DATA, 'skins', who['skin'])
    pic = picture(next(os.path.normpath(os.path.join(skin, l.split()[1])) for l in open(os.path.join(skin, who['skin'] + '.mhmat')) if l.startswith('diffuseTexture')))
    # The head comes to where our own sits on its neck; below, it follows our neck down into the collar.
    shift = at('head') - J['head']
    c = grab(o, pic, 2, 'body')
    c.P = c.P + shift
    low = at('neck_01')[1] - 0.045
    c = c.keep((c.P[c.T][..., 1] > low).all(1) & (np.abs(c.P[c.T][..., 0]) < 0.115).all(1))
    def weigh(P):                                              # only neck and head; the head is rigid from the jaw up
        W = np.zeros((len(P), len(BONES)))
        y = P[:, 1] + np.clip(P[:, 2] - at('head')[2], -0.05, 0.1) * 0.35
        step = lambda a, b: (lambda t: t * t * (3 - 2 * t))(np.clip((y - a) / (b - a), 0, 1))
        h, n = step(at('head')[1] - 0.045, at('head')[1] + 0.025), step(at('neck_01')[1] - 0.04, at('neck_01')[1] + 0.03)
        W[:, BONES.index('head')], W[:, BONES.index('neck_01')], W[:, BONES.index('spine_03')] = h, (1 - h) * n, (1 - h) * (1 - n)
        return W
    c.W = weigh(c.P)
    rgb = srgb(c.C[..., :3]) * who['light']
    ball = np.array([0, (eyes_at := grab(eyes, None, 0).P + shift)[:, 1].mean(), eyes_at[:, 2].mean()])
    m, side = c.mid(), np.abs(c.mid()[:, 0])                    # below the eye and above the mouth, whose inside is red
    there = (side > 0.032) & (side < 0.050) & (m[:, 1] < ball[1] - 0.024) & (m[:, 1] > ball[1] - 0.042) & (m[:, 2] > ball[2] - 0.035)
    cheek = np.median(rgb[there].reshape(-1, 3), 0)
    print('cheek', there.sum(), cheek)
    # Skin keeps only what differs from the cheek; the game multiplies by the complexion, so hands match the face.
    tones[name] = cheek
    rel = np.clip(rgb / cheek * 0.5, 0, 1)
    e = grab(eyes, picture(os.path.join(DATA, 'eyes', 'materials', 'brown_eye.png')), 1)
    e = e.keep(e.C[..., 3].mean(1) > 0.5)                       # not the clear shell over the iris
    e.P = e.P + shift
    look = e.P[np.unique(e.T)]
    look = np.array([0, look[:, 1].mean(), look[:, 2].mean()])  # between the eyes
    scalp = grow(name, who, c, rng, weigh, look)                # hair; how much of it shades each point of the skin
    rel = rel * (1 - 0.72 * scalp[c.T][..., None] * (1 if who['hue'][0] < 0.1 else 0.45))
    c.C = np.concatenate([np.sqrt(np.clip(rel, 0, 1)), np.ones((*rel.shape[:2], 1))], -1)
    lips(c)
    give('Head:' + name, SKIN, c)
    e.W = weigh(e.P)
    give('Head:' + name, EYE, e)
    l = grab(lashes, picture(os.path.join(DATA, 'eyelashes', 'eyelashes01', 'eyelashes01.png')), 3)
    l = l.keep(l.C[..., 3].mean(1) > 0.42)
    l.P, l.W = l.P + shift, weigh(l.P + shift)
    give('Head:' + name, HAIR, l, encode((0.012, 0.010, 0.009)))

def lips(c):
    """Lips and the rims of the eyes are wetter: redder than the cheek next to them."""
    r, g = c.C[..., 0], c.C[..., 1]
    c.C[..., 3] = np.clip(1 - (r / np.maximum(g, 0.05) - 1.04) * 2.2, 0.35, 1)

tones = {}
def body():
    print('body')
    tidy()
    o, rig = human({}, 1.80)
    J = joints(rig)
    worst = max(np.abs(J[b] - at(b)).max() for b in SKEL if b in J)
    print('  furthest joint from skeleton.json: %.4f m' % worst)
    if worst > 0.004: raise SystemExit('this is not the body the recordings are fitted to')
    settle(o)
    closed_hands(o, rig)
    skin = os.path.join(DATA, 'skins', 'young_caucasian_male')
    pic = picture(os.path.join(skin, 'young_lightskinned_male_diffuse.png'))
    c = grab(o, pic, 2, 'body')
    rgb = srgb(c.C[..., :3])
    i = [BONES.index(b) for b in ('lowerarm_l', 'lowerarm_r')]
    usual = np.median(rgb[(c.W[c.T][..., i].sum(-1) > 0.9).all(1)].reshape(-1, 3), 0)
    rel = np.clip(rgb / usual, 0, 2) * 0.5
    c.C = np.concatenate([np.sqrt(np.clip(rel, 0, 1)), np.ones((*rel.shape[:2], 1))], -1)
    return c

# Which part of the body a point belongs to, as the slots in models/body.py.
def parts(c):
    W = c.W[c.T].mean(1)
    main = W.argmax(1)
    of = {'pelvis': 'Pelvis', 'spine_01': 'Waist', 'spine_02': 'Waist', 'spine_03': 'Torso', 'neck_01': 'Neck', 'head': None}
    for s, S in (('_l', 'L'), ('_r', 'R')):
        of.update({'clavicle' + s: 'Torso', 'upperarm' + s: 'UpperArm' + S, 'lowerarm' + s: 'Forearm' + S, 'hand' + s: 'Hand' + S, 'thigh' + s: 'Thigh' + S, 'calf' + s: 'Shin' + S, 'foot' + s: None, 'ball' + s: None})
    return np.array([of[BONES[m]] or '' for m in main])

if __name__ == '__main__':
    want = sys.argv[sys.argv.index('--') + 1:] if '--' in sys.argv else []
    full = body()
    which = parts(full)
    for p in sorted(set(which) - {'', 'Neck'}):
        c = full.keep(which == p)
        if p in ('Torso', 'Waist', 'Pelvis'):                  # a close-fitting base below everything: shirt and shorts
            low = c.P[c.T][..., 1].max(1) < np.interp(c.mid()[:, 2], [-0.05, 0.08], [1.492, 1.452])
            give(p + ':human', SKIN, c.keep(~low)) if (~low).any() else None
            on = Cut(c.P + c.N * 0.0035, c.N, c.T[low], c.C[low], c.W)
            give(p + ':human', FABRIC, on, encode((0.46, 0.43, 0.37) if p != 'Pelvis' else (0.03, 0.033, 0.04)))
        else: give(p + ':human', SKIN, c)
    if 'clothes' not in want:
        for n, w in FACES.items(): face(n, w)
    if 'faces' not in want:
        read('clothes.py')
    pickle.dump(dict(pieces=[{k: (v.astype(np.float32) if isinstance(v, np.ndarray) else v) for k, v in p.items()} for p in pieces], tones={k: list(map(float, v)) for k, v in tones.items()}),
                open(os.environ.get('PERSON_OUT', os.path.join(HERE, 'person.bin')), 'wb'), protocol=4)
