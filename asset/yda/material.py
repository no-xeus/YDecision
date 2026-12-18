"""yda.material: physically based materials, described in a few lines of JSON and synthesised per texel.

A material is {"preset": name, ...overrides, "layers": [layer, ...]}. Values are linear (not sRGB):
  albedo [r, g, b], rough 0..1, metal 0 or 1, variation (albedo noise, fraction), scale (metres of the base noise)
Layers, applied in order. Each blends toward `to` (a preset name or {albedo, rough, metal}) where its mask is high,
and may add `height` (metres, + is out). Every layer takes amount (0..1), seed, and region {"min": [x,y,z], "max": [...]}.
  tint       broad colour variation          to, scale
  grime      dirt in occluded places         to, power, scale
  dust       on surfaces facing up           to, scale, facing (0..1)
  height     kind fbm|ridged|cells|grooves|pillows (quilting: direction, direction2, fullness)|weave (plain weave:
             scale = thread pitch, direction = warp, direction2 = weft, thread 0..1 of the pitch), amp, scale
  edge_wear  paint worn off convex edges     to, width (higher: wider), scale; chips (metres, optional): worn in
             patches of that size, densest on the edge and thinning off it, instead of a band
  rust       spots from cavities, with drips to, scale, coverage (fraction rusted), drips (metres)
  scratches  thin straight lines             to, density, length (metres), width (metres)
  moss       on top, in cracks               to, facing, scale
  stripes    painted bands                   to, direction [x,y,z], width (metres)
  height     relief only                     kind fbm|ridged|cells|grooves, scale, amp (metres), direction (grooves)
The calibrated presets below keep albedo in the range real materials have: dielectrics 0.02-0.8 linear, metals >= 0.45.
"""
from statistics import NormalDist
import numpy as np
from . import noise

PRESETS = {
    'painted_steel_green': dict(albedo=[0.085, 0.12, 0.075], rough=0.55, metal=0),
    'painted_steel_orange': dict(albedo=[0.46, 0.15, 0.035], rough=0.5, metal=0),
    'painted_steel_blue': dict(albedo=[0.05, 0.10, 0.20], rough=0.5, metal=0),
    'painted_black': dict(albedo=[0.035, 0.035, 0.035], rough=0.5, metal=0),
    'hazard_yellow': dict(albedo=[0.62, 0.42, 0.03], rough=0.5, metal=0),
    'bare_steel': dict(albedo=[0.56, 0.57, 0.58], rough=0.35, metal=1),
    'galvanized': dict(albedo=[0.62, 0.63, 0.63], rough=0.45, metal=1),
    'rust': dict(albedo=[0.22, 0.085, 0.03], rough=0.85, metal=0),
    'rust_dark': dict(albedo=[0.085, 0.035, 0.015], rough=0.9, metal=0),
    'concrete': dict(albedo=[0.30, 0.29, 0.27], rough=0.9, metal=0),
    'rock_granite': dict(albedo=[0.22, 0.21, 0.19], rough=0.8, metal=0),
    'rock_basalt': dict(albedo=[0.065, 0.065, 0.065], rough=0.75, metal=0),
    'moss': dict(albedo=[0.06, 0.10, 0.02], rough=0.95, metal=0),
    'dirt': dict(albedo=[0.12, 0.09, 0.06], rough=0.95, metal=0),
    'dust': dict(albedo=[0.32, 0.29, 0.24], rough=0.95, metal=0),
    'rubber': dict(albedo=[0.03, 0.03, 0.03], rough=0.85, metal=0),
    'wood_weathered': dict(albedo=[0.24, 0.20, 0.15], rough=0.8, metal=0),
}
LAYERS = ('tint', 'grime', 'dust', 'edge_wear', 'rust', 'scratches', 'moss', 'stripes', 'height')

smooth = lambda lo, hi, x: (lambda t: t * t * (3 - 2 * t))(np.clip((x - lo) / (hi - lo), 0, 1))


def resolve(spec):
    """Material spec -> dict(albedo, rough, metal, ...) with the preset filled in."""
    if isinstance(spec, str): spec = {'preset': spec}
    if spec.get('preset', 'concrete') not in PRESETS and 'albedo' not in spec:
        raise ValueError('unknown preset %r; one of %s' % (spec.get('preset'), ', '.join(PRESETS)))
    out = dict(PRESETS.get(spec.get('preset', 'concrete'), PRESETS['concrete']))
    out.update({k: v for k, v in spec.items() if k != 'preset'})
    out['albedo'] = np.asarray(out['albedo'], float)
    return out


class Ctx:
    """What the synthesis knows at each texel: P, N (world), ao, curv; period tiles noise along x (trim sheets), and
    along y as well with period_y (a detail tile, yda.detail)."""
    def __init__(self, P, N, ao, curv, period=None, texel=0.002, base=None, period_y=False):
        ao = np.clip(np.nan_to_num(np.asarray(ao, float), nan=1.0), 0, 1)     # 1 open .. 0 enclosed, never outside
        self.P, self.N, self.ao, self.curv, self.period, self.texel, self.period_y = P, N, ao, curv, period, texel, period_y
        self.base = base    # per texel albedo (n,3), rough, metal from an imported material, in place of the preset

    def noise(self, fn, scale, seed, P=None, **k):
        P = self.P if P is None else P
        per = None
        if self.period:
            cells = max(1, round(self.period / scale)); scale = self.period / cells
            per = (cells, cells if self.period_y else None, None)
        return fn(P / scale, seed=seed, period=per, **k)


def _region(ctx, layer):
    r = layer.get('region')
    if not r: return 1.0
    lo, hi = np.asarray(r.get('min', [-1e9] * 3)), np.asarray(r.get('max', [1e9] * 3))
    return ((ctx.P >= lo) & (ctx.P <= hi)).all(1).astype(float)


def _layer(ctx, L, n):
    """-> (mask (n,), height (n,))"""
    kind, s, seed = L['type'], float(L.get('scale', 0.3)), int(L.get('seed', 0))
    h = np.zeros(n)
    if kind == 'tint':
        m = smooth(-0.2, 0.6, ctx.noise(noise.fbm, s, seed, octaves=4))
    elif kind == 'grime':
        cav = (1 - ctx.ao) ** float(L.get('power', 1.0)) * 2.2
        m = np.clip(cav * smooth(-0.6, 0.5, ctx.noise(noise.fbm, s, seed, octaves=5)) + np.clip(-ctx.curv, 0, 1) * 0.6, 0, 1)
    elif kind == 'dust':
        m = smooth(1 - float(L.get('facing', 0.4)), 1.0, ctx.N[:, 1]) * smooth(-0.3, 0.4, ctx.noise(noise.fbm, s, seed))
    elif kind == 'edge_wear':
        w = float(L.get('width', 2.0))
        nz = ctx.noise(noise.fbm, s, seed, octaves=6)
        if 'chips' in L:
            # chipped paint: an edge term (convexity, varied along the edge at `scale`) decides how likely wear is;
            # cell noise at chip size decides where, so the edge breaks up into flakes and islands instead of a line
            c = max(float(L['chips']), 2 * ctx.texel)
            edge = np.clip(ctx.curv * w, 0, 1) * (0.55 + 0.9 * np.clip(nz + 0.5, 0, 1))
            flakes = ctx.noise(noise.cells, c, seed + 17) + 0.35 * ctx.noise(noise.fbm, c * 0.5, seed + 18, octaves=3)
            m = smooth(-0.03, 0.03, edge * 0.8 - flakes)           # flakes span about 0.1..1 (median 0.5)
            m *= smooth(0.25, 0.45, ctx.curv * w)                  # edges only: a gentle curve (r 45 mm: 0.22) gets
                                                                   # no salt of single flakes where low noise dips
        else:
            m = smooth(0.45, 0.62, ctx.curv * w + nz * 0.3 + 0.12)
        h = -m * 0.00015
    elif kind == 'rust':
        cov = float(np.clip(L.get('coverage', 0.15), 0.001, 0.999))
        t = 0.157 * NormalDist().inv_cdf(1 - cov)   # fbm (6 octaves) is near normal, sd 0.157: coverage = rusted fraction of open surface
        spots = lambda P: smooth(t - 0.04, t + 0.04, ctx.noise(noise.fbm, s, seed, P=P, octaves=6)
                                 + (1 - ctx.ao) * 0.8 + np.clip(ctx.curv, 0, 1) * 0.25)
        m = spots(ctx.P)
        drips = float(L.get('drips', 0.0))
        if drips > 0:
            streak = smooth(0.0, 0.5, ctx.noise(noise.fbm, s * 0.25, seed + 7,
                                                P=ctx.P * np.array([1.0, 0.06, 1.0]), octaves=4) + 0.15)
            run = np.zeros(n)
            for k in range(1, 7):
                run = np.maximum(run, spots(ctx.P + np.array([0, drips * k / 6, 0])) * (1 - k / 7))
            m = np.maximum(m, run * streak * (1 - smooth(0.6, 0.95, ctx.N[:, 1])))
        h = m * 0.0003 * (ctx.noise(noise.cells, 0.004, seed + 3) - 0.3)
    elif kind == 'scratches':
        m = np.zeros(n)
        rng = np.random.default_rng(seed)
        length, width = float(L.get('length', 0.08)), float(L.get('width', 0.0006))
        fade = min(1.0, width / (1.5 * ctx.texel))     # a line thinner than a texel is drawn wider and fainter, never as speckle
        width = max(width, 1.5 * ctx.texel)
        for _ in range(int(L.get('density', 6))):
            d = rng.normal(size=3); d /= np.linalg.norm(d)
            along = ctx.P @ d
            q = (ctx.P - np.outer(along, d)) / (width * 40) + np.outer(along / length, d)
            line = 1 - np.abs(noise.perlin(q, seed=int(rng.integers(1 << 30))))
            m = np.maximum(m, smooth(0.975, 0.995, line) * smooth(0.1, 0.5, ctx.noise(noise.fbm, length, seed + 9, octaves=3)))
        m *= fade
        h = -m * 0.0001
    elif kind == 'moss':
        f = float(L.get('facing', 0.5))
        m = smooth(1 - f, 1 - f * 0.4, ctx.N[:, 1]) + (1 - ctx.ao) * 0.8
        m = smooth(0.5, 0.75, m * 0.6 + ctx.noise(noise.fbm, s, seed, octaves=6) * 0.5)
        h = m * 0.002 * ctx.noise(noise.fbm, 0.01, seed + 1, octaves=3)
    elif kind == 'stripes':
        d = np.asarray(L.get('direction', [1, 1, 0]), float); d /= np.linalg.norm(d)
        w = float(L.get('width', 0.08))
        m = (np.floor(ctx.P @ d / w) % 2 == 0).astype(float)
    elif kind == 'height':
        k = L.get('kind', 'fbm')
        amp = float(L.get('amp', 0.0005))
        if k == 'grooves':
            d = np.asarray(L.get('direction', [0, 1, 0]), float); d /= np.linalg.norm(d)
            h = amp * smooth(0.8, 1.0, np.abs(np.sin(np.pi * (ctx.P @ d) / s)))
        elif k == 'cells':
            h = amp * ctx.noise(noise.cells, s, seed)
        elif k == 'pillows':
            # quilting: cells `scale` metres across along two directions, rounded tops, stitched seams between
            d1 = np.asarray(L.get('direction', [1, 1, 0]), float); d1 /= np.linalg.norm(d1)
            d2 = np.asarray(L.get('direction2', [1, -1, 0]), float); d2 /= np.linalg.norm(d2)
            fu = (ctx.P @ d1 / s) % 1.0; fv = (ctx.P @ d2 / s) % 1.0
            h = amp * (np.sin(np.pi * fu) * np.sin(np.pi * fv)) ** float(L.get('fullness', 0.5))
        elif k == 'weave':
            # plain weave: warp threads along `direction`, weft along `direction2`, each passing over one crossing and
            # under the next (alternating row to row), round in section. A pitch under 4 texels cannot be drawn: it
            # fades to flat by 2 texels rather than turning into moire.
            d1 = np.asarray(L.get('direction', [1, 0, 0]), float); d1 /= np.linalg.norm(d1)
            d2 = np.asarray(L.get('direction2', [0, 1, 0]), float); d2 -= d1 * (d2 @ d1); d2 /= np.linalg.norm(d2)
            th = float(L.get('thread', 0.8))
            a, b = ctx.P @ d1 / s, ctx.P @ d2 / s
            ia, ib = np.floor(a), np.floor(b)
            across = lambda f: np.sqrt(np.clip(1 - ((2 * (f % 1.0) - 1) / th) ** 2, 0, 1))   # yarn section, 0 in the gap
            pw, pf = across(b), across(a)
            zw = 0.5 * np.cos(np.pi * (a - 0.5 + ib)) + 0.5 * pw        # warp: up over even crossings
            zf = -0.5 * np.cos(np.pi * (b - 0.5 + ia)) + 0.5 * pf       # weft: the other way
            z = np.maximum(np.where(pw > 0, zw, -1), np.where(pf > 0, zf, -1))
            h = amp * (np.clip(z, -1, 1) + 1) / 2 * np.clip((s / ctx.texel - 2) / 2, 0, 1)
        else:
            fn = {'fbm': noise.fbm, 'ridged': noise.ridged}[k]
            h = amp * ctx.noise(fn, s, seed, octaves=int(L.get('octaves', 5)))
        return np.zeros(n), h * _region(ctx, L)
    else:
        raise ValueError('unknown layer type %r; one of %s' % (kind, ', '.join(LAYERS)))
    m = np.clip(m * float(L.get('amount', 1.0)) * _region(ctx, L), 0, 1)
    return m, h * _region(ctx, L)


def synthesise(spec, ctx):
    """-> albedo (n,3), rough (n,), metal (n,), height (n,) for the texels in ctx."""
    base = resolve(spec)
    n = len(ctx.P)
    var = float(base.get('variation', 0.12))
    s = float(base.get('scale', 0.25))
    if ctx.base is not None:
        # An imported material is already varied; noise is added only when the recipe asks for it.
        var = float(spec.get('variation', 0.0)) if isinstance(spec, dict) else 0.0
        v = ctx.noise(noise.fbm, s, 11, octaves=5) if var else 0.0
        albedo = ctx.base['albedo'] * (1 + var * v)[..., None] if var else ctx.base['albedo'].copy()
        rough = np.clip(ctx.base['rough'], 0.04, 1)
        metal = np.clip(ctx.base['metal'], 0, 1)
    else:
        v = ctx.noise(noise.fbm, s, 11, octaves=5)
        albedo = base['albedo'][None] * (1 + var * v)[:, None]
        rough = np.clip(np.full(n, float(base['rough'])) + 0.08 * ctx.noise(noise.fbm, s * 0.5, 12, octaves=4), 0.04, 1)
        metal = np.full(n, float(base['metal']))
    height = np.zeros(n)
    for L in base.get('layers', []):
        m, h = _layer(ctx, L, n)
        height += h
        if L['type'] == 'height': continue
        to = resolve(L.get('to', 'dirt'))
        tv = 1 + float(to.get('variation', 0.15)) * ctx.noise(noise.fbm, s * 0.7, 21 + len(L['type']), octaves=4)
        albedo = albedo * (1 - m[:, None]) + to['albedo'][None] * tv[:, None] * m[:, None]
        rough = rough * (1 - m) + float(to['rough']) * m
        metal = metal * (1 - m) + float(to['metal']) * m
    return np.clip(albedo, 0, 1), np.clip(rough, 0.04, 1), np.clip(metal, 0, 1), height
