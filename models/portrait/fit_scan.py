# Step 1 of the portrait: lays the face topology of USC-ICT FaceKit (MIT) over the head scan by Lee Perry-Smith (CC BY 3.0).
#   blender -b --factory-startup -P models/portrait/fit_scan.py -- build/sources build/portrait
# The scan has its eyes closed, so the fit is made with the kit's blink, and the lids then open with the skin of the scan on them.
import bpy, os, sys
import numpy as np
from mathutils import Vector as V
from mathutils.bvhtree import BVHTree

SRC, OUT = sys.argv[sys.argv.index('--') + 1:][:2]
KIT = os.path.join(SRC, 'ict/repo/FaceXModel')

def obj(path, only_points=False):
    v, vt, f, ft, mats = [], [], [], [], []
    for l in open(path, errors='ignore'):
        if l.startswith('v '): v.append([float(x) for x in l.split()[1:4]])
        elif only_points: continue
        elif l.startswith('vt '): vt.append([float(x) for x in l.split()[1:3]])
        elif l.startswith('usemtl'): mats.append((len(f), l.split()[1]))
        elif l.startswith('f '):
            c = [q.split('/') for q in l.split()[1:]]
            f.append([int(q[0]) - 1 for q in c]); ft.append([int(q[1]) - 1 for q in c])
    return np.array(v), np.array(vt), f, ft, mats

def triangles(f): return np.array([[q[0], q[i], q[i + 1]] for q in f for i in range(1, len(q) - 1)])

scan, scan_uv, sf, sft, _ = obj(os.path.join(SRC, 'lpshq/x/head.OBJ'))
st, stt = triangles(sf), triangles(sft)
tree = BVHTree.FromPolygons([V(p) for p in scan], [tuple(map(int, t)) for t in st])
face_n = np.cross(scan[st[:, 1]] - scan[st[:, 0]], scan[st[:, 2]] - scan[st[:, 0]])
face_n /= np.linalg.norm(face_n, axis=1, keepdims=True) + 1e-20
sn = np.zeros_like(scan)
for k in range(3): np.add.at(sn, st[:, k], face_n)
sn /= np.linalg.norm(sn, axis=1, keepdims=True) + 1e-20

kit, kit_uv, kf, kft, mats = obj(os.path.join(KIT, 'generic_neutral_mesh.obj'))
cache = os.path.join(OUT, 'modes.npy')
if not os.path.exists(cache):
    np.save(cache, np.stack([obj(os.path.join(KIT, 'identity%03d.obj' % i), True)[0] - kit for i in range(100)]).astype(np.float32))
modes = np.load(cache)
shape = lambda n: obj(os.path.join(KIT, n + '.obj'), True)[0] - kit
blink = shape('eyeBlink_L') + shape('eyeBlink_R')
base = kit + blink

HEAD = 11248                                       # face, then back of head and neck; sockets and mouth follow
kt = triangles([q for q in kf if max(q) < HEAD])
def normals(P):
    n = np.cross(P[kt[:, 1]] - P[kt[:, 0]], P[kt[:, 2]] - P[kt[:, 0]])
    N = np.zeros((HEAD, 3))
    for k in range(3): np.add.at(N, kt[:, k], n)
    return N / (np.linalg.norm(N, axis=1, keepdims=True) + 1e-20)

# Landmarks, read off a front view of the scan, 1500 points for 0.2 m. Numbers as in the kit's README.
MULTI = [1225,1888,1052,367,1719,1722,2199,1447,966,3661,4390,3927,3924,2608,3272,4088,3443,268,493,1914,2044,1401,3615,4240,4114,2734,2509,978,4527,4942,4857,1140,2075,1147,4269,3360,1507,1542,1537,1528,1518,1511,3742,3751,3756,3721,3725,3732,5708,5695,2081,0,4275,6200,6213,6346,6461,5518,5957,5841,5702,5711,5533,6216,6207,6470,5517,5966]
seen = {36: (385, 277), 37: (455, 297), 38: (540, 291), 39: (626, 256), 42: (882, 262), 43: (965, 290), 44: (1045, 296), 45: (1113, 281), 48: (600, 779), 54: (922, 770),
        62: (750, 754), 66: (750, 757), 51: (750, 706), 50: (712, 697), 52: (790, 697), 57: (752, 826), 33: (747, 592), 31: (652, 588), 35: (862, 588), 30: (750, 490), 27: (745, 225), 8: (755, 1098)}
def at(px, py):
    hit = tree.ray_cast(V(((px - 750) / 7500, -0.07 - (py - 750) / 7500, 1)), V((0, 0, -1)))[0]
    return np.array(hit)
marks = [(MULTI[k], at(*p)) for k, p in seen.items()]
of = np.zeros((HEAD, 2))                             # where a point lies on the face's chart; ears are at its sides
for q, r in zip(kf, kft):
    if max(q) < 9409: of[q] = kit_uv[r]
ear = np.flatnonzero(((of[:, 0] < 0.09) | (of[:, 0] > 0.91)) & (of[:, 1] > 0.42) & (of[:, 1] < 0.70) & (np.arange(HEAD) < 9409) & (np.abs(kit[:HEAD, 0]) > 7.2))
print('ears', len(ear), kit[ear].min(0), kit[ear].max(0))
for side, top, low in ((-1, (101, 199), (178, 674)), (1, (1410, 192), (1325, 675))):
    e = ear[np.sign(kit[ear, 0]) == side]
    marks += [(e[kit[e, 1].argmax()], at(*top)), (e[kit[e, 1].argmin()], at(*low))]
mi, mp = np.array([m[0] for m in marks]), np.array([m[1] for m in marks])

def similarity(a, b, w):
    w = w / w.sum()
    ca, cb = w @ a, w @ b
    U, S, Vt = np.linalg.svd((b - cb).T @ ((a - ca) * w[:, None]))
    D = np.diag([1, 1, np.sign(np.linalg.det(U @ Vt))])
    R = U @ D @ Vt
    s = (S * np.diag(D)).sum() / (w @ ((a - ca) ** 2).sum(1))
    return s, R, cb - s * R @ ca

# All in the kit's axes and centimetres: the scan comes to the kit, so the modes keep their meaning.
c = np.zeros(100)
spread = np.sqrt((modes[:, :HEAD] ** 2).sum(2).mean(1))
s, R, t = similarity(base[mi], mp, np.ones(len(mi)))
for round_ in range(6):                            # landmarks alone
    A = np.concatenate([modes[:, mi].reshape(100, -1).T])
    b = ((mp - t) @ R / s - base[mi]).reshape(-1)
    c = np.linalg.solve(A.T @ A + 0.6 * np.eye(100) * len(mi) * 0.02, A.T @ b)
    s, R, t = similarity((base + np.tensordot(c, modes, 1))[mi], mp, np.ones(len(mi)))
print('landmarks off by %.2f mm, scale %.5f' % (1000 * np.linalg.norm(s * (base + np.tensordot(c, modes, 1))[mi] @ R.T + t - mp, axis=1).mean(), s))

def closest(P, N, far):
    """For each point of the fit in the scan's frame: the nearest place on the scan that looks the same way."""
    Q, ok, tri = P.copy(), np.zeros(len(P), bool), np.full(len(P), -1)
    for i in range(len(P)):
        h, n, k, d = tree.find_nearest(V(P[i]), far)
        if h is None: continue
        n = face_n[k]
        if N[i] @ n < 0.55: continue
        Q[i], ok[i], tri[i] = h, True, k
    return Q, ok, tri

# Only where the scan is trustworthy: not inside lips and nostrils, and not the cut edge of the chest.
free = np.ones(HEAD)
for r in range(25):
    P = base + np.tensordot(c, modes, 1)
    W = s * P[:HEAD] @ R.T + t
    Q, ok, _ = closest(W, normals(P) @ R.T, 0.03 if r < 8 else 0.012)
    ok &= W[:, 1] > -0.235
    i = np.flatnonzero(ok)[::2]
    n = normals(P)[i]                              # along the normal only, so the surface may slide
    goal = (Q[i] - t) @ R / s
    A = np.einsum('mij,ij->im', modes[:, i], n)
    b = ((goal - base[i]) * n).sum(1)
    M = modes[:, mi].reshape(100, -1).T
    mb = ((mp - t) @ R / s - base[mi]).reshape(-1)
    k = 12.0
    c = np.linalg.solve(A.T @ A + k * M.T @ M + np.eye(100) * len(i) * 4e-4, A.T @ b + k * M.T @ mb)
    P = base + np.tensordot(c, modes, 1)
    s, R, t = similarity(np.vstack([P[i], P[mi]]), np.vstack([Q[i], mp]), np.r_[np.ones(len(i)), np.full(len(mi), k)])
    if r % 8 == 0 or r == 24: print('round %d: %.2f mm, %d points, scale %.5f' % (r, 1000 * np.abs((((W[i] - Q[i]) @ R) * n).sum(1)).mean(), len(i), s))

# Then freely, held together by smoothness.
edges = np.unique(np.sort(np.vstack([kt[:, [0, 1]], kt[:, [1, 2]], kt[:, [2, 0]]]), 1), axis=0)
P0 = base + np.tensordot(c, modes, 1)
every = s * P0 @ R.T + t
# The modes know little of ears. A bend through the landmarks brings those and the lids to their place first.
K = lambda a, b: np.linalg.norm(a[:, None] - b[None], axis=2)
src = every[mi]
n_ = len(mi)
top = np.hstack([K(src, src) - 1e-3 * np.eye(n_), np.ones((n_, 1)), src])
sol = np.linalg.solve(np.vstack([top, np.hstack([np.ones((1, n_)), np.zeros((1, 4))]), np.hstack([src.T, np.zeros((3, 4))])]), np.vstack([mp - src, np.zeros((4, 3))]))
def bend(x): return x + K(x, src) @ sol[:n_] + sol[n_] + x @ sol[n_ + 1:]
# Below the jaw nothing holds it, so it fades out there.
fade = np.clip((every[:, 1] + 0.19) / 0.05, 0, 1)[:, None]
warped = bend(every) * fade + every * (1 - fade)
def eye(to, frm, out):                             # eyes move and grow with their lids, but stay round
    for (a, b), (o, i), lids in (((21451, 23021), (45, 42), range(42, 48)), ((23021, 24591), (36, 39), range(36, 42))):
        if frm[a:b, 0].mean() * frm[MULTI[o], 0] < 0: a, b = (23021, 24591) if a == 21451 else (21451, 23021)
        near = [MULTI[k] for k in lids]
        g = np.linalg.norm(to[MULTI[o]] - to[MULTI[i]]) / np.linalg.norm(frm[MULTI[o]] - frm[MULTI[i]])
        m = frm[a:b].mean(0)
        out[a:b] = (frm[a:b] - m) * g + m + (to[near] - frm[near]).mean(0)
        print('eye: %.3f times as large, %.1f mm across' % (g, 1000 * np.ptp(out[a:b, 1])))
eye(warped, every, warped)
every = warped
W0 = every[:HEAD].copy()
# Face and back of the head only meet in places: tie points that coincide.
key = np.round(kit[:HEAD], 3)
_, first, same = np.unique(key, axis=0, return_index=True, return_inverse=True)
twins = np.stack([np.arange(HEAD), first[same.ravel()]], 1)
twins = twins[twins[:, 0] != twins[:, 1]]
print('twins', len(twins), 'edges', len(edges))
E = np.vstack([edges, twins]); ew = np.r_[np.ones(len(edges)), np.full(len(twins), 50.)]
def lap(x):
    d = (x[E[:, 0]] - x[E[:, 1]]) * ew[:, None]
    y = np.zeros_like(x)
    np.add.at(y, E[:, 0], d), np.add.at(y, E[:, 1], -d)
    return y
D = np.zeros((HEAD, 3))
mark_w = np.zeros(HEAD); mark_to = np.zeros((HEAD, 3))
mark_w[mi], mark_to[mi] = 3, mp
for r, stiff in enumerate([60, 60, 30, 15, 8, 4, 2, 2, 1, 1]):
    W = W0 + D
    n = normals(W)
    Q, ok, _ = closest(W, n, 0.008)
    ok &= W0[:, 1] > -0.25
    w = ok * np.exp(-(np.linalg.norm(Q - W, axis=1) / 0.006) ** 2)
    total = w + mark_w
    rhs = (Q - W0) * w[:, None] + (mark_to - W0) * mark_w[:, None]
    f = lambda x: x * total[:, None] + stiff * lap(x) + 1e-4 * x
    x = D.copy(); res = rhs - f(x); p = res.copy(); rr = (res ** 2).sum()
    for _ in range(400):
        Ap = f(p); a = rr / (p * Ap).sum()
        x += a * p; res -= a * Ap
        new = (res ** 2).sum()
        if new < 1e-14: break
        p = res + p * new / rr; rr = new
    D = x
    if r in (0, 5, 9): print('free %d: %.3f mm left on %d points, moved %.2f mm' % (r, 1000 * np.linalg.norm(Q - W, axis=1)[ok].mean(), ok.sum(), 1000 * np.linalg.norm(D, axis=1).mean()))

# What is inside follows the skin next to it: eyes as a whole, so they stay round; lashes, tear line and gums softly.
full = np.zeros_like(every); full[:HEAD] = D
def drag(i, wide):
    for a in range(0, len(i), 400):
        j = i[a:a + 400]
        d = np.linalg.norm(every[j][:, None] - W0[None], axis=2)
        w = np.exp(-(d / wide) ** 2) + 1e-30
        full[j] = (w @ D) / w.sum(1, keepdims=True)
drag(np.arange(HEAD, 21451), 0.006)
drag(np.arange(24591, 26719), 0.0025)
now = every.copy(); now[:HEAD] = W0 + D
eye(now, every, now)
full[21451:24591] = (now - every)[21451:24591]
closed = every + full
opened = closed - s * blink @ R.T
np.savez(os.path.join(OUT, 'fitted.npz'), closed=closed, opened=opened, blink=s * blink @ R.T, s=s, R=R, t=t, c=c, uv=kit_uv,
         scan=scan, scan_n=sn, scan_uv=scan_uv, st=st, stt=stt)
np.save(os.path.join(OUT, 'faces.npy'), np.array([kf, kft, mats], dtype=object), allow_pickle=True)
for name, P in (('closed', closed), ('open', opened)):
    with open(os.path.join(OUT, name + '.obj'), 'w') as o:
        for p in P: o.write('v %.6f %.6f %.6f\n' % tuple(p))
        for q in kf:
            if max(q) < HEAD or 21451 <= min(q) < 23021 or 23021 <= min(q) < 24591: o.write('f ' + ' '.join(str(i + 1) for i in q) + '\n')
