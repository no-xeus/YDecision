# Hair for models/person.py, as locks of some hairs each that grow out of the head. Read by that script, not run on its own.

def flow(p, way, tree, high):
    """One step along the head: p moves by `way`, kept `high` over the skin."""
    q = p + way
    hit, n, _, _ = tree.find_nearest(V(q))
    hit, n = np.array(hit), np.array(n)
    if n.dot(q - hit) < 0: n = n if n.dot(p - hit) > 0 else n
    return hit + n * high, n

def hairline(d):
    """d: directions from the middle of the head. How far above the line where hair begins, in degrees."""
    az = np.degrees(np.arctan2(np.abs(d[:, 0]), d[:, 2]))
    el = np.degrees(np.arcsin(np.clip(d[:, 1], -1, 1)))
    line = np.interp(az, [0, 22, 42, 56, 68, 80, 96, 112, 130, 155, 180], [36, 36, 34, 24, 6, 2, 14, -4, -26, -36, -38])
    return el - line

def grow(name, who, c, rng, weigh, eyes):
    used = np.unique(c.T)
    P, N = c.P, c.N
    mid = eyes + np.array([0, 0.012, -0.078])                  # of the skull
    nose = P[used][np.abs(P[used][:, 0]) < 0.01]
    nose = nose[nose[:, 2].argmax()]
    print('  eyes %s, tip of the nose %s' % (eyes.round(3), nose.round(3)))
    tree = BVHTree.FromPolygons([V(p) for p in P], [tuple(map(int, t)) for t in c.T])
    d = (P - mid) / np.linalg.norm(P - mid, axis=1, keepdims=True)
    rag = np.array([noise.noise(V(x * 9)) for x in d]) * 3.5
    over = hairline(d) + rag
    over[np.linalg.norm(P - mid, axis=1) > 0.17] = -99
    hue = np.array(who['hue'])
    style = who['hair']
    # Roots: spread evenly over the triangles that bear hair.
    def roots(n, on):
        t = c.T[on]
        a = np.linalg.norm(np.cross(P[t[:, 1]] - P[t[:, 0]], P[t[:, 2]] - P[t[:, 0]]), axis=1)
        i = rng.choice(len(t), n, p=a / a.sum())
        u = rng.random((n, 2))
        u[u.sum(1) > 1] = 1 - u[u.sum(1) > 1]
        x = P[t[i, 0]] + (P[t[i, 1]] - P[t[i, 0]]) * u[:, :1] + (P[t[i, 2]] - P[t[i, 0]]) * u[:, 1:]
        n_ = N[t[i]].mean(1)
        return x, n_ / np.linalg.norm(n_, axis=1, keepdims=True), over[t[i]].mean(1)
    bears = (over[c.T] > 0).all(1)
    strands = []
    tint = lambda k=0.22: hue * float(np.exp(rng.normal(0, k)))
    put = lambda pts, w, h, face, c0, c1=None: strands.append((pts, w, h, face, encode(np.clip(c0, 0, 1)), encode(np.clip(c0 if c1 is None else c1, 0, 1))))

    if style == 'tied':                                        # combed back into a knot at the nape
        knot = mid + np.array([0, -0.014, -0.107])
        x, n, o = roots(2500, bears)
        for p, m, ov in zip(x, n, o):
            high = 0.0015 + 0.0055 * min(ov / 25, 1) * rng.uniform(0.55, 1.1)
            pts, face = [p - m * 0.001], [m]
            q = p
            for s in range(15):
                to = knot + np.array([0, 0.018, 0.03]) - q
                far = np.linalg.norm(to)
                if far < 0.016: break
                side = np.array([0, 0.55 * max(0, 1 - s / 5), 0]) * (1 if abs(p[0]) > 0.04 else 0)   # up first at the temples
                way = to / far + side + np.array([0, 0, -0.5]) * max(0, 1 - s / 4)
                way /= np.linalg.norm(way)
                q, m = flow(q, way * 0.018, tree, high * min(1, (s + 1) / 3))
                pts.append(q), face.append(m)
            if len(pts) < 4: continue
            k = len(pts)
            t = np.linspace(0, 1, k)
            w = rng.uniform(0.0009, 0.0018) * np.minimum(1, 0.2 + t * 5) * np.minimum(1, (1 - t) * 5 + 0.35)
            col = tint()
            put(pts, w, w * 0.55, face, col, col * 1.25)
        for k in range(300):                                   # the knot itself: turns of hair round each other
            a, b = rng.uniform(0, math.tau), rng.uniform(0, math.tau)
            t = np.linspace(0, rng.uniform(1.4, 2.6), 14)
            big, small = 0.0185, 0.0150 * rng.uniform(0.72, 1.0)
            u, v = a + t, b + t * 1.7
            ring = np.stack([np.cos(u) * (big + small * np.cos(v)), np.sin(u) * (big + small * np.cos(v)) * 0.92, small * 1.15 * np.sin(v)], 1)
            out_ = np.stack([np.cos(u) * np.cos(v), np.sin(u) * np.cos(v), np.sin(v)], 1)
            w = 0.0022 * np.minimum(1, np.minimum(t - t[0], t[-1] - t) * 5 + 0.15)
            put(knot + np.array([0, 0, -0.006]) + ring, w, w * 0.5, out_, tint())
        edge = roots(150, bears & (over[c.T] < 6).all(1) & (d[c.T][..., 2].mean(1) > -0.3))
        for p, m, _ in zip(*edge):                             # loose ones along the line
            drop = np.array([rng.normal(0, 0.3), rng.uniform(-0.7, 0.5), rng.uniform(-0.6, 0.1)])
            t = np.linspace(0, 1, 9)[:, None]
            l = rng.uniform(0.012, 0.030)
            put(p + m * t * l * 0.4 + drop * (t ** 1.5) * l, 0.00028 * (1.1 - t[:, 0]), 0.00028 * (1.1 - t[:, 0]), np.repeat(m[None], 9, 0), tint())
        band = np.linspace(0, math.tau, 25)
        put(knot + np.array([0, 0.002, 0.012]) + np.stack([np.cos(band) * 0.021, np.sin(band) * 0.019, band * 0], 1), [0.0035] * 25, [0.002] * 25, np.stack([np.cos(band), np.sin(band), band * 0], 1), np.array((0.55, 0.12, 0.03)))
    elif style == 'curls':
        x, n, o = roots(2600, bears)
        for p, m, ov in zip(x, n, o):
            long_ = 0.020 + 0.050 * min(max(ov, 0) / 30, 1) * rng.uniform(0.75, 1.15)
            k = 15
            t = np.linspace(0, 1, k)
            lump = np.array([noise.noise(V(p * 24) + V((q, 0, 0))) for q in (0, 40, 80)])            # neighbours curl together
            lean = m * 0.62 + np.array([0, 0.12, -0.12]) + lump * 1.1
            lean /= np.linalg.norm(lean)
            a = np.cross(lean, [0.3, 1, 0.2]); a /= np.linalg.norm(a)
            b = np.cross(lean, a)
            turns, r = 1.3 + lump[0] * 1.5 + rng.uniform(0, 0.5), 0.0105 * np.minimum(1, t * 3) * (1 - 0.35 * t)
            ph = lump[1] * 9 + rng.uniform(0, 0.9)
            an = ph + t * turns * math.tau
            pts = p + lean * (t * long_ * 0.62)[:, None] + a * (np.cos(an) * r - np.cos(ph) * r * (1 - t))[:, None] + b * (np.sin(an) * r)[:, None]
            pts[:, 1] -= t ** 2 * 0.010
            face = a * np.cos(an)[:, None] + b * np.sin(an)[:, None]
            w = rng.uniform(0.0008, 0.0017) * np.minimum(1, 0.35 + t * 5) * np.minimum(1, (1 - t) * 4 + 0.15)
            rose = p[0] < -0.005 and ov < 22 and p[2] > mid[2] + 0.05                                     # one dyed lock: a mark to know them by
            col = tint(0.16) * (np.array((1.15, 0.42, 0.34)) if rose else 1)
            put(pts, w, w * 0.45, face, col * 0.8, col * 1.12)
    if style in ('cropped',):
        x, n, o = roots(6500, bears & (over[c.T] > 2).all(1))
        back = np.array([0, 0.05, -0.55])
        for p, m, ov in zip(x, n, o):
            thin = np.interp(p[1] - mid[1], [0.045, 0.085], [1, 0.30]) if p[2] > mid[2] - 0.05 else 1      # gone thin on top
            if rng.random() > thin: continue
            l = rng.uniform(0.004, 0.0075)
            way = m + back + rng.normal(0, 0.16, 3)
            t = np.linspace(0, 1, 4)[:, None]
            put(p + (way / np.linalg.norm(way) * 0.75 + back * t * 0.5) * t * l, 0.00034 * (1.15 - t[:, 0]), 0.00034 * (1.15 - t[:, 0]), np.repeat(m[None], 4, 0), tint(0.35))
        # A beard: jaw, chin, cheeks below a line from ear to mouth, moustache.
        az = np.degrees(np.arctan2(np.abs(d[:, 0]), d[:, 2]))
        down = eyes[1] - P[:, 1]                                                                         # below the eyes, metres
        rim = np.interp(az, [0, 14, 22, 34, 48, 62, 76, 84], [0.055, 0.057, 0.070, 0.066, 0.058, 0.036, 0.008, 0.0]) + rag * 0.0006
        beard = (az < 84) & (down > rim) & (down < 0.135) & (N[:, 1] > -0.95)
        lip = (np.abs(P[:, 0]) < 0.027) & (np.abs(down - 0.0735) < 0.0075)
        on = beard[c.T].all(1) & ~lip[c.T].any(1)
        x, n, o = roots(7000, on)
        for p, m, _ in zip(x, n, o):
            chin = np.interp(abs(p[0]), [0, 0.03, 0.06], [1, 0.75, 0.4]) * np.interp(eyes[1] - p[1], [0.05, 0.10], [0.5, 1])
            l = rng.uniform(0.010, 0.019) * max(chin, 0.35)
            way = m * 0.55 + np.array([np.sign(p[0]) * 0.12, -0.95, 0.10]) + rng.normal(0, 0.15, 3)
            t = np.linspace(0, 1, 6)[:, None]
            col = tint(0.35) * (2.3 if abs(p[0]) < 0.022 and rng.random() < 0.7 else 1.1)
            put(p + m * t * l * 0.35 + way / np.linalg.norm(way) * t * l, 0.00042 * (1.15 - t[:, 0]), 0.00042 * (1.15 - t[:, 0]), np.repeat(m[None], 6, 0), col)
    # Brows, over those in the picture of the skin.
    brow_hue = np.minimum(hue, 0.16)
    e = mid + np.array([0, 0.0, 0])
    front = (c.mid()[:, 2] > mid[2] + 0.05) & (np.abs(c.mid()[:, 0]) > 0.010) & (np.abs(c.mid()[:, 0]) < 0.062) & (c.mid()[:, 1] > eyes[1] + 0.009) & (c.mid()[:, 1] < eyes[1] + 0.034)
    l = c.C[..., :3].mean((1, 2))
    for side in (-1, 1):
        here = front & (np.sign(c.mid()[:, 0]) == side)
        dark = here & (l < np.percentile(l[here], 18))
        x, n, _ = roots(330, dark)
        for p, m in zip(x, n):
            out_ = np.interp(abs(p[0]), [0.014, 0.05], [0.2, 1.0])
            way = np.array([side * out_, 0.75 - 0.95 * out_, 0]) + m * 0.35 + rng.normal(0, 0.10, 3)
            t = np.linspace(0, 1, 4)[:, None]
            put(p + way / np.linalg.norm(way) * t * rng.uniform(0.005, 0.009), 0.00024 * (1.15 - t[:, 0]), 0.00024 * (1.15 - t[:, 0]), np.repeat(m[None], 4, 0), brow_hue * rng.uniform(0.5, 1.0))
    h = tubes(strands, 3)
    h.W = weigh(h.P)
    if style != 'cropped':
        w = np.zeros_like(h.W)                                 # hair is on the head, not on the neck
        w[:, BONES.index('head')] = 1
        h.W = w
    give('Hair:' + name, HAIR, h)
    s = np.clip(over / 5, 0, 1)
    if style == 'cropped': s = s * 0.55 * np.interp(P[:, 1] - mid[1], [0.045, 0.085], [1, 0.4])
    return s
