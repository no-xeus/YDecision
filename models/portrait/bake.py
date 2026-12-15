# Step 2 of the portrait: mesh and pictures. Run after fit_scan.py.
#   blender -b --factory-startup -P models/portrait/bake.py -- build/sources build/portrait
# The face and the back of the head have a chart each. Every point of a chart looks up the nearest place on the scan while the
# eyes are closed, so lids, brows and stubble keep the photographed skin.
import bpy, os, sys
import numpy as np
from mathutils import Vector as V
from mathutils.bvhtree import BVHTree
SRC, OUT = sys.argv[sys.argv.index('--') + 1:][:2]
d = np.load(os.path.join(OUT, 'fitted.npz'))
kf, kft, mats = np.load(os.path.join(OUT, 'faces.npy'), allow_pickle=True)
HEAD, DEEP = 11248, 0.02                          # DEEP: metres of the scan for the whole range of its displacement
unit = lambda v: v / (np.linalg.norm(v, axis=-1, keepdims=True) + 1e-20)

def raw(path, fmt, dtype, n, c):
    import subprocess
    b = subprocess.check_output(['ffmpeg', '-loglevel', 'error', '-i', path, '-pix_fmt', fmt, '-f', 'rawvideo', '-'])
    return np.frombuffer(b, dtype).reshape(n, n, c)
def sample(pic, uv):
    n = pic.shape[0]
    x, y = np.clip(uv[..., 0] * n - .5, 0, n - 1.001), np.clip((1 - uv[..., 1]) * n - .5, 0, n - 1.001)
    i, j = x.astype(np.int32), y.astype(np.int32)
    a, b = (x - i)[..., None].astype(np.float32), (y - j)[..., None].astype(np.float32)
    return (pic[j, i] * (1 - a) + pic[j, i + 1] * a) * (1 - b) + (pic[j + 1, i] * (1 - a) + pic[j + 1, i + 1] * a) * b
def blur(a, s):                                   # three boxes, close to a bell
    r = max(1, int(round(s * 1.1)))
    for axis in (0, 1):
        for _ in range(3):
            p = np.pad(a, [(r + 1, r) if k == axis else (0, 0) for k in range(a.ndim)], 'edge').cumsum(axis, dtype=np.float64)
            n = p.shape[axis]
            a = ((np.take(p, range(2 * r + 1, n), axis) - np.take(p, range(0, n - 2 * r - 1), axis)) / (2 * r + 1)).astype(np.float32)
    return a

def finer(P, faces, corners, uv, level):
    """Catmull-Clark, through Blender. Points, normals, triangles and the place on the chart for each corner."""
    me = bpy.data.meshes.new('m')
    me.from_pydata(P.tolist(), [], faces)
    layer = me.uv_layers.new(name='uv')
    layer.data.foreach_set('uv', np.concatenate([uv[q] for q in corners]).astype(np.float32).ravel())
    o = bpy.data.objects.new('o', me)
    bpy.context.scene.collection.objects.link(o)
    m = o.modifiers.new('s', 'SUBSURF'); m.levels = m.render_levels = level
    bpy.context.view_layer.update()
    e = o.evaluated_get(bpy.context.evaluated_depsgraph_get()).to_mesh()
    e.calc_loop_triangles()
    n = len(e.vertices)
    Q, N = np.empty(n * 3, np.float32), np.empty(n * 3, np.float32)
    e.vertices.foreach_get('co', Q); e.vertices.foreach_get('normal', N)
    T, L = np.empty(len(e.loop_triangles) * 3, np.int32), np.empty(len(e.loop_triangles) * 3, np.int32)
    e.loop_triangles.foreach_get('vertices', T); e.loop_triangles.foreach_get('loops', L)
    U = np.empty(len(e.loops) * 2, np.float32)
    e.uv_layers[0].data.foreach_get('uv', U)
    r = Q.reshape(-1, 3), N.reshape(-1, 3), T.reshape(-1, 3), U.reshape(-1, 2)[L].reshape(-1, 3, 2)
    bpy.data.objects.remove(o)
    return r

print('scan')
disp = raw(os.path.join(SRC, 'lpshq/x/bump.png'), 'gray16le', '<u2', 6000, 1).astype(np.float32) / 65535
albedo = raw(os.path.join(SRC, 'lpshq/x/lambertian.jpg'), 'rgb24', np.uint8, 4096, 3)
scan_f, scan_c = [], []
v, vt = [], []
for l in open(os.path.join(SRC, 'lpshq/x/head.OBJ'), errors='ignore'):
    if l.startswith('f '):
        c = [q.split('/') for q in l.split()[1:]]
        scan_f.append([int(q[0]) - 1 for q in c]); scan_c.append([int(q[1]) - 1 for q in c])
S, SN, ST, SU = finer(d['scan'], scan_f, scan_c, d['scan_uv'], 2)
tree = BVHTree.FromPolygons([V(p) for p in S], [tuple(map(int, t)) for t in ST])
sfn = unit(np.cross(S[ST[:, 1]] - S[ST[:, 0]], S[ST[:, 2]] - S[ST[:, 0]]))

def bary(P, A, B, C):
    a, b, c = B - A, C - A, P - A
    d00, d01, d11, d20, d21 = (a * a).sum(1), (a * b).sum(1), (b * b).sum(1), (c * a).sum(1), (c * b).sum(1)
    k = 1 / (d00 * d11 - d01 * d01 + 1e-30)
    v_, w_ = (d11 * d20 - d01 * d21) * k, (d00 * d21 - d01 * d20) * k
    w = np.clip(np.stack([1 - v_ - w_, v_, w_], 1), 0, 1)
    return w / w.sum(1, keepdims=True)
def onto(P, N):
    """The nearest place of the scan facing the same way: point, normal, chart, whether it is close."""
    hit, tri = P.copy(), np.zeros(len(P), int)
    for i in range(len(P)):
        h, n, k, far = tree.find_nearest(V(P[i]))
        if N[i] @ sfn[k] < 0.3:                   # a thin lid or lip: look only along the normal
            for way in (1, -1):
                r = tree.ray_cast(V(P[i]), V(N[i] * way), 0.004)
                if r[0] is not None and N[i] @ sfn[r[2]] > 0.3: h, k = r[0], r[2]; break
        hit[i], tri[i] = h, k
    w = bary(hit, S[ST[tri, 0]], S[ST[tri, 1]], S[ST[tri, 2]])
    return hit, unit((SN[ST[tri]] * w[..., None]).sum(1)), (SU[tri] * w[..., None]).sum(1), tri

# ---- the mesh
skin = [i for i, q in enumerate(kf) if max(q) < HEAD]
F, C = [kf[i] for i in skin], [kft[i] for i in skin]
back = np.array([max(q) >= 9409 and min(q) >= 9409 for q in F])
print('mesh')
shut, shut_n, T, U = finer(d['closed'][:HEAD], F, C, d['uv'], 1)
wide, wide_n, _, _ = finer(d['opened'][:HEAD], F, C, d['uv'], 1)
hit, hn, _, _ = onto(shut, shut_n)
off = ((hit - shut) * shut_n).sum(1)
good = (np.linalg.norm(hit - shut, axis=1) < 0.0015) & ((hn * shut_n).sum(1) > 0.8)
off = np.where(good, off, 0)
E = np.unique(np.sort(np.vstack([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]]), 1), axis=0)
deg = np.bincount(E.ravel(), minlength=len(shut))
for _ in range(2): off = 0.5 * off + 0.5 * (np.bincount(E[:, 0], off[E[:, 1]], len(shut)) + np.bincount(E[:, 1], off[E[:, 0]], len(shut))) / np.maximum(deg, 1)
shut, wide = shut + shut_n * off[:, None], wide + wide_n * off[:, None]
def normals(P):
    n = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
    N = np.zeros_like(P)
    for k in range(3): np.add.at(N, T[:, k], n)
    return unit(N)
shut_n, wide_n = normals(shut), normals(wide)
# Expressions as ways for each point, from the kit. The scan's own face is the neutral one.
KIT = os.path.join(SRC, 'ict/repo/FaceXModel')
def points(name): return np.array([[float(x) for x in l.split()[1:4]] for l in open(os.path.join(KIT, name + '.obj')) if l.startswith('v ')])
neutral = points('generic_neutral_mesh')
moods = {}
for mood, names in (('smile', ['mouthSmile_L', 'mouthSmile_R', 'cheekSquint_L', 'cheekSquint_R']), ('brows', ['browInnerUp_L', 'browInnerUp_R', 'browOuterUp_L', 'browOuterUp_R'])):
    way = d['s'] * sum(points(n) - neutral for n in names) @ d['R'].T
    plain, _, _, _ = finer(d['opened'][:HEAD], F, C, d['uv'], 1)
    moods[mood] = finer(d['opened'][:HEAD] + way[:HEAD], F, C, d['uv'], 1)[0] - plain
print('  %d triangles, %.3f mm from the scan' % (len(T), 1000 * np.abs(off)[good].mean()))

# ---- the pictures
def chart(which, size, tiles):
    """Nearest scan place for each point of a chart, on a coarser grid first."""
    grid = 1024
    t = T[which]; u = U[which] - [tiles, 0]
    flat = np.concatenate([u.reshape(-1, 2), np.zeros((len(u) * 3, 1))], 1)
    ub = BVHTree.FromPolygons([V(p) for p in flat], [(3 * i, 3 * i + 1, 3 * i + 2) for i in range(len(u))])
    y, x = np.mgrid[0:grid, 0:grid]
    at = np.stack([(x.ravel() + .5) / grid, 1 - (y.ravel() + .5) / grid], 1)
    q, tri = np.zeros((len(at), 3)), np.zeros(len(at), int)
    for i, (a, b) in enumerate(at):
        h, _, k, _ = ub.find_nearest(V((a, b, 0)))
        q[i], tri[i] = h, k
    w = bary(q, flat[3 * tri], flat[3 * tri + 1], flat[3 * tri + 2])
    P = (shut[t[tri]] * w[..., None]).sum(1); N = unit((shut_n[t[tri]] * w[..., None]).sum(1))
    _, _, suv, _ = onto(P, N)
    G = P.reshape(grid, grid, 3)
    # Metres for one step across the chart, for true slopes.
    du, dv = np.linalg.norm(np.gradient(G, axis=1), axis=2) * grid, np.linalg.norm(np.gradient(G, axis=0), axis=2) * grid
    du, dv = np.maximum(blur(du.astype(np.float32), 2), .02), np.maximum(blur(dv.astype(np.float32), 2), .02)
    suv = suv.reshape(grid, grid, 2).astype(np.float32)
    # Finer, without mixing across the seam of the scan's own chart.
    f = (np.arange(size) + .5) * grid / size - .5
    i0 = np.clip(np.floor(f).astype(int), 0, grid - 2); fr = np.clip(f - i0, 0, 1).astype(np.float32)
    big = np.empty((size, size, 2), np.float32)
    for row in range(0, size, 256):
        j, jf = i0[row:row + 256], fr[row:row + 256][:, None, None]
        c = [suv[j][:, i0], suv[j][:, i0 + 1], suv[j + 1][:, i0], suv[j + 1][:, i0 + 1]]
        r = (c[0] * (1 - fr[None, :, None]) + c[1] * fr[None, :, None]) * (1 - jf) + (c[2] * (1 - fr[None, :, None]) + c[3] * fr[None, :, None]) * jf
        jump = np.max([np.abs(c[0] - k).max(2) for k in c[1:]], 0) > .02
        near = np.where((jf < .5), np.where(fr[None, :, None] < .5, c[0], c[1]), np.where(fr[None, :, None] < .5, c[2], c[3]))
        r[jump] = near[jump]
        big[row:row + 256] = r
    up = lambda a: sample(a[..., None], np.stack(np.meshgrid((np.arange(size) + .5) / size, 1 - (np.arange(size) + .5) / size), -1))[..., 0]
    return big, up(du), up(dv), G
out = {}
for name, which, size, tile in (('face', ~np.repeat(False, len(T)) & (U[:, :, 0].mean(1) < 1), 4096, 0), ('back', U[:, :, 0].mean(1) >= 1, 2048, 1)):
    print(name)
    big, du, dv, G = chart(np.flatnonzero(which), size, tile)
    col = np.empty((size, size, 3), np.float32); h = np.empty((size, size), np.float32)
    for r in range(0, size, 256):
        col[r:r + 256] = sample(albedo, big[r:r + 256]); h[r:r + 256] = sample(disp, big[r:r + 256])[..., 0]
    h = (h - .5406) * DEEP
    # What is wider than about a centimetre is in the mesh already.
    texel = float(np.median(du)) / size
    low = blur(h, .0045 / texel)
    h = h - low
    sx = np.gradient(h, axis=1) * size / du; sy = -np.gradient(h, axis=0) * size / dv
    n = unit(np.stack([-sx, -sy, np.ones_like(h)], -1))
    pore = h - blur(h, .0006 / texel)             # how deep in a pore or a crease
    print('  %.3f mm a texel, slope %.3f, pores %.4f mm' % (texel * 1000, float(np.hypot(sx, sy).mean()), 1000 * float(pore.std())))
    out[name] = (col, n[..., :2].astype(np.float32), h, pore, G)

# ---- light that reaches the skin: rays to all sides, lids open
print('occlusion')
solid = BVHTree.FromPolygons([V(p) for p in wide], [tuple(map(int, t)) for t in T])
k = np.arange(64) + .5
ph, ct = k * 2.399963, np.sqrt(1 - k / 64)          # more of them along the normal, as dull light counts
st = np.sqrt(1 - ct * ct)
rays = np.stack([st * np.cos(ph), st * np.sin(ph), ct], 1)
def open_(P, N, tree_, far=.25, lift=.0004):
    a = np.zeros(len(P), np.float32)
    for i in range(len(P)):
        n = N[i]; s = unit(np.cross(n, [0, 1, 0.1] if abs(n[1]) < .9 else [1, 0, 0])); b = np.cross(n, s)
        o = V(P[i] + n * lift)
        hits = sum(tree_.ray_cast(o, V(r[0] * s + r[1] * b + r[2] * n), far)[0] is not None for r in rays)
        a[i] = 1 - hits / len(rays)
    return a
ao = open_(wide, wide_n, solid)
# How thin it is behind the surface: ears, nostrils, lids let light through.
thin = np.full(len(wide), .05, np.float32)
for i in range(len(wide)):
    r = solid.ray_cast(V(wide[i] - wide_n[i] * .0004), V(-wide_n[i]), .05)
    if r[0] is not None: thin[i] = r[3]
# How bent: light bleeds further round a nose than a forehead.
bend = np.zeros(len(wide)); cnt = np.zeros(len(wide))
e0, e1 = E[:, 0], E[:, 1]
k_ = np.linalg.norm(wide_n[e1] - wide_n[e0], axis=1) / (np.linalg.norm(wide[e1] - wide[e0], axis=1) + 1e-9)
for a in (e0, e1): np.add.at(bend, a, k_); np.add.at(cnt, a, 1)
bend = bend / np.maximum(cnt, 1)
for _ in range(3): bend = (bend + (np.bincount(e0, bend[e1], len(wide)) + np.bincount(e1, bend[e0], len(wide))) / np.maximum(deg, 1)) / 2

# ---- eyes: a ball on which the lids rest, a clear bulge before it
rim = np.zeros((0, 3)); eyes = []
from collections import Counter
count = Counter(tuple(sorted(e)) for q in F for e in zip(q, q[1:] + q[:1]))
edge = np.array(sorted({v_ for e, n in count.items() if n == 1 for v_ in e}))
for a, b in ((21451, 23021), (23021, 24591)):
    m = d['opened'][a:b].mean(0)
    near = edge[(np.linalg.norm(d['opened'][edge] - m, axis=1) < .03) & (d['opened'][edge][:, 2] > m[2])]
    P = np.vstack([d['opened'][near], d['closed'][near]])
    r, c = .0160, m.copy()
    for _ in range(60):
        v_ = P - c; l = np.linalg.norm(v_, axis=1)
        step = np.linalg.lstsq(np.hstack([-(v_ / l[:, None])]), -(l - r - .0002), rcond=None)[0]
        c = c + step * .7
    print('  eye', c.round(4), 'lids off the ball by %.2f mm' % (1000 * np.abs(np.linalg.norm(P - c, axis=1) - r).mean()))
    eyes.append((c, near))
# The balls as meshes, finest before the pupil, each point with the light the lids leave it.
rings, spokes = 72, 96
th = np.concatenate([np.linspace(0, .62, 48), np.linspace(.62, 1.9, rings - 47)[1:]])
ball = [[0, 0, 1]] + [[np.sin(t) * np.cos(p), np.sin(t) * np.sin(p), np.cos(t)] for t in th[1:] for p in np.arange(spokes) * 2 * np.pi / spokes]
ball = np.array(ball)
bt = [[0, 1 + k, 1 + (k + 1) % spokes] for k in range(spokes)]
for r in range(len(th) - 2):
    a = 1 + r * spokes
    for k in range(spokes):
        n_ = (k + 1) % spokes
        bt += [[a + k, a + spokes + k, a + spokes + n_], [a + k, a + spokes + n_, a + n_]]
bt = np.array(bt)
eye_ao = [open_((c + ball * .0160).astype(float), ball, solid, .06, .0003) for c, _ in eyes]
np.savez(os.path.join(OUT, 'baked.npz'), ball=ball, ball_t=bt, eye_ao=np.array(eye_ao), smile=moods['smile'], brows=moods['brows'], wide=wide, wide_n=wide_n, shut=shut, shut_n=shut_n, T=T, U=U, ao=ao, thin=thin, bend=bend,
         eye_l=eyes[0][0], eye_r=eyes[1][0], rim_l=d['opened'][eyes[0][1]], rim_r=d['opened'][eyes[1][1]], rim_ls=d['closed'][eyes[0][1]], rim_rs=d['closed'][eyes[1][1]])
for name, (col, n, h, pore, G) in out.items():
    np.savez(os.path.join(OUT, name + '.npz'), col=np.clip(col + .5, 0, 255).astype(np.uint8), n=n, h=h, pore=pore, G=G.astype(np.float32))
print('done')
