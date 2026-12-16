"""yda.inspect: automated checks of the game's pictures (`yd --asset-bench`, `--asset-stream`, `--asset-assembly`,
`--asset-diverse`), so that a broken frame fails a run instead of waiting for someone to look.

check(png) -> report with, for each picture:
  BLANK      the picture has structure (luminance spread over 2 levels): not a cleared or one-colour frame
  EXPOSURE   mean luminance within 15..240 (8 bit): not black, not white
  CLIPPED    under 3 % of pixels burnt out (all channels 254 or more), under 8 % crushed to black (all 2 or less)
  MAGENTA    under 0.05 % of pixels the debug magenta (255, 0, 255) that marks a missing texture or a NaN
  NAN_BLOCKS no 8 x 8 block of one exact colour standing out from its surroundings (holes, lost tiles), 0.5 % at most
against(a, b) -> ssim, edges and the share of pixels that changed by more than 8 levels: how far a picture is from a
reference (a previous run, or the same scene under other settings).
"""
import glob, json, os
import numpy as np
from . import png
from .compare import ssim, edge_f1, luminance


def _grade(code, value, ok, limit, msg):
    return dict(code=code, status='pass' if ok else 'fail', value=round(float(value), 5), limit=limit, **({} if ok else {'msg': msg}))


def check(path):
    img = png.read(path)[..., :3].astype(np.int32)
    l = luminance(img)
    n = l.size
    out = [_grade('BLANK', l.std(), l.std() > 2, 2, 'no structure: a cleared or one-colour frame'),
           _grade('EXPOSURE', l.mean(), 15 <= l.mean() <= 240, [15, 240], 'mean luminance out of range: black or white frame')]
    burnt = (img >= 254).all(-1).mean(); crushed = (img <= 2).all(-1).mean()
    out.append(_grade('CLIPPED', max(burnt / 0.03, crushed / 0.08), burnt < 0.03 and crushed < 0.08, 1, 'too much burnt out (%.1f %%) or crushed (%.1f %%)' % (100 * burnt, 100 * crushed)))
    mag = ((img[..., 0] >= 250) & (img[..., 1] <= 5) & (img[..., 2] >= 250)).mean()
    out.append(_grade('MAGENTA', mag, mag < 5e-4, 5e-4, 'debug magenta: a missing texture or NaN'))
    h, w = l.shape[0] // 8 * 8, l.shape[1] // 8 * 8
    b = img[:h, :w].reshape(h // 8, 8, w // 8, 8, 3)
    flat = (b.max((1, 3)) == b.min((1, 3))).all(-1)
    mean = b.mean((1, 3))
    around = (np.roll(mean, 1, 0) + np.roll(mean, -1, 0) + np.roll(mean, 1, 1) + np.roll(mean, -1, 1)) / 4
    odd = flat & (np.abs(mean - around).max(-1) > 40)
    out.append(_grade('NAN_BLOCKS', odd.mean(), odd.mean() <= 0.005, 0.005, '%d flat blocks unlike their surroundings' % odd.sum()))
    status = 'fail' if any(c['status'] == 'fail' for c in out) else 'pass'
    return dict(file=os.path.basename(path), status=status, checks=out, mean_luminance=round(float(l.mean()), 2))


def against(a_path, b_path):
    a, b = png.read(a_path)[..., :3], png.read(b_path)[..., :3]
    if a.shape != b.shape: raise ValueError('%s and %s differ in size' % (a_path, b_path))
    changed = (np.abs(a.astype(int) - b.astype(int)).max(-1) > 8).mean()
    return dict(ssim=round(ssim(a, b), 4), edges=round(edge_f1(a, b), 4), changed=round(float(changed), 4))


def folder(d, reference=None):
    rows = []
    for p in sorted(glob.glob(os.path.join(d, '*.png'))):
        if p.endswith('_diff.png'): continue
        r = check(p)
        if reference and os.path.exists(os.path.join(reference, os.path.basename(p))):
            r['against'] = against(os.path.join(reference, os.path.basename(p)), p)
        rows.append(r)
    return rows
