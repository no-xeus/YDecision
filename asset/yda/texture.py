"""yda.texture: PNG output, mip chains and block compression.

The BC7 (mode 6) and BC5 encoders are the portrait pipeline's own (models/portrait/pack.py), read from that file
without running it, so both pipelines compress the same way. Decoders here read back exactly what they write.
  png(path, img)                 8-bit PNG, img (H, W[, C]) float in [0, 1] or uint8
  mips(a)                        [a, a/2, ..., 4x4] by box filter; a is (n, n, c) float, n a power of two
  encode(kind, a) -> (vk format, [bytes per level])   kind: 'albedo' (linear rgb -> BC7 sRGB),
                                 'normal' (tangent xyz -> BC5 xy), 'orm' (ao, roughness, metal -> BC7 linear)
  decode(vk format, data, n) -> (n, n, 4) uint8 for BC7, (n, n, 2) for BC5
  srgb(c), linear(c)
"""
import ast, os, struct, zlib
import numpy as np

BC7_SRGB, BC7_UNORM, BC5_UNORM = 146, 145, 141      # VkFormat values
_PACK = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'models', 'portrait', 'pack.py')
_enc = None


def _encoders():
    global _enc
    if _enc is None:
        tree = ast.parse(open(_PACK).read())
        keep = [n for n in tree.body if (isinstance(n, ast.FunctionDef) and n.name in ('blocks', 'bc7', 'bc4', 'bc5'))
                or (isinstance(n, ast.Assign) and any(getattr(t, 'id', '') == 'WEIGHT' for t in n.targets))]
        ns = {'np': np}
        exec(compile(ast.Module(keep, []), _PACK, 'exec'), ns)
        _enc = ns
    return _enc


srgb = lambda c: np.where(c <= .0031308, c * 12.92, 1.055 * np.maximum(c, 1e-9) ** (1 / 2.4) - .055)
linear = lambda c: np.where(c <= .04045, c / 12.92, ((c + .055) / 1.055) ** 2.4)
to8 = lambda a: np.round(np.clip(a, 0, 1) * 255)


def png(path, img):
    a = np.asarray(img)
    if a.dtype != np.uint8: a = to8(a).astype(np.uint8)
    if a.ndim == 2: a = a[..., None]
    h, w, c = a.shape
    kind = {1: 0, 2: 4, 3: 2, 4: 6}[c]
    raw = b''.join(b'\0' + a[y].tobytes() for y in range(h))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, kind, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def mips(a):
    out = [np.asarray(a, np.float32)]
    while out[-1].shape[0] > 4:
        x = out[-1]
        out.append((x[::2, ::2] + x[1::2, ::2] + x[::2, 1::2] + x[1::2, 1::2]) / 4)
    return out


def _renorm(n):
    return n / np.maximum(np.linalg.norm(n, axis=-1, keepdims=True), 1e-9)


def encode(kind, a):
    e = _encoders()
    levels = mips(a)
    if kind == 'albedo':   # a fourth channel is the detail weight (linear), else opaque
        prep = lambda x: np.concatenate([to8(srgb(x[..., :3])), to8(x[..., 3:4]) if x.shape[-1] > 3 else np.full(x.shape[:2] + (1,), 255.0)], 2)
        return BC7_SRGB, [e['bc7'](prep(x)) for x in levels]
    if kind == 'orm':
        prep = lambda x: np.concatenate([to8(x[..., :3]), np.full(x.shape[:2] + (1,), 255.0)], 2)
        return BC7_UNORM, [e['bc7'](prep(x)) for x in levels]
    if kind == 'detail':   # tilt, roughness and albedo ratios, linear (yda.detail)
        return BC7_UNORM, [e['bc7'](to8(x[..., :4])) for x in levels]
    if kind == 'normal':   # renormalised per level, so distant mips do not flatten
        return BC5_UNORM, [e['bc5'](to8(_renorm(x)[..., :2] * 0.5 + 0.5)) for x in levels]
    raise ValueError(kind)


def _unblock(B, n, c):
    return B.reshape(n // 4, n // 4, 4, 4, c).transpose(0, 2, 1, 3, 4).reshape(n, n, c)


_W = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64], np.int64)


def decode(fmt, data, n):
    if fmt in (BC7_SRGB, BC7_UNORM):
        q = np.frombuffer(data, '<u8').reshape(-1, 2)
        lo, hi = q[:, 0], q[:, 1]
        if ((lo & np.uint64(0x7f)) != 64).any(): raise ValueError('only BC7 mode 6 is read')
        ends = np.zeros((len(q), 2, 4), np.int64)
        at = 7
        for c in range(4):
            for k in range(2):
                ends[:, k, c] = ((lo >> np.uint64(at)) & np.uint64(0x7f)).astype(np.int64); at += 7
        ends[:, 0] = ends[:, 0] * 2 + (lo >> np.uint64(63)).astype(np.int64)[:, None]
        ends[:, 1] = ends[:, 1] * 2 + (hi & np.uint64(1)).astype(np.int64)[:, None]
        idx = np.zeros((len(q), 16), np.int64)
        at = 1
        for k in range(16):
            bits = 3 if k == 0 else 4
            idx[:, k] = ((hi >> np.uint64(at)) & np.uint64((1 << bits) - 1)).astype(np.int64); at += bits
        w = _W[idx][..., None]
        px = ((64 - w) * ends[:, :1] + w * ends[:, 1:] + 32) >> 6
        return _unblock(px.astype(np.uint8), n, 4)
    if fmt == BC5_UNORM:
        q = np.frombuffer(data, '<u8').reshape(-1, 2)
        ch = []
        for c in range(2):
            w = q[:, c]
            r0, r1 = (w & np.uint64(255)).astype(np.int64), ((w >> np.uint64(8)) & np.uint64(255)).astype(np.int64)
            code = np.stack([((w >> np.uint64(16 + 3 * i)) & np.uint64(7)).astype(np.int64) for i in range(16)], 1)
            pal = np.zeros((len(q), 8))
            pal[:, 0], pal[:, 1] = r0, r1
            big = r0 > r1
            for i in range(2, 8):
                pal[:, i] = np.where(big, ((8 - i) * r0 + (i - 1) * r1) / 7, np.where(i < 6, ((6 - i) * r0 + (i - 1) * r1) / 5, 0 if i == 6 else 255))
            ch.append(np.take_along_axis(pal, code, 1))
        return _unblock(np.round(np.stack(ch, -1)).astype(np.uint8), n, 2)
    raise ValueError(fmt)


def psnr(a, b):
    mse = np.mean((np.asarray(a, float) - np.asarray(b, float)) ** 2)
    return 99.0 if mse == 0 else float(10 * np.log10(255 ** 2 / mse))
