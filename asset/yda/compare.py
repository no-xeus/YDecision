"""The CPU preview against the game's Vulkan picture of the same asset (Documentation/AssetAuthoring.md, benchmark).

`yd --asset-bench DIR` draws each benchmark asset alone with the preview's light, camera and texture level and lists
them in DIR/bench.jsonl; compare(DIR, assets) renders each again here and measures how alike they are:

  iou        overlap of the two silhouettes (1 = the same pixels covered)
  psnr       dB over the pixels both cover, sRGB 8 bit; 30 and up is close, 40 and up hard to tell apart
  psnr_4px   the same over 4 x 4 px blocks inside both silhouettes: the game antialiases edges and sub-pixel detail
             (4x MSAA) that the preview samples once per pixel, so shading is judged on this one
  mean_diff  average colour difference over those pixels, per channel (a sign of shifted brightness or tint)

and writes DIR/compare_<id>_diff.png: the preview, the game's picture, and their difference four times over.
"""
import json, os, struct, zlib
import numpy as np
from . import export, preview, texture

IOU, PSNR = 0.97, 30.0   # what counts as the same picture


def read_png(path):
    """8-bit grey, RGB or RGBA PNG, as uint8 (h, w, c)."""
    data = open(path, 'rb').read()
    if data[:8] != b'\x89PNG\r\n\x1a\n': raise ValueError(path + ': not a PNG')
    pos, idat, w = 8, b'', None
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', body)
            if depth != 8 or interlace: raise ValueError(path + ': only 8-bit, not interlaced')
            c = {0: 1, 2: 3, 4: 2, 6: 4}[colour]
        elif kind == b'IDAT': idat += body
        pos += 12 + n
    raw = np.frombuffer(zlib.decompress(idat), np.uint8).reshape(h, 1 + w * c)
    out = np.zeros((h, w * c), np.int32)
    for y in range(h):
        f, line = raw[y, 0], raw[y, 1:].astype(np.int32)
        up = out[y - 1] if y else np.zeros(w * c, np.int32)
        if f == 0: out[y] = line
        elif f == 2: out[y] = (line + up) & 255
        else:
            row = np.zeros(w * c, np.int32)
            for x in range(w * c):
                left = row[x - c] if x >= c else 0
                ul = up[x - c] if x >= c else 0
                if f == 1: p = left
                elif f == 3: p = (left + up[x]) >> 1
                else:
                    pa, pb, pc = abs(up[x] - ul), abs(left - ul), abs(left + up[x] - 2 * ul)
                    p = left if pa <= pb and pa <= pc else up[x] if pb <= pc else ul
                row[x] = (line[x] + p) & 255
            out[y] = row
    return out.astype(np.uint8).reshape(h, w, c)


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
    return dict(iou=float(iou), psnr=float(psnr), psnr_4px=float(psnr4), mean_diff=[float(x) for x in (d.mean(0) if both.any() else (0, 0, 0))],
                pixels=int(both.sum()), ok=bool(iou >= IOU and psnr4 >= PSNR))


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
