"""Geometry helpers for authored spacecraft recipes: smooth curves, airfoils, lifting-surface lofts, bodies of revolution.

Everything returns plain lists (JSON-ready) in ship axes: x starboard, y up, z aft (nose at -z), metres.
These helpers write native yd-asset shapes (loft, lathe, tube, box, hull); nothing here bypasses the asset pipeline.
"""
import math


def lerp(a, b, t):
    return a + (b - a) * t


def smooth(t):
    t = min(max(t, 0.0), 1.0)
    return t * t * (3 - 2 * t)


def pchip(xs, ys, x):
    """Monotone cubic through (xs, ys) at x; clamps outside."""
    n = len(xs)
    if x <= xs[0]: return ys[0]
    if x >= xs[-1]: return ys[-1]
    k = max(i for i in range(n - 1) if xs[i] <= x)
    h = [xs[i + 1] - xs[i] for i in range(n - 1)]
    d = [(ys[i + 1] - ys[i]) / h[i] for i in range(n - 1)]
    def slope(i):
        if i == 0: return d[0]
        if i == n - 1: return d[-1]
        a, b = d[i - 1], d[i]
        if a * b <= 0: return 0.0
        w1, w2 = 2 * h[i] + h[i - 1], h[i] + 2 * h[i - 1]
        return (w1 + w2) / (w1 / a + w2 / b)
    t = (x - xs[k]) / h[k]
    m0, m1 = slope(k) * h[k], slope(k + 1) * h[k]
    return ((2 * t ** 3 - 3 * t ** 2 + 1) * ys[k] + (t ** 3 - 2 * t ** 2 + t) * m0 +
            (-2 * t ** 3 + 3 * t ** 2) * ys[k + 1] + (t ** 3 - t ** 2) * m1)


def curve(table):
    """table: [(x, value), ...] -> f(x) by monotone cubic."""
    xs = [p[0] for p in table]; ys = [p[1] for p in table]
    return lambda x: pchip(xs, ys, x)


def r3(p, nd=4):
    return [round(float(v), nd) for v in p]


# ---- airfoils

def thickness(x, t):
    """Half thickness of a symmetric 4-digit section at chord fraction x (0 leading edge), thickness ratio t."""
    x = min(max(x, 0.0), 1.0)
    return 5 * t * (0.2969 * math.sqrt(x) - 0.1260 * x - 0.3516 * x ** 2 + 0.2843 * x ** 3 - 0.1036 * x ** 4)


def airfoil_ring(n, t, a=0.0, b=1.0):
    """Closed ring of 2n - 1 points (u chord fraction, v thickness / chord) over the chord span a..b of a symmetric
    section of ratio t: from the trailing side over the top to the leading side and back underneath. A span that starts
    aft of 0 (a control surface behind its hinge) gets a round nose of the local thickness; one that ends before 1 (a
    fixed surface ahead of its hinge) a flat spar face. Every ring of the same n has the same count, for lofts."""
    us = [a + (b - a) * (0.5 - 0.5 * math.cos(math.pi * i / (n - 1))) for i in range(n)]
    r = thickness(a, t) if a > 1e-6 else 0.0
    def h(u):
        if r > 0 and u < a + r:
            k = (u - a) / r
            return r * math.sqrt(max(0.0, 1 - (1 - k) ** 2))
        return thickness(u, t)
    upper = [(u, h(u)) for u in reversed(us)]
    lower = [(u, -h(u)) for u in us[1:]]
    return upper + lower


def surface_section(le, te, up, ring, chord_axis=None):
    """Points of an airfoil ring placed between leading point le and trailing point te, thickness along `up`."""
    c = [te[i] - le[i] for i in range(3)]
    return [r3([le[i] + c[i] * u + up[i] * v * math.dist(le, te) for i in range(3)]) for (u, v) in ring]


def unit(v):
    l = math.sqrt(sum(x * x for x in v)) or 1.0
    return [x / l for x in v]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def sub(a, b): return [a[i] - b[i] for i in range(3)]
def add(a, b): return [a[i] + b[i] for i in range(3)]
def mul(a, s): return [a[i] * s for i in range(3)]


def mirror_x(p): return [-p[0], p[1], p[2]]
