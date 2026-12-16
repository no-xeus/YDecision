"""yda.png: reads PNG files without a library, for imported textures and picture comparisons.

read(path or bytes) -> uint8 or uint16 array (h, w, c), c = 1 grey, 2 grey+alpha, 3 RGB, 4 RGBA (palettes expanded).
Bit depths 1-16, all five row filters, not interlaced (Adam7 files are refused with a message).
Sub and Up rows are undone with NumPy; Average and Paeth rows byte by byte in Python, which is the slow part.
"""
import struct, zlib
import numpy as np


def _paeth_row(line, up, bpp):
    out = bytearray(line)
    n = len(out)
    for x in range(n):
        a = out[x - bpp] if x >= bpp else 0
        b = up[x]
        c = up[x - bpp] if x >= bpp else 0
        p = a + b - c
        pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
        out[x] = (out[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
    return out


def _avg_row(line, up, bpp):
    out = bytearray(line)
    for x in range(len(out)):
        a = out[x - bpp] if x >= bpp else 0
        out[x] = (out[x] + ((a + up[x]) >> 1)) & 255
    return out


def read(src):
    data = src if isinstance(src, (bytes, bytearray)) else open(src, 'rb').read()
    name = '<bytes>' if isinstance(src, (bytes, bytearray)) else src
    if data[:8] != b'\x89PNG\r\n\x1a\n': raise ValueError('%s: not a PNG' % name)
    pos, idat, palette, trns = 8, [], None, None
    w = h = depth = colour = None
    while pos + 8 <= len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, colour, _, _, interlace = struct.unpack('>IIBBBBB', body)
            if interlace: raise ValueError('%s: interlaced PNG; save it without interlacing' % name)
        elif kind == b'PLTE': palette = np.frombuffer(body, np.uint8).reshape(-1, 3)
        elif kind == b'tRNS': trns = body
        elif kind == b'IDAT': idat.append(body)
        elif kind == b'IEND': break
        pos += 12 + n
    if w is None: raise ValueError('%s: no IHDR' % name)
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[colour]
    bits = depth * chans
    bpp = max(1, bits // 8)
    stride = (w * bits + 7) // 8
    raw = zlib.decompress(b''.join(idat))
    if len(raw) < h * (stride + 1): raise ValueError('%s: truncated image data' % name)
    rows = np.frombuffer(raw, np.uint8, h * (stride + 1)).reshape(h, stride + 1)
    out = np.zeros((h, stride), np.uint8)
    prev = np.zeros(stride, np.uint8)
    for y in range(h):
        f, line = rows[y, 0], rows[y, 1:]
        if f == 0: cur = line.copy()
        elif f == 1:   # Sub: a running sum per byte of a pixel, modulo 256
            cur = np.empty(stride, np.uint8)
            for k in range(bpp): cur[k::bpp] = np.cumsum(line[k::bpp], dtype=np.uint64).astype(np.uint8)
        elif f == 2: cur = (line.astype(np.uint16) + prev).astype(np.uint8)
        elif f == 3: cur = np.frombuffer(_avg_row(line.tobytes(), prev.tobytes(), bpp), np.uint8)
        elif f == 4: cur = np.frombuffer(_paeth_row(line.tobytes(), prev.tobytes(), bpp), np.uint8)
        else: raise ValueError('%s: unknown row filter %d' % (name, f))
        out[y] = cur
        prev = out[y]
    if depth == 16: img = out.view('>u2').reshape(h, w, chans).astype(np.uint16)
    elif depth == 8: img = out.reshape(h, w, chans)
    else:
        bitsx = np.unpackbits(out, axis=1)[:, :w * bits].reshape(h, w * chans, depth)
        vals = (bitsx * (1 << np.arange(depth - 1, -1, -1))).sum(-1).astype(np.uint8)
        img = vals.reshape(h, w, chans)
        if colour != 3: img = (img.astype(np.uint16) * 255 // ((1 << depth) - 1)).astype(np.uint8)
    if colour == 3:
        if palette is None: raise ValueError('%s: palette image without a palette' % name)
        rgb = palette[np.minimum(img[..., 0], len(palette) - 1)]
        if trns is not None:
            alpha = np.full(len(palette), 255, np.uint8); alpha[:len(trns)] = np.frombuffer(trns, np.uint8)[:len(palette)]
            img = np.concatenate([rgb, alpha[np.minimum(img[..., 0], len(palette) - 1)][..., None]], -1)
        else: img = rgb
    return img


def to_float(img):
    """Array from read() -> float in 0..1."""
    return img.astype(np.float64) / (65535.0 if img.dtype == np.uint16 else 255.0)
