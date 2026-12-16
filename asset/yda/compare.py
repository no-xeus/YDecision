"""The CPU preview against the game's Vulkan picture of the same asset (Documentation/AssetAuthoring.md, benchmark).

`yd --asset-bench DIR` draws each benchmark asset alone with the preview's light, camera and texture level and lists
them in DIR/bench.jsonl; compare(DIR, assets) renders each again here and measures how alike they are:

  iou        overlap of the two silhouettes (1 = the same pixels covered)
  psnr       dB over the pixels both cover, sRGB 8 bit; 30 and up is close, 40 and up hard to tell apart
  psnr_4px   the same over 4 x 4 px blocks inside both silhouettes: the game antialiases edges and sub-pixel detail
             (4x MSAA) that the preview samples once per pixel, so shading is judged on this one
  mean_diff  average colour difference over those pixels, per channel (a sign of shifted brightness or tint)
  ssim       structural similarity of luminance over 8 x 8 windows inside both: texture and shading structure, which PSNR
             misses when only brightness differs, and the other way round
  ssim_2px   the same on 2 x 2 means (4 x 4 windows), which the gate uses, as it uses psnr_4px
  edges      F1 of edge pixels (outlines, seams, panel lines) agreeing within a pixel: a moved or missing detail

and writes DIR/compare_<id>_diff.png: the preview, the game's picture, and their difference four times over.
"""
import json, os, struct, zlib
import numpy as np
from . import export, preview, texture

IOU, PSNR, SSIM, EDGES = 0.97, 30.0, 0.90, 0.6   # what counts as the same picture


def read_png(path):
    """Any 8-bit PNG as uint8 (h, w, c), through yda.png (every row filter)."""
    from . import png
    return png.read(path)


def luminance(img):
    a = np.asarray(img, float)
    return a[..., :3] @ [0.2126, 0.7152, 0.0722] if a.ndim == 3 else a


def _box(x, k):
    """Means over k x k windows, one per pixel whose window fits (valid), by summed areas."""
    c = np.cumsum(np.cumsum(np.pad(x, ((1, 0), (1, 0))), 0), 1)
    return (c[k:, k:] - c[:-k, k:] - c[k:, :-k] + c[:-k, :-k]) / (k * k)


def ssim(a, b, mask=None, k=8):
    """Structural similarity of two pictures' luminance (8 bit scale), 8 x 8 windows, over windows wholly in `mask`."""
    x, y = luminance(a), luminance(b)
    C1, C2 = (0.01 * 255) ** 2, (0.03 * 255) ** 2
    mx, my = _box(x, k), _box(y, k)
    vx, vy, cxy = _box(x * x, k) - mx ** 2, _box(y * y, k) - my ** 2, _box(x * y, k) - mx * my
    s = ((2 * mx * my + C1) * (2 * cxy + C2)) / ((mx ** 2 + my ** 2 + C1) * (vx + vy + C2))
    if mask is not None:
        inside = _box(mask.astype(float), k) > 0.999
        return float(s[inside].mean()) if inside.any() else float('nan')
    return float(s.mean())


def edges(img, frac=0.25):
    """Where the luminance gradient is over `frac` of the picture's largest: outlines, seams, panel lines."""
    l = luminance(img)
    gx = np.zeros_like(l); gy = np.zeros_like(l)
    gx[:, 1:-1] = l[:, 2:] - l[:, :-2]; gy[1:-1] = l[2:] - l[:-2]
    g = np.hypot(gx, gy)
    return g > frac * max(float(g.max()), 1e-9)


def edge_f1(a, b, mask=None, tol=1):
    """How well the edges of two pictures agree: F1 of edge pixels found within `tol` px of one in the other."""
    ea, eb = edges(a), edges(b)
    if mask is not None: ea &= mask; eb &= mask
    def grow(e):
        out = e.copy()
        for dy in range(-tol, tol + 1):
            for dx in range(-tol, tol + 1): out |= np.roll(np.roll(e, dy, 0), dx, 1)
        return out
    if not ea.any() and not eb.any(): return 1.0
    precision = (eb & grow(ea)).sum() / max(eb.sum(), 1)
    recall = (ea & grow(eb)).sum() / max(ea.sum(), 1)
    return float(2 * precision * recall / max(precision + recall, 1e-9))


def compare_one(yda_path, png_path, eye, target, size, out=None):
    a = export.read(yda_path)
    maps = preview._maps(a, size)
    cpu, mask = preview.render(a['lods'][0], maps, np.asarray(eye, float), np.asarray(target, float), size, size, with_mask=True)
    cpu8 = texture.to8(preview._tone(cpu)).astype(np.uint8)
    gpu8 = read_png(png_path)[..., :3]
    if gpu8.shape[:2] != (size, size): raise ValueError('%s is %s, not %d px square' % (png_path, gpu8.shape[:2], size))
    bg = np.median(np.concatenate([gpu8[0], gpu8[-1], gpu8[:, 0], gpu8[:, -1]]), 0)
    drawn = (np.abs(gpu8.astype(int) - bg).max(-1) > 2)
    both = mask & drawn
    iou = both.sum() / max((mask | drawn).sum(), 1)
    d = cpu8[both].astype(float) - gpu8[both].astype(float)
    db = lambda e: 10 * np.log10(65025.0 / max(float((e ** 2).mean()) if e.size else 65025.0, 1e-9))
    psnr = db(d)
    k = 4
    n = size // k
    blocks = lambda x: x[:n * k, :n * k].reshape(n, k, n, k, -1).mean((1, 3))
    full = blocks(both[..., None].astype(float))[..., 0] == 1
    psnr4 = db((blocks(cpu8.astype(float)) - blocks(gpu8.astype(float)))[full])
    if out:
        diff = np.zeros_like(cpu8)
        diff[both] = np.clip(np.abs(d) * 4, 0, 255).astype(np.uint8)
        diff[mask ^ drawn] = (255, 0, 255)   # covered in one picture only
        texture.png(out, np.concatenate([cpu8, gpu8, diff], 1))
    sim = ssim(cpu8, gpu8, both)
    # As psnr_4px: the game's antialiasing of sub-pixel detail is not a difference, so the gate looks at 2 x 2 means.
    h2 = size // 2 * 2
    half = lambda x: x[:h2, :h2].astype(float).reshape(h2 // 2, 2, h2 // 2, 2, -1).mean((1, 3))
    sim2 = ssim(half(cpu8), half(gpu8), half(both[..., None])[..., 0] == 1, k=4)
    ef = edge_f1(cpu8, gpu8, both)
    return dict(iou=float(iou), psnr=float(psnr), psnr_4px=float(psnr4), ssim=sim, ssim_2px=sim2, edges=ef,
                mean_diff=[float(x) for x in (d.mean(0) if both.any() else (0, 0, 0))],
                pixels=int(both.sum()), ok=bool(iou >= IOU and psnr4 >= PSNR and sim2 >= SSIM and ef >= EDGES))


def compare(bench_dir, assets_dir):
    rows = []
    for line in open(os.path.join(bench_dir, 'bench.jsonl')):
        r = json.loads(line)
        if 'compare' not in r: continue
        name = r['compare']
        res = compare_one(os.path.join(assets_dir, name + '.yda'), os.path.join(bench_dir, r['png']), r['eye'], r['target'], r['size'],
                          os.path.join(bench_dir, 'compare_%s_diff.png' % name))
        rows.append(dict(id=name, **res))
    return rows
