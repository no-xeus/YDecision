"""yda.identity: files that test texture identity, from one built asset (benchmarks and tests only).

make(src, out_dir) -> {name: path}, each with the same group 0 as `src`, byte for byte:
  same     a copy under another name                          shares its texture set with src
  finer    albedo level 0 changed, its digest updated         the same small mips but other texels: must not share
  damaged  albedo level 0 changed, its digest left as it was  refused when that level is read
The old runtime keyed sets on group 0's mips alone and would have shared `finer` with `src`.
"""
import json, os
from . import export


def _albedo_level0(b):
    h = export.HEADER.unpack_from(b, 0)
    meta_at = meta_size = None
    for k in range(h[2]):
        t, g, idx, lvl, _, p0, p1, size, off = export.CHUNK.unpack_from(b, export.HEADER.size + k * export.CHUNK.size)
        if t == export.TEXM and idx == 0 and lvl == 0: tex = (off, size, g)
        if t == export.META: meta_at, meta_size = off, size
    return tex, meta_at, meta_size


def make(src, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    b = bytearray(open(src, 'rb').read())
    (off, size, group), meta_at, meta_size = _albedo_level0(b)
    if group == 0: raise ValueError('%s: level 0 is in group 0; build it larger' % src)
    stem = os.path.splitext(os.path.basename(src))[0]
    out = {}
    p = os.path.join(out_dir, stem + '_same.yda'); open(p, 'wb').write(b); out['same'] = p
    changed = bytearray(b)
    for i in range(off, off + size, 16): changed[i + 1] ^= 0x5a   # every block's endpoints: other colours, still valid BC7
    p = os.path.join(out_dir, stem + '_damaged.yda'); open(p, 'wb').write(changed); out['damaged'] = p
    meta = json.loads(bytes(b[meta_at:meta_at + meta_size]))
    old = meta['content']['textures']['albedo'][0]
    new = export.digest(changed[off:off + size])
    text = bytes(b[meta_at:meta_at + meta_size]).replace(old.encode(), new.encode())
    assert len(text) == meta_size, 'digests have one length, so nothing moves'
    changed[meta_at:meta_at + meta_size] = text
    # The whole-asset digest follows from the parts; it is recomputed the same way export.content() does.
    meta2 = json.loads(text)
    c = meta2['content']
    import hashlib
    hh = hashlib.blake2b(digest_size=16)
    for d in c['meshes'] + [x for n in export.SLOTS if n in c['textures'] for x in c['textures'][n]] + [c['collision']]: hh.update(bytes.fromhex(d))
    text = text.replace(c['asset'].encode(), hh.hexdigest().encode())
    changed[meta_at:meta_at + meta_size] = text
    p = os.path.join(out_dir, stem + '_finer.yda'); open(p, 'wb').write(changed); out['finer'] = p
    return out


def set_meta(path, meta):
    """Replace a file's metadata in place (tests of older and altered files). The new JSON must not be longer; it is
    padded with spaces, which JSON readers skip, so no chunk moves."""
    b = bytearray(open(path, 'rb').read())
    meta_at, meta_size = _meta(b)
    text = json.dumps(meta, separators=(',', ':')).encode()
    if len(text) > meta_size: raise ValueError('%s: new metadata is %d bytes longer' % (path, len(text) - meta_size))
    b[meta_at:meta_at + meta_size] = text + b' ' * (meta_size - len(text))
    open(path, 'wb').write(b)


def _meta(b):
    h = export.HEADER.unpack_from(b, 0)
    for k in range(h[2]):
        t, g, idx, lvl, _, p0, p1, size, off = export.CHUNK.unpack_from(b, export.HEADER.size + k * export.CHUNK.size)
        if t == export.META: return off, size
    raise ValueError('no metadata')


if __name__ == '__main__':
    import sys
    print(json.dumps(make(sys.argv[1], sys.argv[2]), indent=1))
