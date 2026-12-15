# Step 3 of the portrait: hair as hairs. Run after bake.py.
#   blender -b --factory-startup -P models/portrait/groom.py -- build/portrait
# Guides grow over the head along a field of directions; the hairs between them follow the guides next to them and gather in
# clumps. Brows, stubble and lashes take their places from the photographed skin and the rims of the lids.
import bpy, os, sys
import numpy as np
from mathutils import Vector as V, noise
from mathutils.bvhtree import BVHTree
OUT = sys.argv[sys.argv.index('--') + 1]
b = np.load(os.path.join(OUT, 'baked.npz'))
P, N, T, U, ao = b['wide'], b['wide_n'], b['T'], b['U'], b['ao']
face = np.load(os.path.join(OUT, 'face.npz'))['col']
rng = np.random.default_rng(7)
unit = lambda v: v / (np.linalg.norm(v, axis=-1, keepdims=True) + 1e-20)
tree = BVHTree.FromPolygons([V(p) for p in P], [tuple(map(int, t)) for t in T])
area = np.linalg.norm(np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]]), axis=1) / 2
step = lambda a, b_, x: (lambda t: t * t * (3 - 2 * t))(np.clip((x - a) / (b_ - a), 0, 1))
def noisy(p, f, o=0.): return np.array([noise.noise(V(q * f) + V((o, o * .7, 0))) for q in p])

mid = np.array([0, .012, -.075])                  # of the skull
def around(p):
    d = unit(p - mid)
    return np.degrees(np.arctan2(np.abs(d[:, 0]), d[:, 2])), np.degrees(np.arcsin(np.clip(d[:, 1], -1, 1))), d
def above(p):
    """Degrees above the line where hair begins; ragged, with a little recession at the temples."""
    az, el, d = around(p)
    line = np.interp(az, [0, 12, 26, 38, 47, 56, 64, 71, 76, 85, 91, 98, 108, 118, 135, 155, 180], [40, 40.5, 43.5, 46, 40, 29, 19, 5, -22, -27, -12, 0, -8, -26, -40, -46, -49])
    return el - line + noisy(d, 7) * 3.2 + noisy(d, 23, 5) * 2.2

def roots(weight, n):
    """Places on the skin, so many per area as `weight` (per triangle) says."""
    w = area * weight
    i = rng.choice(len(T), n, p=w / w.sum())
    u = rng.random((n, 2)); over = u.sum(1) > 1; u[over] = 1 - u[over]
    w3 = np.stack([1 - u.sum(1), u[:, 0], u[:, 1]], 1)
    return (P[T[i]] * w3[..., None]).sum(1), unit((N[T[i]] * w3[..., None]).sum(1)), T[i, w3.argmax(1)], (U[i] * w3[..., None]).sum(1), i
centre = P[T].mean(1); centre_n = unit(N[T].mean(1))

# ---- the scalp
WHORL = np.array([0.012, 0.098, -0.135])           # where the crown turns
def field(p, n):
    """Which way hair lies: from the whorl forwards and to one side on top, down and a little back at the sides."""
    d = p - WHORL
    top = step(.040, .078, p[:, 1])
    out_ = unit(d - n * (d * n).sum(1, keepdims=True))
    spin = np.cross(n, out_)
    near = np.exp(-(np.linalg.norm(d, axis=1) / .03) ** 2)[:, None]
    front_ = step(-.035, .025, p[:, 2])[:, None]
    forward = np.array([.40, 0, 1.]) * (1 - front_) + np.array([.95, .35, .42]) * front_
    side = np.array([0, -1., -.42]) * np.ones_like(p) + np.stack([np.sign(p[:, 0]) * 0, 0 * p[:, 0], 0 * p[:, 0]], 1)
    behind = step(-.10, -.16, p[:, 2])[:, None]
    side = side * (1 - behind) + np.array([0, -1., 0]) * behind
    f = side * (1 - top[:, None]) + (forward * .75 + out_ * .35) * top[:, None]
    f = f * (1 - near) + (out_ + spin * .9) * near
    f += np.stack([noisy(p, 38, 3), noisy(p, 38, 9), noisy(p, 38, 14)], 1) * .42
    return unit(f - n * (f * n).sum(1, keepdims=True))
def length(p, over):
    az, el, _ = around(p)
    top = step(.052, .088, p[:, 1]) * step(-.17, -.10, p[:, 2])
    l = .0045 + .018 * step(-.045, .065, p[:, 1])
    l = l * (1 - top) + .040 * top
    front = top * step(-.02, .02, p[:, 2])
    l += .012 * front
    low = 1 - step(.0, .05, p[:, 1])            # a longer fade at the sides and the nape
    return l * (.16 + .84 * step(0, 8 + 16 * low, over))       # shorter towards the edge

over_t = above(centre)
bears = (centre[:, 1] > -.10) & (over_t > 0) & (np.abs(centre[:, 0]) < .10) & (ao[T].mean(1) > .35)
az_t = around(centre)[0]
uv_ = U.mean(1)
ear = (uv_[:, 0] < 1) & ((uv_[:, 0] < .10) | (uv_[:, 0] > .90)) & (uv_[:, 1] > .40) & (uv_[:, 1] < .72) & (np.abs(centre[:, 0]) > .070)
bears &= ~ear
K, GUIDES, HAIRS = 12, 6000, 70000
gp, gn, gv, _, gi = roots(bears * 1., GUIDES)
def grow(p, n, l, lift, k):
    pts = [p - n * .0006]
    way = unit(field(p, n) * (1 - lift[:, None]) + n * lift[:, None])
    q = p.copy(); h = l / (k - 1)
    for s in range(1, k):
        t = s / (k - 1)
        q = q + way * h[:, None]
        keep = .0009 + .0105 * step(.018, .05, l) * np.sqrt(t)      # longer hair rests on the hair below it
        for i in range(len(q)):
            c, cn, _, far = tree.find_nearest(V(q[i]))
            c, cn = np.array(c), np.array(cn)
            high = (q[i] - c) @ cn
            if high < keep[i]: q[i] = q[i] + cn * (keep[i] - high)
        pts.append(q.copy())
        way = unit(way * .82 + field(q, n) * .30 + np.array([0, -.10, 0]) * (l[:, None] / .04))
    return np.stack(pts, 1)
print('guides')
go = above(gp); gl = length(gp, go) * rng.uniform(.82, 1.12, GUIDES)
top_g = step(.05, .085, gp[:, 1])
guides = grow(gp, gn, gl, np.clip(.26 + .36 * top_g + .16 * step(-.02, .03, gp[:, 2]) * top_g + rng.normal(0, .06, GUIDES), .1, .85), K)

print('hairs')
hp, hn, hv, _, hi = roots(bears * np.clip(.04 + over_t / np.where(centre[:, 1] < .05, 22, 11), .04, 1), HAIRS)
def nearest(a, c, k):
    out_i, out_d = np.empty((len(a), k), int), np.empty((len(a), k))
    for s in range(0, len(a), 2000):
        dd = ((a[s:s + 2000, None] - c[None]) ** 2).sum(2)
        j = np.argpartition(dd, k, 1)[:, :k]; e = np.take_along_axis(dd, j, 1); o = e.argsort(1)
        out_i[s:s + 2000], out_d[s:s + 2000] = np.take_along_axis(j, o, 1), np.sqrt(np.take_along_axis(e, o, 1))
    return out_i, out_d
gi3, gd3 = nearest(hp, gp, 3)
w = 1 / (gd3 + 4e-4) ** 2; w /= w.sum(1, keepdims=True)
shape = guides - guides[:, :1]
t = np.linspace(0, 1, K)[None, :, None]
free = hp[:, None] - hn[:, None] * .0006 + (shape[gi3] * w[..., None, None]).sum(1) * rng.uniform(.78, 1.08, HAIRS)[:, None, None]
lead = guides[gi3[:, 0]]                           # the clump: the guide next to it
tight = rng.beta(3.2, 2.2, HAIRS)[:, None, None] * .84
loose = rng.random(HAIRS) < .07                    # some keep to themselves
tight[loose] *= .12
curve = free + (lead - free) * tight * t ** 1.25
ln = np.linalg.norm(np.diff(curve, axis=1), axis=2).sum(1)
phase = rng.uniform(0, 6.28, (HAIRS, 3)); a1, a2 = hn, unit(np.cross(hn, curve[:, -1] - curve[:, 0]))
wave = np.sin(t[..., 0] * rng.uniform(3, 7, (HAIRS, 1)) + phase[:, :1]) * (ln[:, None] * .022) * t[..., 0]
curve += a2[:, None] * wave[..., None] + a1[:, None] * (np.sin(t[..., 0] * 4.2 + phase[:, 1:2]) * ln[:, None] * .016 * t[..., 0])[..., None]
curve[loose] += (unit(rng.normal(size=(loose.sum(), 3)) + hn[loose])[:, None] * (t ** 1.6) * (ln[loose] * .20)[:, None, None])

groups = []                                        # name, points, half widths, root, seed, shade
def give(name, pts, half, root, shade):
    groups.append(dict(name=name, pts=pts.astype(np.float32), half=half.astype(np.float32), root=root.astype(np.int32), shade=shade.astype(np.float32)))
    print('  %-8s %6d hairs, %d points each' % (name, len(pts), pts.shape[1]))
tt = np.linspace(0, 1, K)
half = rng.uniform(.000036, .000052, HAIRS)[:, None] * np.interp(tt, [0, .1, .7, 1], [.8, 1, .85, .25])[None]
# How deep in the hair each point lies: crowded cells around it hide it from light.
cell = .0025
allp = curve.reshape(-1, 3)
g0 = allp.min(0) - .02; gs = np.ceil((allp.max(0) + .02 - g0) / cell).astype(int)
dens = np.zeros(gs, np.float32)
seg = (np.linalg.norm(np.diff(curve, axis=1), axis=2).mean(1))[:, None].repeat(K, 1).ravel()
ix = ((allp - g0) / cell).astype(int); np.add.at(dens, tuple(ix.T), seg * 9e-5 / cell ** 3)
for _ in range(1):
    for ax in range(3): dens = (np.roll(dens, 1, ax) + 2 * dens + np.roll(dens, -1, ax)) / 4
def light(points, dirs):
    s = np.zeros(len(points), np.float32); tr = np.zeros(len(points), np.float32)
    for d_ in dirs:
        s[:] = 0
        for k in range(1, 9):
            j = ((points + d_ * cell * k - g0) / cell).astype(int)
            ok = ((j >= 0) & (j < gs)).all(1)
            s[ok] += dens[tuple(j[ok].T)] * cell
        tr += np.exp(-1.15 * s)
    return tr / len(dirs)
sph = np.array([[x, y, z] for x in (-1, 0, 1) for y in (-.4, .4, 1) for z in (-1, 0, 1)], float); sph = unit(sph[np.linalg.norm(sph, axis=1) > .5])
shade = light(allp, sph).reshape(HAIRS, K)
skull = np.array([tree.ray_cast(V(p + n * .001), V(n), .0001)[0] is not None for p, n in zip(hp[:0], hn[:0])])
give('scalp', curve, half, hv, shade)
root_dark = np.zeros(len(P), np.float32)           # shade of the hair on the skin below
root_dark = 1 - light(P + N * .0003, unit(N[:1] * 0 + np.array([[0, 1, .3], [.7, .5, .5], [-.7, .5, .5], [0, .3, -1], [0, .2, 1]])))
cover = step(-2, 5, above(P)) * (np.abs(P[:, 0]) < .1) * (P[:, 1] > -.1)
earv = np.zeros(len(P), bool); earv[T[ear]] = True
cover[earv] = 0

# ---- what grows on the face, after the picture
lum = face.astype(np.float32).mean(2) / 255
def blur(a, r):
    for ax in (0, 1):
        for _ in range(2):
            p = np.pad(a, [(r + 1, r) if k == ax else (0, 0) for k in range(2)], 'edge').cumsum(ax, dtype=np.float64); n = p.shape[ax]
            a = ((np.take(p, range(2 * r + 1, n), ax) - np.take(p, range(0, n - 2 * r - 1), ax)) / (2 * r + 1)).astype(np.float32)
    return a
dark = np.clip(blur(lum, 60) - blur(lum, 2), 0, 1)
def look(a, uv):
    n = a.shape[0]
    return a[np.clip(((1 - uv[:, 1]) * n).astype(int), 0, n - 1), np.clip((uv[:, 0] * n).astype(int), 0, n - 1)]
onface = U[:, :, 0].mean(1) < 1
uvc = U.mean(1)
def short(name, p, n, v, way, l, half0, k, bow):
    tt = np.linspace(0, 1, k)
    pts = p[:, None] - n[:, None] * .0002 + (way[:, None] * tt[None, :, None] + bow[:, None] * (tt ** 2)[None, :, None]) * l[:, None, None]
    h = half0[:, None] * np.interp(tt, [0, .6, 1], [1, .8, .2])[None]
    give(name, pts, h, v, np.ones((len(p), k)) * .85)
eye_y = .5 * (b['eye_l'][1] + b['eye_r'][1])
zone = onface & (np.abs(centre[:, 0]) > .011) & (np.abs(centre[:, 0]) < .062) & (centre[:, 1] > eye_y + .010) & (centre[:, 1] < eye_y + .036) & (centre[:, 2] > -.02)
wb = np.where(zone, np.clip(look(blur(dark, 6), uvc) * 9 - .22, 0, 1), 0)
p, n, v, uv, _ = roots(wb * step(.011, .017, np.abs(centre[:, 0])), 950)
u = np.clip((np.abs(p[:, 0]) - .013) / .042, 0, 1); sg = np.sign(p[:, 0])
way = np.stack([sg * (.15 + .95 * u), .95 - 1.25 * u, np.zeros(len(p))], 1) + rng.normal(0, .13, (len(p), 3))
way = unit(way - n * (way * n).sum(1, keepdims=True)) + n * rng.uniform(.18, .42, (len(p), 1))
short('brow', p, n, v, unit(way), rng.uniform(.0055, .0095, len(p)) * (1 - .25 * u), rng.uniform(.000030, .000042, len(p)), 6, np.stack([sg * .25, -.28 * np.ones(len(p)), -.1 * np.ones(len(p))], 1))
jaw = onface & (centre[:, 1] < -.044) & (centre[:, 1] > -.165) & (centre[:, 2] > -.085)
ws = np.where(jaw, np.clip(look(blur(dark, 14), uvc) * 22 - .16, 0, 1), 0)
p, n, v, uv, _ = roots(ws, 16000)
way = np.array([0, -1., .1]) + np.stack([np.sign(p[:, 0]) * -.15, np.zeros(len(p)), np.zeros(len(p))], 1) + rng.normal(0, .35, (len(p), 3))
way = unit(way - n * (way * n).sum(1, keepdims=True)) + n * rng.uniform(.35, 1.1, (len(p), 1))
short('stubble', p, n, v, unit(way), rng.uniform(.0006, .0019, len(p)), rng.uniform(.000030, .000045, len(p)), 3, n * 0)
wf = onface & (centre[:, 2] > -.07) & (centre[:, 1] > -.12)
p, n, v, uv, _ = roots(wf * 1., 22000)
way = np.array([0, -1., -.1]) + np.stack([np.sign(p[:, 0]) * .5, np.zeros(len(p)), -.2 * np.ones(len(p))], 1) + rng.normal(0, .25, (len(p), 3))
way = unit(way - n * (way * n).sum(1, keepdims=True)) + n * .45
short('fuzz', p, n, v, unit(way), rng.uniform(.0009, .0026, len(p)), rng.uniform(.000009, .000014, len(p)), 4, -n * .25)

# ---- lashes, from the rims of the lids
lash_p, lash_h, lash_v = [], [], []
KL = 8
for side in 'lr':
    c = b['eye_' + side]
    s = 1 if c[0] > 0 else -1
    # The visible edge of a lid: going up or down from between the corners, the first skin before the ball.
    xs = np.linspace(-.0175, .0175, 71) + c[0]
    def first(x_, upw):
        for k in range(130):
            y_ = c[1] + upw * k * .0001
            h = tree.ray_cast(V((x_, y_, .1)), V((0, 0, -1)))[0]
            if h is not None and h[2] > c[2] + .002: return np.array(h), k
        return None, 999
    found = [(first(x_, 1), first(x_, -1)) for x_ in xs]
    ok = [a_[0] is not None and b_[0] is not None and a_[1] + b_[1] > 6 for a_, b_ in found]
    UP = np.array([f[0][0] for f, o in zip(found, ok) if o]); LOW = np.array([f[1][0] for f, o in zip(found, ok) if o])
    for upw, q, count, l0 in ((1, UP, 230, .0098), (-1, LOW, 100, .0060)):
        uq = (q[:, 0] * s); uq = (uq - uq.min()) / np.ptp(uq)
        o = uq.argsort(); q, uq = q[o], uq[o]
        if upw == 1: print('  opening %.1f by %.1f mm' % (1000 * np.ptp(UP[:, 0]), 1000 * (UP[:, 1] - LOW[:, 1]).max()))
        x = np.sort(rng.beta(1.25, 1.0, count)) * .86 + .12
        x = np.round(x * 46) / 46 * .55 + x * .45     # they stand in small groups
        r = np.stack([np.interp(x, uq, q[:, k]) for k in range(3)], 1)
        a = unit(r - c)
        r = r + a * .0003 + np.array([0, upw * .0003, 0]) + rng.normal(0, .00012, r.shape)
        fan = (x - .42)
        group = np.round(x * 46); gr = np.random.default_rng(3)
        tw = np.array([gr.normal(0, .10, 3) for _ in range(60)])[group.astype(int)]
        out_ = unit(np.stack([s * fan * 1.15, np.full(count, upw * .10), np.ones(count)], 1) + tw + rng.normal(0, .05, (count, 3)))
        bow = np.stack([s * fan * .3, np.full(count, upw * (.95 if upw > 0 else .75)), np.full(count, -.18)], 1)
        l = l0 * rng.uniform(.72, 1.08, count) * np.interp(x, [0, .25, .75, 1], [.55, .85, 1.05, .9])
        tt = np.linspace(0, 1, KL)
        lash_p.append(r[:, None] + (out_[:, None] * tt[None, :, None] + bow[:, None] * (tt ** 1.9)[None, :, None] * .62) * l[:, None, None] * .86)
        lash_h.append(rng.uniform(.000042, .000056, count)[:, None] * np.interp(tt, [0, .3, 1], [1, .9, .12])[None])
        lash_v.append(np.array([((P - q_) ** 2).sum(1).argmin() for q_ in r]))
give('lash', np.concatenate(lash_p), np.concatenate(lash_h), np.concatenate(lash_v), np.ones((sum(map(len, lash_p)), KL)))
import pickle
pickle.dump(dict(groups=groups, cover=cover, root_dark=root_dark), open(os.path.join(OUT, 'groom.pkl'), 'wb'))
