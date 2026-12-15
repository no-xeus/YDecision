# Step 5 of the portrait: everything into models/portrait.bin, as the card reads it (src/portrait.cpp).
#   python3 models/portrait/pack.py build/portrait models/portrait.bin
import pickle, struct, sys
import numpy as np
OUT, TO = sys.argv[1:3]
b = np.load(OUT + '/baked.npz'); g = pickle.load(open(OUT + '/groom.pkl', 'rb'))
# From the scan's axes to the resting body in models/skeleton.json: eyes where the other faces have them.
SCALE = .965
MOVE = np.array([.0002, 1.6945, .1225])
put = lambda p: p * SCALE + MOVE
unit = lambda v: v / (np.linalg.norm(v, axis=-1, keepdims=True) + 1e-20)
srgb = lambda c: np.where(c <= .0031308, c * 12.92, 1.055 * np.maximum(c, 1e-9) ** (1 / 2.4) - .055)
linear = lambda c: np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4).astype(np.float32)
step = lambda lo, hi, v: (lambda t: t * t * (3 - 2 * t))(np.clip((v - lo) / (hi - lo), 0, 1))

def oct_(n):                                       # unpack() in shaders/common.glsl
    n = n / np.abs(n).sum(1, keepdims=True)
    e = n[:, :2].copy(); m = n[:, 2] < 0
    e[m] = (1 - np.abs(n[m][:, [1, 0]])) * np.where(n[m][:, :2] >= 0, 1, -1)
    q = np.round(np.clip(e, -1, 1) * 32767).astype(np.int16).view(np.uint16).astype(np.uint32)
    return q[:, 0] | q[:, 1] << 16
u8 = lambda x: np.round(np.clip(x, 0, 1) * 255).astype(np.uint8)

# ---- the skin
P, N, T, U = b['wide'], b['wide_n'], b['T'], b['U']
keep = (put(P)[T][..., 1] > 1.497).all(1) & (np.abs(P[T][..., 0]) < .118).all(1)     # the rest is under the collar
T, U = T[keep], U[keep]
corner = T.ravel(); uv = U.reshape(-1, 2)
key = np.concatenate([corner[:, None].astype(np.int64), np.round(uv * 65536).astype(np.int64)], 1)
_, first, same = np.unique(key, axis=0, return_index=True, return_inverse=True)
idx = same.ravel().astype(np.uint32); v = corner[first]; uv = uv[first]
tri = idx.reshape(-1, 3)
e1, e2 = P[v][tri[:, 1]] - P[v][tri[:, 0]], P[v][tri[:, 2]] - P[v][tri[:, 0]]
d1, d2 = uv[tri[:, 1]] - uv[tri[:, 0]], uv[tri[:, 2]] - uv[tri[:, 0]]
det = d1[:, 0] * d2[:, 1] - d1[:, 1] * d2[:, 0]
tu = (e1 * d2[:, 1:2] - e2 * d1[:, 1:2]) * np.sign(det)[:, None]; tv = (e2 * d1[:, :1] - e1 * d2[:, :1]) * np.sign(det)[:, None]
tan, bit = np.zeros((len(v), 3)), np.zeros((len(v), 3))
for k in range(3): np.add.at(tan, tri[:, k], unit(tu)); np.add.at(bit, tri[:, k], unit(tv))
tan = unit(tan - N[v] * (tan * N[v]).sum(1, keepdims=True))
hand = np.sign((np.cross(N[v], tan) * bit).sum(1))
print('handedness', np.unique(hand, return_counts=True))
q = put(P[v])
# Its neck is stronger than that of the body it stands on. Below the jaw it narrows to that, or it would come through the collars.
low_ = (q[:, 1] > 1.545) & (q[:, 1] < 1.560)
ext = np.ptp(q[low_][:, [0, 2]], 0) / 2; mid = (q[low_][:, [0, 2]].max(0) + q[low_][:, [0, 2]].min(0)) / 2
print('neck', ext, mid)
for size_, axis, low, high in (((.0610, .0600), .0290, 1.560, 1.612), ((.0520, .0480), .0320, 1.520, 1.548)):
    size_, axis = np.array(size_), np.array([0, axis])
    narrow = 1 - step(low, high, q[:, 1])
    out = q[:, [0, 2]]; aim = (out - mid) * np.minimum(size_ / ext, 1) + axis
    r_ = np.hypot(*((aim - axis) / size_).T); aim = axis + (aim - axis) * np.minimum(1, 1.02 / np.maximum(r_, 1e-6))[:, None]
    q[:, [0, 2]] = out + (aim - out) * narrow[:, None]
moved = q - put(P[v])                              # the hairs there go along
HEAD_Y, NECK_Y, HEAD_Z = 1.64924, 1.55135, .04611
y = q[:, 1] + np.clip(q[:, 2] - HEAD_Z, -.05, .1) * .35                 # as weigh() in models/person.py
wh, wn = step(HEAD_Y - .045, HEAD_Y + .025, y), step(NECK_Y - .04, NECK_Y + .03, y)
MORPH = .03
pack16 = lambda d: np.round(np.clip(d * SCALE / MORPH, -1, 1) * 32767).astype(np.int16)
verts = np.zeros(len(v), np.dtype([('p', '<f4', 3), ('n', '<u4'), ('t', '<u4'), ('uv', '<f4', 2), ('blink', '<i2', 4), ('bn', '<u4'), ('mood', '<i2', 6), ('w', 'u1', 4), ('x', 'u1', 4)]))
verts['p'], verts['n'], verts['t'], verts['uv'] = q, oct_(N[v]), oct_(tan), uv
verts['blink'][:, :3] = pack16(b['shut'][v] - P[v]); verts['bn'] = oct_(b['shut_n'][v])
verts['mood'][:, :3], verts['mood'][:, 3:] = pack16(b['smile'][v]), pack16(b['brows'][v])
verts['w'] = np.stack([u8(wh), u8((1 - wh) * wn), u8(b['ao'][v]), u8(b['thin'][v] / .05)], 1)
verts['x'] = np.stack([u8(b['bend'][v] / 250), u8(g['cover'][v]), u8(g['root_dark'][v]), u8(uv[:, 0] >= 1)], 1)
whole = np.full(len(P), -1); whole[v[::-1]] = np.arange(len(v))[::-1]

# ---- the balls of the eyes: position, occlusion
ball, bt = b['ball'], b['ball_t'].astype(np.uint32)
eyes = np.zeros(len(ball) * 2, np.dtype([('p', '<f4', 3), ('ao', '<f4')]))
for k, c in enumerate((b['eye_l'], b['eye_r'])):
    s = slice(k * len(ball), (k + 1) * len(ball)); eyes['p'][s] = ball; eyes['ao'][s] = b['eye_ao'][k]
eye_i = np.concatenate([bt.ravel(), bt.ravel() + len(ball)]).astype('<u4')

# ---- pictures, squeezed to a byte for each point: BC7 (one line of colours through each block) and BC5
WEIGHT = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64], np.float32) / 64
def blocks(a):
    n, c = a.shape[0], a.shape[2]
    return a.reshape(n // 4, 4, n // 4, 4, c).transpose(0, 2, 1, 3, 4).reshape(-1, 16, c).astype(np.float32)
def bc7(a):
    """Mode 6: ends of 7 bits and a shared lowest one, 16 steps between them."""
    out = []
    B = blocks(a)
    for s in range(0, len(B), 131072):
        x = B[s:s + 131072]
        m = x.mean(1, keepdims=True); d = x - m
        C = np.einsum('nij,nik->njk', d, d)
        ax = np.ptp(x, 1) + 1e-3
        for _ in range(6): ax = np.einsum('njk,nk->nj', C, ax) + 1e-6; ax /= np.linalg.norm(ax, axis=1, keepdims=True)
        t = np.einsum('nij,nj->ni', d, ax)
        e = [m[:, 0] + ax * t.min(1, keepdims=True), m[:, 0] + ax * t.max(1, keepdims=True)]
        best = None
        for p0 in (0, 1):
            for p1 in (0, 1):
                q0 = np.clip(np.round((e[0] - p0) / 2), 0, 127); q1 = np.clip(np.round((e[1] - p1) / 2), 0, 127)
                a0, a1 = q0 * 2 + p0, q1 * 2 + p1
                way = a1 - a0; l = (way * way).sum(1, keepdims=True) + 1e-6
                u = np.clip(np.einsum('nij,nj->ni', x - a0[:, None], way) / l, 0, 1)
                i = np.clip(np.searchsorted((WEIGHT[1:] + WEIGHT[:-1]) / 2, u), 0, 15)
                r = a0[:, None] + way[:, None] * WEIGHT[i][..., None]
                err = ((r - x) ** 2).sum((1, 2))
                new = (err, q0, q1, np.full(len(x), p0), np.full(len(x), p1), i)
                if best is None: best = list(new)
                else:
                    w = err < best[0]
                    for k in range(6): best[k] = np.where(w.reshape(-1, *[1] * (new[k].ndim - 1)), new[k], best[k])
        _, q0, q1, p0, p1, i = best
        turn = i[:, 0] >= 8                        # the first index has only three bits
        q0, q1 = np.where(turn[:, None], q1, q0).astype(np.uint64), np.where(turn[:, None], q0, q1).astype(np.uint64)
        p0, p1 = np.where(turn, p1, p0).astype(np.uint64), np.where(turn, p0, p1).astype(np.uint64)
        i = np.where(turn[:, None], 15 - i, i).astype(np.uint64)
        lo, hi = np.full(len(x), 64, np.uint64), np.zeros(len(x), np.uint64)
        at = 7
        for c in range(4):
            for q_ in (q0, q1): lo |= q_[:, c] << np.uint64(at); at += 7
        lo |= p0 << np.uint64(63); hi |= p1; at = 1
        for k in range(16): hi |= i[:, k] << np.uint64(at); at += 3 if k == 0 else 4
        out.append(np.stack([lo, hi], 1).tobytes())
    return b''.join(out)
def bc4(x):
    r0, r1 = x.max(1), x.min(1)
    flat = r0 == r1
    t = (r0[:, None] - x) / np.maximum(r0 - r1, 1)[:, None] * 7
    k = np.round(t).astype(np.uint64)
    code = np.where(k == 0, 0, np.where(k == 7, 1, k + 1)).astype(np.uint64); code[flat] = 0
    w = r0.astype(np.uint64) | r1.astype(np.uint64) << np.uint64(8)
    for i in range(16): w |= code[:, i] << np.uint64(16 + 3 * i)
    return w
def bc5(a):
    B = np.round(blocks(a)); return np.stack([bc4(B[..., 0]), bc4(B[..., 1])], 1).tobytes()
half = lambda a: (a[::2, ::2] + a[1::2, ::2] + a[::2, 1::2] + a[1::2, 1::2]) / 4
pictures = []
def add(fmt, a, code, prepare):
    data, n, levels = b'', a.shape[0], 0
    a = a.astype(np.float32)
    while a.shape[0] >= 4: data += code(prepare(a)); a = half(a); levels += 1
    pictures.append((fmt, n, levels, data)); print('  picture %d, %.1f MB' % (n, len(data) / 1e6))
to8 = lambda a: np.round(np.clip(a, 0, 1) * 255)
colour = lambda a: to8(np.concatenate([srgb(a[..., :3]), a[..., 3:]], 2))
def slopes(a): n = np.concatenate([a, np.sqrt(np.clip(1 - (a ** 2).sum(2, keepdims=True), 0, 1))], 2); return to8(unit(n)[..., :2] * .5 + .5)
BC7_SRGB, BC7, BC5 = 146, 145, 141                 # numbers of Vulkan's formats
cheek = None
for name in ('face', 'back'):
    d = np.load(OUT + '/%s.npz' % name)
    c = linear(d['col'].astype(np.float32) / 255); G = d['G']; n = d['n']; pore = d['pore']
    size = c.shape[0]; k = size // G.shape[0]
    big = lambda a: np.repeat(np.repeat(a, k, 0), k, 1)
    X, Y, Z = [G[..., i] for i in range(3)]
    ball_ = lambda x, y, z, r: np.exp(-(((np.abs(X) - x) ** 2 + (Y - y) ** 2 + (Z - z) ** 2) / r ** 2))
    tone = np.ones_like(X); rough = np.full_like(X, .50)
    if name == 'face':
        # Between the brows a little less, so there are two of them.
        m = big(np.exp(-(X / .0085) ** 4) * np.exp(-((Y - .018) / .012) ** 4) * (Z > -.02))[..., None]
        s = c.reshape(size // 64, 64, size // 64, 64, 3).mean((1, 3)); bright = np.percentile(c[int(.20 * size):int(.24 * size), int(.47 * size):int(.53 * size)].reshape(-1, 3), 70, 0)
        c = c * (1 - .72 * m) + np.maximum(c, bright * .94) * .72 * m
        pick = (np.abs(np.abs(X) - .042) < .008) & (np.abs(Y + .030) < .008) & (Z > -.03)
        cheek = np.median(c[::k, ::k][pick], 0); print('cheek', cheek)
        # Oil where glands are: nose, brow, chin; drier cheeks. Lips wet.
        rough += -.13 * ball_(0, -.036, .050, .020) - .09 * ball_(.012, -.052, .035, .012) - .07 * ball_(0, .045, .025, .034) - .05 * ball_(0, -.107, .02, .016) + .03 * ball_(.05, -.06, -.01, .025) - .06 * ball_(.031, .004, .012, .012)
    red = c[..., 0] / (c[..., 1] + .02)
    lip = np.zeros((size, size), np.float32)
    if name == 'face':
        near = np.exp(-(np.maximum(np.abs(X) - .020, 0) / .006) ** 2) * np.exp(-((Y + .0720) / .0135) ** 4) * (Z > -.0)
        lip = big(near.astype(np.float32)) * step(1.75, 2.5, red)
        print('lips', float((lip > .5).mean()))
    R = np.clip(big(rough) - .15 * lip + np.clip(-pore / .00010, -.3, 1.) * .12, .22, .9)
    cavity = np.clip(1 - np.clip(-pore / .00012, 0, 1) * .55, 0, 1)
    # The photographs were lit brightly and the beard came out violet. Fair skin reflects about .56 .35 .26 (linear).
    if name == 'face': balance = np.array([.565, .345, .262], np.float32) / cheek; LIP = lip[::4, ::4]
    c = c * balance
    c[..., 2] = np.minimum(c[..., 2], c[..., 1] * .80)
    dark = step(.75, .35, c[..., 1] / .345) if name == 'face' else 0
    if name == 'face':                             # the beard only: lips and the corners of the eyes are meant to be red
        beard = big(step(-.030, -.045, Y).astype(np.float32)) * (1 - np.clip(lip * 4, 0, 1)) * dark
        c[..., 0] = c[..., 0] * (1 - beard) + np.minimum(c[..., 0], c[..., 1] * 1.70) * beard
    a = np.concatenate([c, np.ones((size, size, 1), np.float32)], 2)
    add(BC7_SRGB, a, bc7, colour)
    add(BC5, n, bc5, slopes)
    h = half(np.stack([R, cavity, lip, np.ones_like(R)], 2).astype(np.float32))
    add(BC7, h, bc7, to8)
    del a, c, h, R, cavity
add(BC7_SRGB, np.load(OUT + '/eye.npy'), bc7, colour)

# ---- the hairs: points in 16 bits within a box
low = put(np.min([G['pts'].reshape(-1, 3).min(0) for G in g['groups']], 0)) - .001
box = (put(np.max([G['pts'].reshape(-1, 3).max(0) for G in g['groups']], 0)) + .001 - low).max()
points, strands, groups = [], [], []
rng = np.random.default_rng(1)
np_, ns = 0, 0
for G in g['groups']:
    on = whole[G['root']] >= 0
    if G['name'] in ('stubble', 'fuzz'):           # none on the lips
        w = uv[whole[G['root']]]; n_ = len(LIP)
        on &= ~((w[:, 0] < 1) & (LIP[np.clip(((1 - w[:, 1]) * n_).astype(int), 0, n_ - 1), np.clip((w[:, 0] % 1 * n_).astype(int), 0, n_ - 1)] > .15))
    pts, half, root, shade = G['pts'][on], G['half'][on], G['root'][on], G['shade'][on]
    n, k = pts.shape[:2]
    r = np.zeros(n * k, np.dtype([('p', '<u2', 3), ('half', 'u1'), ('shade', 'u1')]))
    r['p'] = np.round(np.clip(((put(pts) + moved[whole[root]][:, None]).reshape(-1, 3) - low) / box, 0, 1) * 65535); r['half'] = u8(half.ravel() * SCALE / .0001); r['shade'] = u8(shade.ravel())
    s = np.zeros(n, np.dtype([('root', '<u4'), ('seed', '<u4')])); s['root'] = whole[root]; s['seed'] = rng.integers(0, 2 ** 32, n, dtype=np.uint32)
    groups.append(struct.pack('<16s4I', G['name'].encode(), ns, n, k, np_)); points.append(r.tobytes()); strands.append(s.tobytes())
    ns += n; np_ += n * k
print('%d vertices, %d triangles, %d hairs, %d points' % (len(verts), len(tri), ns, np_))

head = struct.pack('<8I', 0x54525059, len(verts), len(idx), len(eyes), len(eye_i), ns, np_, len(groups) << 16 | len(pictures))
head += struct.pack('<3f', *(cheek * balance)) + struct.pack('<4f', *low, box) + struct.pack('<4f', *put(b['eye_l']), .0160 * SCALE) + struct.pack('<4f', *put(b['eye_r']), 6.05e-3 * SCALE) + struct.pack('<f', MORPH)
body = [verts.tobytes(), idx.astype('<u4').tobytes(), eyes.tobytes(), eye_i.tobytes(), b''.join(strands), b''.join(points)]
head += b''.join(groups) + b''.join(struct.pack('<4I', f, n, l, len(x)) for f, n, l, x in pictures)
with open(TO, 'wb') as f:
    f.write(head)
    for x in body + [p[3] for p in pictures]: f.write(x)
print(TO, f'{sum(map(len, body + [p[3] for p in pictures])) / 1e6:.1f} MB', 'vertex', verts.dtype.itemsize)
