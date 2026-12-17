"""Cut the supplied MSF-33 three-view sheet (752 x 1063 px, kept local in Spacecraft/References/, never committed) into
one overlay picture per view for `yd-asset views --reference VIEW=PNG@METRES`.

The sheet draws each view at its own scale, so every crop carries its own span. Each crop is centred on that view's
silhouette and its outside is pure white page (the views tool outlines what is not page in cyan). The top view is
turned nose-up to match the views tool. The front view is a slight perspective from above: use it for lateral
positions (span, nacelles, gear track, fin cant), not heights; heights come from the side view.
"""
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "asset"))
from yda import png, texture  # noqa: E402

LENGTH, SPAN = 18.0, 14.1
# view: seed box and allowed region (x0, y0, x1, y1, sheet px), metres per sheet px
VIEWS = {
    "top": ((300, 590, 450, 640), (55, 372, 700, 860), LENGTH / 607),
    "left": ((300, 880, 450, 930), (45, 818, 715, 995), LENGTH / 660),
    "front": ((330, 280, 430, 330), (105, 228, 655, 412), SPAN / 532),
}


def _grow(solid, seed, region):
    x0, y0, x1, y1 = region
    allowed = np.zeros_like(solid)
    allowed[y0:y1, x0:x1] = solid[y0:y1, x0:x1]
    m = np.zeros_like(solid)
    sx0, sy0, sx1, sy1 = seed
    m[sy0:sy1, sx0:sx1] = allowed[sy0:sy1, sx0:sx1]
    while True:
        g = m | np.roll(m, 1, 0) | np.roll(m, -1, 0) | np.roll(m, 1, 1) | np.roll(m, -1, 1)
        g &= allowed
        if (g == m).all():
            return m
        m = g


def _outside(box):
    out = np.zeros_like(box)
    out[0, :] = out[-1, :] = out[:, 0] = out[:, -1] = True
    out &= ~box
    while True:
        g = (out | np.roll(out, 1, 0) | np.roll(out, -1, 0) | np.roll(out, 1, 1) | np.roll(out, -1, 1)) & ~box
        if (g == out).all():
            return out
        out = g


def crops(sheet, out):
    """Write out/{top,left,front}.png; return the views tool's --reference values (VIEW=PNG@METRES)."""
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    im = png.read(str(sheet))[..., :3].astype(np.uint8)
    if im.shape[:2] != (1063, 752):
        raise ValueError(f"{sheet}: expected the 752 x 1063 MSF-33 sheet, got {im.shape[1]} x {im.shape[0]}")
    h, w = im.shape[:2]
    # Not page, and not the sheet's red side band.
    solid = (im.min(2) < 225) & ~(im[..., 0].astype(int) - im[..., 1] > 6)
    solid[:, :40] = False
    refs = []
    for view, (seed, region, mpp) in VIEWS.items():
        m = _grow(solid, seed, region)
        if view == "front":     # the top view's wing tip touches the corner below the nose gear
            m[372:, 500:] = False
        ys, xs = np.nonzero(m)
        cx, cy = (xs.min() + xs.max() + 1) / 2, (ys.min() + ys.max() + 1) / 2
        half = int(max(xs.max() - xs.min(), ys.max() - ys.min()) * 0.6) + 4
        box = np.zeros((2 * half, 2 * half), bool)
        box[(ys - cy + half).astype(int), (xs - cx + half).astype(int)] = True
        iy, ix = np.nonzero(~_outside(box))      # the silhouette with its light markings filled in
        canvas = np.full((2 * half, 2 * half, 3), 255, np.uint8)
        sy = np.clip((iy + cy - half).astype(int), 0, h - 1)
        sx = np.clip((ix + cx - half).astype(int), 0, w - 1)
        canvas[iy, ix] = np.minimum(im[sy, sx], 240)
        if view == "top":
            canvas = np.rot90(canvas, -1).copy()
        path = out / f"{view}.png"
        texture.png(str(path), canvas)
        refs.append(f"{view}={path}@{2 * half * mpp:.4f}")
    return refs


if __name__ == "__main__":
    print(" ".join("--reference " + r for r in crops(sys.argv[1], sys.argv[2])))
