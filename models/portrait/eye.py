# Step 4 of the portrait: the picture of an eye, made by rule (no photograph of an iris with a free licence was at hand).
#   python3 models/portrait/eye.py build/portrait
# The chart looks at the ball from the front: the distance from the middle is the angle from the axis, 90 degrees at the edge.
# Colours are linear here; the fourth value is the relief of the iris.
import sys, numpy as np
OUT = sys.argv[1]
N = 2048
rng = np.random.default_rng(11)
y, x = np.mgrid[0:N, 0:N].astype(np.float32)
x, y = (x + .5) / N * 2 - 1, 1 - (y + .5) / N * 2
r, a = np.hypot(x, y), np.arctan2(y, x)
step = lambda lo, hi, v: (lambda t: t * t * (3 - 2 * t))(np.clip((v - lo) / (hi - lo), 0, 1))
def polar(seed, spokes, rings, bend=0.):
    """Smooth noise on a grid of spokes and rings that closes on itself."""
    g = np.random.default_rng(seed).random((rings + 3, spokes)).astype(np.float32)
    u = ((a + bend) / (2 * np.pi) % 1) * spokes; v = np.clip(r / IRIS, 0, 1.3) * rings
    i, j = u.astype(int) % spokes, np.clip(v.astype(int), 0, rings + 1); fu, fv = u - np.floor(u), v - np.floor(v)
    fu, fv = fu * fu * (3 - 2 * fu), fv * fv * (3 - 2 * fv)
    return (g[j, i] * (1 - fu) + g[j, (i + 1) % spokes] * fu) * (1 - fv) + (g[np.minimum(j + 1, rings + 2), i] * (1 - fu) + g[np.minimum(j + 1, rings + 2), (i + 1) % spokes] * fu) * fv
IRIS = np.degrees(np.arcsin(6.05 / 16.0)) / 90     # of the chart, on a ball of 16 mm in the scan's measure
q = r / IRIS
wob = .10 * (polar(1, 24, 5) - .5) + .04 * (polar(2, 70, 8) - .5)
fine = polar(3, 420, 5, wob); mid = polar(4, 170, 5, wob * 1.4); wide = polar(5, 60, 4, wob)
thread = np.abs(polar(6, 130, 4, wob * 1.8) - .5) * 2
fibre = (1 - thread) ** 3 * .55 + fine * .30 + mid * .35
col_r = .43 + .05 * (polar(7, 30, 2) - .5)           # the collarette
inner = 1 - step(col_r - .05, col_r + .05, q)
ridge = np.exp(-((q - col_r) / .045) ** 2)
crypt = step(.62, .80, polar(8, 34, 5, wob)) * step(.42, .52, q) * (1 - step(.72, .88, q))
relief = np.clip(.45 + .45 * (fibre - .5) + .22 * ridge - .38 * crypt - .10 * inner, 0, 1)
# Grey-blue with a warm ring at the pupil: what is common with that skin and those brows.
outer = np.array([.115, .165, .185]); warm = np.array([.235, .150, .062]); deep = np.array([.030, .048, .060])
light = np.clip(fibre * 1.25 - .15, 0, 1)[..., None]
c = deep * (1 - light) + outer * 1.75 * light
m = np.clip(inner * 1.0 + ridge * .6 + .35 * (wide - .55) * (1 - step(.5, .8, q)), 0, 1)[..., None]
c = c * (1 - m * .8) + warm * (.45 + 1.0 * light) * m * .8
c *= (1 - .65 * crypt)[..., None]
c *= (1 - .80 * step(.80, 1.0, q + .03 * (mid - .5)))[..., None]       # the dark ring round it
pupil = 1 - step(.335, .365, q + .012 * (wide - .5))
c = c * (1 - pupil[..., None]) + .0015 * pupil[..., None]
relief = relief * (1 - pupil)
# The white: not white. Yellower and redder towards the corners, with veins that come from there and fork.
def cloud(f, s):
    g = np.random.default_rng(s).random((f + 2, f + 2)).astype(np.float32)
    u, v = (x + 1) / 2 * f, (y + 1) / 2 * f
    i, j = np.clip(u.astype(int), 0, f), np.clip(v.astype(int), 0, f); fu, fv = u - i, v - j
    fu, fv = fu * fu * (3 - 2 * fu), fv * fv * (3 - 2 * fv)
    return (g[j, i] * (1 - fu) + g[j, i + 1] * fu) * (1 - fv) + (g[j + 1, i] * (1 - fu) + g[j + 1, i + 1] * fu) * fv
mott = .5 * cloud(9, 1) + .3 * cloud(24, 2) + .2 * cloud(60, 3)
white = np.array([.60, .545, .50]) * (1 - .10 * (mott - .5))[..., None]
far = step(.34, .85, r) * (.35 + .65 * np.abs(np.cos(a)))
white = white * (1 - far[..., None] * np.array([.10, .30, .40]))
vein = np.zeros((N, N), np.float32)
def walk(p, way, w, left, deep_=0):
    for s in range(left):
        way = way + rng.normal(0, .16); p = p + np.array([np.cos(way), np.sin(way)]) * 2.2
        rr = np.hypot(*(p / (N / 2) - 1))
        if not (6 < p[0] < N - 6 and 6 < p[1] < N - 6) or rr < IRIS * 1.10: return
        k = int(w + 2); i, j = int(p[0]), int(p[1])
        yy, xx = np.mgrid[j - k:j + k + 1, i - k:i + k + 1]
        d = np.exp(-((xx - p[0]) ** 2 + (yy - p[1]) ** 2) / (w * w))
        fade = np.clip((rr - IRIS * 1.1) / .25, .15, 1)
        vein[j - k:j + k + 1, i - k:i + k + 1] = np.maximum(vein[j - k:j + k + 1, i - k:i + k + 1], d * fade)
        if deep_ < 3 and rng.random() < .022: walk(p.copy(), way + rng.choice([-1, 1]) * rng.uniform(.3, .8), w * .72, int(left * .5), deep_ + 1)
        w = max(w * .9985, .7)
for s in range(46):
    an = rng.choice([0, np.pi]) + rng.normal(0, .62); R = N / 2 * rng.uniform(.78, .96)
    walk(np.array([N / 2 + np.cos(an) * R, N / 2 + np.sin(an) * R]), an + np.pi + rng.normal(0, .35), rng.uniform(1.0, 2.5), rng.integers(90, 290))
white = white * (1 - vein[..., None] * np.array([.14, .55, .58]) * .75)
edge = step(.955, 1.075, q + .02 * (mid - .5))[..., None]
pic = c * (1 - edge) + white * edge
np.save(OUT + '/eye.npy', np.concatenate([pic, (relief * (1 - edge[..., 0]))[..., None]], 2).astype(np.float32))
