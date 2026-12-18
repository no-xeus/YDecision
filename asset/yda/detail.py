"""yda.detail: the detail slot, a small tiling map drawn over an asset's unique maps at physical scale.

The unique maps (albedo, normal, orm) hold what is particular to each spot of the asset at the asset's density (an
aircraft exterior: about 64 px/m). The detail map holds the fine structure of a material (scan relief, weave, grain)
over `tile_m` metres; the engine repeats it across the asset in asset space, projected along the three axes and
blended by the normal (triplanar: no seams at chart borders, no extra vertex data), so the surface reads at
size / tile_m px/m however large the asset is. Only what the unique maps cannot hold goes in: the map is high-passed at
the unique texel (a Gaussian of one unique texel), so the two do not add the same structure twice.

Recipe (top level):
  "detail": {"source": "acg_metal027"            a library material (yda.library.texset), tiling at its coverage, or
             "procedural": {material spec},      the material's own layers on a tiling patch (yda.material)
             "tile_m": 0.5,                      metres one tile covers (default: the scan's coverage; procedural 0.5)
             "size": 512,                        texels across the tile (power of two)
             "strength": 1,                      0..1, how much of it is drawn
             "materials": ["graphite"],          recipe materials that take it (default: every one but glazing)
             "texset": {...}}                    extra yda.library.texset keys for the scan (normal_strength, rotate)
Texels (BC7 linear RGBA): r, g = 0.5 + tilt / 2 along the tile's u, v (the surface normal leans by r, g); b = roughness
ratio / 2; a = albedo ratio / 2 (0.5: unchanged). The albedo map's alpha is the per-texel weight (strength where the
material takes detail, else 0). The engine skips the slot where the file's META texture.detail is absent.
make(spec, unique_density) -> (size, size, 4) float in 0..1, META dict
"""
import numpy as np

KEYS = {'source', 'procedural', 'tile_m', 'size', 'strength', 'materials', 'texset'}
TILT = 1.0          # stored tilt range: r, g in 0..1 carry -1..1


def check(spec, material_names):
    if not isinstance(spec, dict): raise ValueError('detail: an object, e.g. {"source": "acg_metal027"}')
    bad = set(spec) - KEYS
    if bad: raise ValueError('detail: unknown keys %s; allowed: %s' % (', '.join(sorted(bad)), ', '.join(sorted(KEYS))))
    if ('source' in spec) == ('procedural' in spec): raise ValueError('detail: give one of "source" (a library material) or "procedural"')
    size = int(spec.get('size', 512))
    if size < 16 or size > 4096 or size & (size - 1): raise ValueError('detail: size %d; a power of two, 16..4096' % size)
    if 'tile_m' in spec and not float(spec['tile_m']) > 0: raise ValueError('detail: tile_m must be positive')
    if not 0 <= float(spec.get('strength', 1)) <= 1: raise ValueError('detail: strength 0..1')
    for m in spec.get('materials', []):
        if m not in material_names: raise ValueError('detail: material %r is not one of the recipe materials %s' % (m, ', '.join(material_names)))


def _blur(img, sigma):
    """Periodic Gaussian (the tile wraps), per channel, by FFT."""
    if sigma <= 0: return img
    n = img.shape[0]
    f = np.fft.fftfreq(n)
    g = np.exp(-2 * (np.pi * sigma) ** 2 * (f[:, None] ** 2 + f[None, :] ** 2))
    return np.real(np.fft.ifft2(np.fft.fft2(img, axes=(0, 1)) * g[..., None], axes=(0, 1)))


def _patch(size, tile):
    """Texel centres of one tile on the z = 0 plane: row j, column i at (x, y) = ((i, j) + 0.5) * tile / size."""
    t = (np.arange(size) + 0.5) * tile / size
    x, y = np.meshgrid(t, t)
    P = np.column_stack([x.ravel(), y.ravel(), np.zeros(size * size)])
    return P, np.tile([0, 0, 1.0], (size * size, 1)), np.tile([1.0, 0, 0], (size * size, 1)), np.tile([0, 1.0, 0], (size * size, 1))


def _source(spec, size):
    from .library import texset, materials
    m = materials.load(spec['source'])
    sub = dict(spec.get('texset', {}), source=spec['source'], projection='z')
    if 'tile_m' in spec: sub['tile_m'] = float(spec['tile_m'])
    tile = float(texset.tile_size(sub, m)[0])
    sub['tile_m'] = tile                              # one tile of the scan exactly: the patch repeats seamlessly
    P, N, T, B = _patch(size, tile)
    g = texset.project(sub, P, N, T, B, tile / size)
    return tile, g['albedo'], g['rough'], g['normal'][:, :2]


def _procedural(spec, size):
    from . import material, bake
    tile = float(spec.get('tile_m', 0.5))
    P, N, _, _ = _patch(size, tile)
    texel = tile / size
    ctx = material.Ctx(P, N, np.ones(len(P)), np.zeros(len(P)), period=tile, texel=texel, period_y=True)
    alb, rough, _, h = material.synthesise(spec['procedural'], ctx)
    H = h.reshape(size, size)
    hx = (np.roll(H, -1, 1) - np.roll(H, 1, 1)) / (2 * texel)     # the tile wraps both ways
    hy = (np.roll(H, -1, 0) - np.roll(H, 1, 0)) / (2 * texel)
    n = np.dstack([-hx, -hy, np.ones_like(H)]); n /= np.linalg.norm(n, axis=-1, keepdims=True)
    return tile, alb, rough, n[..., :2].reshape(-1, 2)


def make(spec, unique_density):
    size = int(spec.get('size', 512))
    tile, alb, rough, tilt = (_source if 'source' in spec else _procedural)(spec, size)
    lum = (np.asarray(alb, float).reshape(size, size, 3) @ np.array([0.2126, 0.7152, 0.0722]))[..., None]
    R = np.asarray(rough, float).reshape(size, size, 1)
    XY = np.asarray(tilt, float).reshape(size, size, 2)
    sigma = size / tile / max(float(unique_density), 1e-6)        # one unique texel, in detail texels
    hp_l = lum / np.maximum(_blur(lum, sigma), 1e-4)
    hp_r = R / np.maximum(_blur(R, sigma), 1e-4)
    hp_n = XY - _blur(XY, sigma)
    img = np.dstack([np.clip(0.5 + hp_n / (2 * TILT), 0, 1), np.clip(hp_r / 2, 0, 1), np.clip(hp_l / 2, 0, 1)])
    meta = dict(tile_m=round(tile, 6), size=size, strength=float(spec.get('strength', 1)),
                density=round(size / tile, 1), highpass_texels=round(float(sigma), 3),
                **({'source': spec['source']} if 'source' in spec else {'procedural': True}))
    return img, meta


def weights(spec, names, facemat, glazing=False):
    """Per texel weight for the albedo alpha: `strength` where the texel's material takes detail, else 0."""
    take = spec.get('materials') or ([] if glazing else list(names))
    s = float(spec.get('strength', 1))
    ids = np.array([names.index(m) for m in take], int)
    return np.where(np.isin(facemat, ids), s, 0.0)
