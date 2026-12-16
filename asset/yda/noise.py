"""yda.noise: deterministic, stateless noise in NumPy.

perlin(p, seed=0, period=None) -> (n,) roughly in [-1, 1]. p is (n, 3) in lattice units.
fbm(p, octaves=5, lacunarity=2, gain=0.5, seed=0, period=None) -> (n,) roughly in [-1, 1].
ridged(p, ...) -> (n,) in [0, 1], sharp crests (rock, cracks).
cells(p, seed=0, period=None) -> (n,) distance to the nearest feature point (Worley F1), about [0, 1].
period: per-axis integer lattice period, or None. A texture tiles along an axis when its period is an integer.
"""
import numpy as np

_GRAD = np.array([(1, 1, 0), (-1, 1, 0), (1, -1, 0), (-1, -1, 0), (1, 0, 1), (-1, 0, 1), (1, 0, -1), (-1, 0, -1),
                  (0, 1, 1), (0, -1, 1), (0, 1, -1), (0, -1, -1)], float)
_CORNERS = [(x, y, z) for x in (0, 1) for y in (0, 1) for z in (0, 1)]


def _hash(ix, iy, iz, seed):
    with np.errstate(over='ignore'):
        h = (ix.astype(np.uint32) * np.uint32(0x8DA6B343) + iy.astype(np.uint32) * np.uint32(0xD8163841)
             + iz.astype(np.uint32) * np.uint32(0xCB1AB31F) + np.uint32((seed * 0x165667B1) & 0xFFFFFFFF))
        h ^= h >> np.uint32(15); h *= np.uint32(0x2C1B3C6D)
        h ^= h >> np.uint32(12); h *= np.uint32(0x297A2D39)
        h ^= h >> np.uint32(15)
    return h


def _wrap(i, period, axis):
    if period is None or period[axis] is None: return i
    return np.mod(i, int(round(period[axis])))


def perlin(p, seed=0, period=None):
    p = np.asarray(p, float).reshape(-1, 3)
    i0 = np.floor(p).astype(np.int64)
    f = p - i0
    u = f * f * f * (f * (f * 6 - 15) + 10)
    out = np.zeros(len(p))
    for dx, dy, dz in _CORNERS:
        h = _hash(_wrap(i0[:, 0] + dx, period, 0), _wrap(i0[:, 1] + dy, period, 1), _wrap(i0[:, 2] + dz, period, 2), seed)
        g = _GRAD[h % 12]
        d = f - (dx, dy, dz)
        w = (u[:, 0] if dx else 1 - u[:, 0]) * (u[:, 1] if dy else 1 - u[:, 1]) * (u[:, 2] if dz else 1 - u[:, 2])
        out += w * (g * d).sum(1)
    return out


def _octaves(fn, p, octaves, lacunarity, gain, seed, period):
    p = np.asarray(p, float).reshape(-1, 3)
    total, amp, norm, freq = np.zeros(len(p)), 1.0, 0.0, 1.0
    for o in range(octaves):
        per = None if period is None else tuple(None if a is None else a * freq for a in period)
        total += amp * fn(p * freq, seed + 101 * o, per)
        norm += amp; amp *= gain; freq *= lacunarity
    return total / norm


def fbm(p, octaves=5, lacunarity=2.0, gain=0.5, seed=0, period=None):
    return _octaves(perlin, p, octaves, lacunarity, gain, seed, period)


def ridged(p, octaves=5, lacunarity=2.0, gain=0.5, seed=0, period=None):
    return _octaves(lambda q, s, per: (1 - np.abs(perlin(q, s, per))) ** 2, p, octaves, lacunarity, gain, seed, period)


def cells(p, seed=0, period=None):
    p = np.asarray(p, float).reshape(-1, 3)
    i0 = np.floor(p).astype(np.int64)
    best = np.full(len(p), 9.0)
    for dx in (-1, 0, 1):
        for dy in (-1, 0, 1):
            for dz in (-1, 0, 1):
                c = i0 + (dx, dy, dz)
                h = _hash(_wrap(c[:, 0], period, 0), _wrap(c[:, 1], period, 1), _wrap(c[:, 2], period, 2), seed)
                jitter = np.stack([(h & 1023) / 1023.0, ((h >> 10) & 1023) / 1023.0, ((h >> 20) & 1023) / 1023.0], 1)
                best = np.minimum(best, np.linalg.norm(c + jitter - p, axis=1))
    return np.clip(best, 0, 1)
