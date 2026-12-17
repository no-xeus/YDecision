"""yda.hull: layered spacecraft hulls from editable cross-sections (Spacecraft SDK S2).

A hull is a list of stations along z (the ship's axis, nose at -z). Each station has a section: a closed outline in
the xy plane, either a super-ellipse with independent half-widths and half-heights (asymmetric hulls) or explicit
points. Sections are sampled at the same angles theta (0 top, 90 starboard +x, 180 bottom, 270 port), so every surface
of the hull is the same (z, theta) grid. Layers (armour, structure, utility, insulation, finish; outside first) are
offsets of the outer surface inward in the section plane. Cutouts remove grid cells in a z range and a theta range,
exactly, because their bounds are inserted as samples; reveals join the outer and inner surfaces around them, so the
outside and the inside always meet. Frames are ribs inside the innermost layer; seams are shallow grooves in the skin.

  {"stations": [{"z": -9, "section": {"width": 3.2, "height": 2.6, "y": 1.1, "exponent": 2.6}}, ...],
   "layers": [{"kind": "armour", "thickness": 0.03}, {"kind": "structure", "thickness": 0.02}, {"kind": "finish", "thickness": 0.01}],
   "seg": 64, "step": 0.25,
   "cutouts": [{"name": "window", "z": [-8.6, -7.4], "theta": [60, 100]}, {"name": "hatch", "side": "port", "z": [...], "y": [0, 2]}],
   "frames": [{"z": -6, "depth": 0.12, "width": 0.08}], "frame_step": 1.0,
   "seams": {"z": [-6, -1, 4], "theta": [90, 270], "width": 0.012, "depth": 0.004},
   "panel": 1.8, "caps": true, "theta": [89, 90, 91]}

"theta" adds sample angles to the uniform grid (sharp chines and edges at a constant angle stay sharp).

Section keys: width, height (full, metres), y (centre height), x (centre offset), exponent (2 ellipse .. 8 boxy; also
exponent_top, exponent_bottom), or the halves port, starboard, top, bottom; or points [[x, y], ...] (star-shaped about
the centre). A section of width or height 0 closes the hull to a point there. Between stations the section parameters
follow a monotone cubic, so stations can be moved and added without kinks. A cutout with "side" and "y" is turned into a
theta range at its middle; its edges then follow constant theta. Every function raises ValueError naming the bad key.

emit (the recipe part key) chooses what one part is: skin, interior, reveals, ends (rings closing the layers), frames, caps, layer:<kind> (the outer
surface of that layer), solid (skin, interior, reveals and end rings: one closed shell) or cutaway (solid and every
layer surface, starboard half removed). "cut": {"axis": "x", "keep": "below", "at": 0} trims any emit for pictures.
"""
import numpy as np
from .mesh import Mesh, merge, weld, face_normals

LAYER_KINDS = ('armour', 'structure', 'utility', 'insulation', 'finish')
EMITS = ('skin', 'interior', 'reveals', 'ends', 'frames', 'caps', 'solid', 'cutaway')
SIDES = {'top': 0.0, 'starboard': 90.0, 'bottom': 180.0, 'port': 270.0}


def _err(msg): raise ValueError('hull: ' + msg)


# ---- sections

def _section_params(s, where):
    if 'points' in s:
        P = np.asarray(s['points'], float)
        if P.ndim != 2 or P.shape[1] != 2 or len(P) < 3: _err('%s.points: at least three [x, y] pairs' % where)
        return dict(points=P, x=float(s.get('x', 0)), y=float(s.get('y', 0)))
    keys = set(s) - {'width', 'height', 'y', 'x', 'exponent', 'exponent_top', 'exponent_bottom', 'port', 'starboard', 'top', 'bottom'}
    if keys: _err('%s: unknown key %s; allowed width, height, x, y, exponent, exponent_top, exponent_bottom, port, starboard, top, bottom, points' % (where, sorted(keys)[0]))
    w, h = s.get('width'), s.get('height')
    p = dict(x=float(s.get('x', 0)), y=float(s.get('y', 0)))
    for k, full, half in (('port', w, None), ('starboard', w, None), ('top', h, None), ('bottom', h, None)):
        v = s.get(k, None if full is None else full / 2)
        if v is None: _err('%s: needs width/height or %s' % (where, k))
        if not np.isfinite(v) or v < 0: _err('%s.%s: %r must be >= 0' % (where, k, v))
        p[k] = float(v)
    e = float(s.get('exponent', 2.0))
    p['et'], p['eb'] = float(s.get('exponent_top', e)), float(s.get('exponent_bottom', e))
    for k in ('et', 'eb'):
        if not (1.0 <= p[k] <= 20): _err('%s: exponent %g outside [1, 20]' % (where, p[k]))
    return p


def _ray_star(P, c, th):
    """Distance from c along each direction th (radians from +y, towards +x) to the polygon P; one crossing only."""
    out = np.empty(len(th))
    A, B = P, np.roll(P, -1, 0)
    for i, t in enumerate(th):
        d = np.array([np.sin(t), np.cos(t)])
        e = B - A
        den = d[0] * e[:, 1] - d[1] * e[:, 0]
        ok = np.abs(den) > 1e-12
        w = A - c
        s = np.where(ok, (w[:, 0] * e[:, 1] - w[:, 1] * e[:, 0]) / np.where(ok, den, 1), -1)
        u = np.where(ok, (w[:, 0] * d[1] - w[:, 1] * d[0]) / np.where(ok, den, 1), -1)
        hit = ok & (s > 1e-9) & (u >= -1e-9) & (u <= 1 + 1e-9)
        if not hit.any(): _err('section points are not star-shaped about their centre (no crossing at theta %.1f)' % np.degrees(t))
        out[i] = s[hit].min()
        if (np.abs(s[hit] - out[i]) > 1e-6).sum() > 0 and hit.sum() > 2: _err('section points are not star-shaped about their centre (theta %.1f)' % np.degrees(t))
    return out


def _ring(p, th):
    """Section outline at angles th (radians): (n, 2) points."""
    if 'points' in p:
        c = np.array([p['x'], p['y']])
        r = _ray_star(p['points'], c, th)
        return c + np.stack([np.sin(th), np.cos(th)], 1) * r[:, None]
    s, c = np.sin(th), np.cos(th)
    hx = np.where(s >= 0, p['starboard'], p['port'])
    hy = np.where(c >= 0, p['top'], p['bottom'])
    e = np.where(c >= 0, p['et'], p['eb'])
    x = p['x'] + hx * np.sign(s) * np.abs(s) ** (2 / e)
    y = p['y'] + hy * np.sign(c) * np.abs(c) ** (2 / e)
    return np.stack([x, y], 1)


def _pchip(x, y, xi):
    """Monotone cubic through (x, y), evaluated at xi; y may be (n, k)."""
    x, y = np.asarray(x, float), np.asarray(y, float)
    if len(x) == 1: return np.repeat(y[:1], len(xi), 0)
    h = np.diff(x)
    d = np.diff(y, axis=0) / h[:, None]
    m = np.zeros_like(y)
    for i in range(1, len(x) - 1):
        a, b = d[i - 1], d[i]
        w1, w2 = 2 * h[i] + h[i - 1], h[i] + 2 * h[i - 1]
        with np.errstate(divide='ignore', invalid='ignore'):
            m[i] = np.where(a * b > 0, (w1 + w2) / (w1 / a + w2 / b), 0)
    m[0], m[-1] = d[0], d[-1]
    k = np.clip(np.searchsorted(x, xi) - 1, 0, len(x) - 2)
    t = ((xi - x[k]) / h[k])[:, None]
    hk = h[k][:, None]
    return ((2 * t ** 3 - 3 * t ** 2 + 1) * y[k] + (t ** 3 - 2 * t ** 2 + t) * hk * m[k] + (-2 * t ** 3 + 3 * t ** 2) * y[k + 1] + (t ** 3 - t ** 2) * hk * m[k + 1])


class Hull:
    def __init__(self, spec):
        self.spec = spec
        st = spec.get('stations')
        if not isinstance(st, list) or len(st) < 2: _err('stations: at least two')
        self.z = np.array([float(s['z']) if 'z' in s else _err('stations[%d] needs z' % i) for i, s in enumerate(st)])
        if np.any(np.diff(self.z) <= 0): _err('stations: z must increase (nose at -z first)')
        self.params = [_section_params(s.get('section') or _err('stations[%d] needs section' % i), 'stations[%d].section' % i) for i, s in enumerate(st)]
        self.layers = spec.get('layers', [{'kind': 'structure', 'thickness': 0.02}])
        for i, l in enumerate(self.layers):
            if l.get('kind') not in LAYER_KINDS: _err('layers[%d].kind %r: one of %s' % (i, l.get('kind'), ', '.join(LAYER_KINDS)))
            if not (float(l.get('thickness', 0)) > 0): _err('layers[%d].thickness must be > 0 m' % i)
        seg = int(spec.get('seg', 48))
        if seg < 8 or seg % 4: _err('seg %d: a multiple of 4, at least 8' % seg)
        self.panel = float(spec.get('panel', 1.8))
        if not self.panel > 0: _err('panel must be > 0 m')
        step = float(spec.get('step', 0.25))
        if not step > 0: _err('step must be > 0')
        self.cutouts = [self._cutout(c, i) for i, c in enumerate(spec.get('cutouts', []))]
        seams = spec.get('seams', {})
        self.seam_w, self.seam_d = float(seams.get('width', 0.012)), float(seams.get('depth', 0.004))
        # Angles: uniform, plus every cutout and seam bound, exactly.
        th = list(np.linspace(0, 360, seg, endpoint=False))
        for c in self.cutouts: th += list(c['theta'])
        extra = spec.get('theta', [])   # extra sample angles: sharp edges (chines, wing roots) stay sharp
        if not isinstance(extra, list) or not all(isinstance(t, (int, float)) for t in extra): _err('theta: a list of extra angles in degrees')
        th += [float(t) for t in extra]
        for t in seams.get('theta', []):
            dt = np.degrees(self.seam_w / max(self._size_at(self.z.mean()), 0.1))
            th += [t - dt / 2, t, t + dt / 2]
        self.theta = np.unique(np.round(np.mod(th, 360), 6))
        # Stations along z: uniform, plus stations, cutout and seam bounds.
        zs = list(np.arange(self.z[0], self.z[-1], step)) + list(self.z)
        for c in self.cutouts: zs += list(c['z'])
        self.seam_z = [float(z) for z in seams.get('z', [])]
        for z in self.seam_z: zs += [z - self.seam_w / 2, z, z + self.seam_w / 2]
        for f in self._frames(): zs += [f['z'] - f['width'] / 2, f['z'] + f['width'] / 2]
        zs = np.unique(np.round([z for z in zs if self.z[0] <= z <= self.z[-1]], 6))
        self.zs = zs
        self._grids()

    def _size_at(self, z):
        p = self._interp(np.array([z]))[0]
        return 0.5 * (p[0] + p[1] + p[2] + p[3]) if p is not None else 1.0

    def _interp(self, zi):
        """Super-ellipse parameters (port, starboard, top, bottom, et, eb, x, y) at zi, or None rows for point sections."""
        if any('points' in p for p in self.params): return [None] * len(zi)
        Y = np.array([[p['port'], p['starboard'], p['top'], p['bottom'], p['et'], p['eb'], p['x'], p['y']] for p in self.params])
        return np.maximum(_pchip(self.z, Y, zi), [0, 0, 0, 0, 1, 1, -np.inf, -np.inf])

    def _cutout(self, c, i):
        w = 'cutouts[%d]' % i
        z = c.get('z')
        if not (isinstance(z, list) and len(z) == 2 and z[1] > z[0]): _err('%s.z: [z0, z1] with z1 > z0' % w)
        if 'theta' in c:
            t = [float(c['theta'][0]), float(c['theta'][1])]
        elif 'side' in c and 'y' in c:
            if c['side'] not in ('port', 'starboard'): _err('%s.side: port or starboard (use theta for top and bottom)' % w)
            t = self._theta_for_y(c['side'], 0.5 * (z[0] + z[1]), c['y'], w)
        else:
            _err('%s: theta [a0, a1], or side and y [y0, y1]' % w)
        if not t[1] > t[0]: _err('%s.theta: a1 must exceed a0' % w)
        return dict(name=c.get('name', 'cutout_%d' % i), z=[float(z[0]), float(z[1])], theta=t)

    def _theta_for_y(self, side, z, y, w):
        p = self._interp(np.array([z]))[0]
        th = np.radians(np.linspace(0, 180, 721)) + (0 if side == 'starboard' else np.pi)
        if p is None: _err('%s: side and y need super-ellipse sections; give theta' % w)
        q = dict(port=p[0], starboard=p[1], top=p[2], bottom=p[3], et=p[4], eb=p[5], x=p[6], y=p[7])
        ys = _ring(q, th)[:, 1]
        out = []
        for v in (y[1], y[0]) if side == 'starboard' else (y[0], y[1]):
            k = np.argmin(np.abs(ys - v))
            if abs(ys[k] - v) > 0.05: _err('%s.y: %g m is outside the section at z %g' % (w, v, z))
            out.append(float(np.degrees(th[k])) % 360)
        return sorted(out)

    def _frames(self):
        fs = [dict(z=float(f['z']), depth=float(f.get('depth', 0.1)), width=float(f.get('width', 0.08))) for f in self.spec.get('frames', [])]
        if self.spec.get('frame_step'):
            s = float(self.spec['frame_step'])
            for z in np.arange(self.z[0] + s, self.z[-1] - s / 2, s): fs.append(dict(z=float(z), depth=0.1, width=0.08))
        return fs

    def _grids(self):
        th = np.radians(self.theta)
        if any('points' in p for p in self.params):
            R = np.array([_ring(p, th) for p in self.params])          # (stations, n, 2)
            G2 = _pchip(self.z, R.reshape(len(self.z), -1), self.zs).reshape(len(self.zs), len(th), 2)
        else:
            P = self._interp(self.zs)
            G2 = np.array([_ring(dict(port=p[0], starboard=p[1], top=p[2], bottom=p[3], et=p[4], eb=p[5], x=p[6], y=p[7]), th) for p in P])
        C = np.array([[p['x'], p['y']] for p in self.params])
        self.centres = _pchip(self.z, C, self.zs)                   # theta is measured about these
        # Seam grooves in the outer skin only.
        self.outer2 = G2
        nz, n = G2.shape[:2]
        N2 = self._normals(G2)
        groove = np.zeros((nz, n))
        for z in self.seam_z: groove[np.isclose(self.zs, z, atol=1e-6)] = self.seam_d
        for t in self.spec.get('seams', {}).get('theta', []): groove[:, np.isclose(self.theta, np.mod(t, 360), atol=1e-6)] = self.seam_d
        self.groove = groove
        # Each layer's outer surface, then the innermost surface.
        self.depths = np.concatenate([[0], np.cumsum([float(l['thickness']) for l in self.layers])])
        half = np.minimum(np.ptp(G2[..., 0], axis=1), np.ptp(G2[..., 1], axis=1)) / 2   # per station
        self.surf2 = []
        for d in self.depths:
            self.surf2.append(G2 + N2 * np.minimum(d, half * 0.999)[:, None, None] * (d > 0))
        self.skin2 = self.surf2[0] + N2 * groove[..., None]   # grooves go in
        open_ = half > 1e-6
        if open_.any() and self.depths[-1] > 0.45 * half[open_].min():
            k = np.where(open_)[0][np.argmin(half[open_])]
            _err('layers: %.3f m in total is more than 45%% of the half size %.3f m at z %.3f; start layered hulls behind the nose or thin the layers'
                 % (self.depths[-1], half[k], self.zs[k]))

    @staticmethod
    def _normals(G2):
        t = np.roll(G2, -1, 1) - np.roll(G2, 1, 1)
        n = np.stack([t[..., 1], -t[..., 0]], -1)                      # inward for the theta direction used
        L = np.linalg.norm(n, axis=-1, keepdims=True)
        return np.where(L > 1e-12, n / np.maximum(L, 1e-12), 0)

    # ---- grids to meshes

    def _3d(self, G2):
        return np.concatenate([G2, np.repeat(self.zs[:, None, None], G2.shape[1], 1)], 2)

    def cell_mask(self):
        """True where a cell (between z rows i, i+1 and theta columns j, j+1) is kept."""
        nz, n = len(self.zs), len(self.theta)
        zc = 0.5 * (self.zs[:-1] + self.zs[1:])
        t1 = np.append(self.theta[1:], 360.0)
        tc = 0.5 * (self.theta + t1)
        keep = np.ones((nz - 1, n), bool)
        for c in self.cutouts:
            inz = (zc > c['z'][0]) & (zc < c['z'][1])
            a0, a1 = np.mod(c['theta'][0], 360), c['theta'][1] - c['theta'][0]
            inth = np.mod(tc - a0, 360) < a1
            keep[np.ix_(inz, inth)] = False
        return keep

    def _sheet(self, G, keep, outward=True, mat=0):
        nz, n = G.shape[:2]
        i, j = np.nonzero(keep)
        j1 = (j + 1) % n
        a, b, c, d = i * n + j, i * n + j1, (i + 1) * n + j1, (i + 1) * n + j
        T = np.concatenate([np.stack([a, d, c], 1), np.stack([a, c, b], 1)]) if outward else np.concatenate([np.stack([a, b, c], 1), np.stack([a, c, d], 1)])
        # Metric UVs in panel bands: u along z, v around the ring restarting every `panel` metres, so each band is its
        # own chart and fits a trim strip; band edges fall on theta samples.
        seg = np.linalg.norm(np.diff(np.concatenate([G, G[:, :1]], 1), axis=1), axis=2).mean(0)
        U = np.concatenate([[0], np.cumsum(seg)])                     # n + 1 values, the last closes the ring
        start = np.empty(n)                                            # where the band of each column starts: bands
        s0 = 0.0                                                       # end on samples and are never wider than panel
        for k in range(n):
            if U[k + 1] - s0 > self.panel + 1e-9 and U[k] > s0: s0 = U[k]
            start[k] = s0
        def corner(row, col, own):
            return np.stack([self.zs[row], U[col] - start[own]], 1)
        jj = j1.copy(); jj[jj == 0] = n                                # the closing column is at U[n]
        A, B, C, D = corner(i, j, j), corner(i, jj, j), corner(i + 1, jj, j), corner(i + 1, j, j)
        uv = np.concatenate([np.stack([A, D, C], 1), np.stack([A, C, B], 1)]) if outward else np.concatenate([np.stack([A, B, C], 1), np.stack([A, C, D], 1)])
        m = Mesh(G.reshape(-1, 3), T, mat=mat, uv=uv, smooth=40.0)
        return _drop_degenerate(m)

    def surface(self, layer=0, keep=None):
        G2 = self.skin2 if layer == 0 else self.surf2[layer]
        return self._sheet(self._3d(G2), self.cell_mask() if keep is None else keep, outward=True)

    def interior(self):
        return self._sheet(self._3d(self.surf2[-1]), self.cell_mask(), outward=False)

    def _boundary_edges(self, keep):
        """Grid edges between a kept cell and a removed one, as (row, col) pairs of grid points, oriented."""
        nz1, n = keep.shape
        edges = []
        for i in range(nz1):
            for j in range(n):
                if keep[i, j]: continue
                j1 = (j + 1) % n
                if i > 0 and keep[i - 1, j]: edges.append(((i, j), (i, j1)))           # fore edge
                if i < nz1 - 1 and keep[i + 1, j]: edges.append(((i + 1, j1), (i + 1, j)))
                if keep[i, (j - 1) % n]: edges.append(((i + 1, j), (i, j)))
                if keep[i, j1]: edges.append(((i, j1), (i + 1, j1)))
        return edges

    def reveals(self):
        """Jambs round every cutout, from the skin to the innermost surface."""
        keep = self.cell_mask()
        O, I = self._3d(self.skin2), self._3d(self.surf2[-1])
        P, T = [], []
        for (p, q) in self._boundary_edges(keep):
            k = len(P)
            P += [O[p], O[q], I[q], I[p]]
            T += [[k, k + 2, k + 1], [k, k + 3, k + 2]]
        if not T: return Mesh(np.zeros((0, 3)), np.zeros((0, 3), int))
        m = Mesh(np.array(P), np.array(T), smooth=30.0)
        return _planar_uv(m)

    def end_rings(self):
        """Annuli closing the layers at the first and last stations; a full cap where the interior is open."""
        out = []
        O, I = self._3d(self.skin2), self._3d(self.surf2[-1])
        n = O.shape[1]
        for row, sign in ((0, -1), (len(self.zs) - 1, 1)):
            P = np.concatenate([O[row], I[row]])
            T = []
            for j in range(n):
                j1 = (j + 1) % n
                T += [[j, j1, n + j1], [j, n + j1, n + j]] if sign < 0 else [[j, n + j1, j1], [j, n + j, n + j1]]
            out.append(_drop_degenerate(_planar_uv(Mesh(P, np.array(T), smooth=30.0))))
        return out

    def caps(self):
        """Flat bulkheads over the interior at both ends, facing inward."""
        out = []
        I = self._3d(self.surf2[-1])
        for row, sign in ((0, 1), (len(self.zs) - 1, -1)):
            ring = I[row]
            c = ring.mean(0)
            P = np.concatenate([ring, c[None]])
            n = len(ring)
            T = [[j, (j + 1) % n, n] if sign < 0 else [j, n, (j + 1) % n] for j in range(n)]
            out.append(_drop_degenerate(_planar_uv(Mesh(P, np.array(T), smooth=30.0))))
        return out

    def frames(self):
        """Ribs: bands of rectangular section standing inward from the innermost surface; cut where cutouts are."""
        I2 = self.surf2[-1]
        keep = self.cell_mask()
        meshes = []
        for f in self._frames():
            z0, z1 = f['z'] - f['width'] / 2, f['z'] + f['width'] / 2
            i0 = int(np.argmin(np.abs(self.zs - z0))); i1 = int(np.argmin(np.abs(self.zs - z1)))
            if i1 <= i0: continue
            mid = I2[(i0 + i1) // 2]
            N = self._normals(mid[None])[0]
            ring = mid + N * 0.0005            # clear of the surface it stands on, so the two stay separate solids
            inner = mid + N * f['depth']
            cols = keep[i0:i1].all(0)
            n = len(ring)
            box = []
            for j in range(n):
                if not cols[j]: continue
                j1 = (j + 1) % n
                a, b, c, d = ring[j], ring[j1], inner[j1], inner[j]
                q = [np.append(x, z) for z in (z0, z1) for x in (a, b, c, d)]
                # faces of the slab between columns j and j1: inner face, fore and aft faces
                quads = [(q[3], q[2], q[6], q[7]), (q[0], q[1], q[2], q[3]), (q[4], q[7], q[6], q[5]), (q[0], q[4], q[5], q[1])]
                if not cols[(j - 1) % n]: quads.append((q[0], q[3], q[7], q[4]))
                if not cols[j1]: quads.append((q[1], q[5], q[6], q[2]))
                box += quads
            if not box: continue
            P = np.array([p for quad in box for p in quad])
            T = np.array([[k, k + 1, k + 2] for k in range(0, len(P), 4)] + [[k, k + 2, k + 3] for k in range(0, len(P), 4)])
            meshes.append(_planar_uv(Mesh(P, T, smooth=30.0)))
        return merge(meshes) if meshes else Mesh(np.zeros((0, 3)), np.zeros((0, 3), int))

    def _centre_line(self):
        c = self.outer2.mean(1)
        return np.concatenate([c, self.zs[:, None]], 1)

    def solid(self):
        return weld(merge([self.surface(0), self.interior(), self.reveals()] + self.end_rings()))

    def emit(self, what, cut=None):
        if what == 'skin': m = self.surface(0)
        elif what == 'interior': m = self.interior()
        elif what == 'reveals': m = self.reveals()
        elif what == 'frames': m = self.frames()
        elif what == 'caps': m = merge(self.caps())
        elif what == 'ends': m = merge(self.end_rings())
        elif what == 'solid': m = self.solid()
        elif what == 'cutaway':
            parts = [self.solid()] + [self.surface(k) for k in range(1, len(self.layers))] + [self.frames()]
            m = merge(parts)
            cut = cut or dict(axis='x', keep='below', at=0)
        elif what.startswith('layer:'):
            kind = what.split(':', 1)[1]
            ks = [k for k, l in enumerate(self.layers) if l['kind'] == kind]
            if not ks: _err('emit %r: no layer of kind %r; layers are %s' % (what, kind, [l['kind'] for l in self.layers]))
            m = self.surface(ks[0])
        else:
            _err('emit %r: one of %s, layer:<kind>' % (what, ', '.join(EMITS)))
        if cut: m = _cut(m, cut)
        return m

    # ---- facts for the ship compiler and the checks

    def interior_rings(self, every=None):
        """Innermost surface as {z: [[x, y], ...]} at every grid row (or near every `every` metres)."""
        rows = range(len(self.zs)) if not every else sorted({int(np.argmin(np.abs(self.zs - z))) for z in np.arange(self.zs[0], self.zs[-1] + every / 2, every)})
        return [dict(z=float(self.zs[i]), centre=np.round(self.centres[i], 5).tolist(), points=np.round(self.surf2[-1][i], 5).tolist()) for i in rows]

    def report(self):
        sol = self.solid()
        e = _edge_use(sol.T)
        vol_in = _volume(weld(merge([self.interior()] + self.caps())))
        th = np.linalg.norm(self.surf2[0] - self.surf2[-1], axis=-1)
        live = np.ptp(self.outer2[..., 0], axis=1) > 1e-6
        P = self._3d(self.surf2[0]).reshape(-1, 3)
        return dict(
            length=float(self.zs[-1] - self.zs[0]), width=float(np.ptp(P[:, 0])), height=float(np.ptp(P[:, 1])),
            bounds=[np.round(P.min(0), 4).tolist(), np.round(P.max(0), 4).tolist()],
            grid=[int(len(self.zs)), int(len(self.theta))], layers=[l['kind'] for l in self.layers],
            thickness=dict(min=float(th[live].min()), max=float(th[live].max()), declared=float(self.depths[-1])),
            interior_volume_m3=float(vol_in), outer_area_m2=float(face_normals(self.surface(0).P, self.surface(0).T)[1].sum()),
            cutouts=[dict(name=c['name'], z=c['z'], theta=[round(c['theta'][0], 3), round(c['theta'][1], 3)]) for c in self.cutouts],
            solid=dict(faces=int(len(sol.T)), open_edges=int((e == 1).sum()), nonmanifold_edges=int((e > 2).sum())),
            frames=len(self._frames()), seams=dict(z=self.seam_z, theta=self.spec.get('seams', {}).get('theta', [])))


# ---- helpers

def _drop_degenerate(m):
    if not len(m.T): return m
    _, a = face_normals(m.P, m.T)
    k = a > 1e-12
    return m.copy(T=m.T[k], uv=None if m.uv is None else m.uv[k], mat=m.mat[k], chart=m.chart[k], smooth=m.smooth[k])


def _planar_uv(m):
    """Metric UVs projected on each face's dominant plane."""
    n, _ = face_normals(m.P, m.T)
    ax = np.argmax(np.abs(n), 1)
    pick = np.array([[2, 1], [0, 2], [0, 1]])[ax]
    C = m.P[m.T]
    uv = np.stack([np.take_along_axis(C, pick[:, None, 0:1].repeat(3, 1), 2)[..., 0], np.take_along_axis(C, pick[:, None, 1:2].repeat(3, 1), 2)[..., 0]], -1)
    return m.copy(uv=uv)


def _cut(m, cut):
    ax = 'xyz'.index(cut.get('axis', 'x'))
    at = float(cut.get('at', 0))
    c = m.P[m.T].mean(1)[:, ax]
    k = c <= at if cut.get('keep', 'below') == 'below' else c >= at
    return m.copy(T=m.T[k], uv=None if m.uv is None else m.uv[k], mat=m.mat[k], chart=m.chart[k], smooth=m.smooth[k])


def _edge_use(T):
    e = np.sort(np.concatenate([T[:, [0, 1]], T[:, [1, 2]], T[:, [2, 0]]]), 1)
    _, counts = np.unique(e, axis=0, return_counts=True)
    return counts


def _volume(m):
    P = m.P[m.T]
    return abs(np.einsum('ij,ij->i', P[:, 0], np.cross(P[:, 1], P[:, 2])).sum() / 6)


def shape(emit='skin', cut=None, **spec):
    """The recipe shape `hull`: one part of a layered hull. See the module docstring."""
    return Hull(spec).emit(emit, cut)
