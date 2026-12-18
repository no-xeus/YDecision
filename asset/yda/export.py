"""yda.export: the .yda container. Little-endian; asset/runtime/yda.h reads the same layout.

Header, 64 bytes:
  u32 magic 'YDA1'  u32 version  u32 chunk count  u32 flags
  f32 bounds min[3]  f32 bounds max[3]  f32 radius (about the bounds centre)
  u32 lod count  u32 texture count  u32 group count  u32 reserved[2]
Chunk table, 32 bytes each:
  u32 type  u16 group  u16 index  u16 level  u16 reserved  u32 p0  u32 p1  u32 size  u64 offset
  META  JSON metadata (index 0)                         COLL  collision shapes
  MESH  index = LOD, p0 vertices, p1 indices            TEXM  index = slot, level = mip, p0 VkFormat, p1 width
Groups are what streaming reads in one go. Group 0 holds META, COLL, the coarsest LOD and the small mips, so it alone
is a complete, drawable asset; every further group adds the next finer LOD and the next larger mip.
Each group starts on a 4096-byte boundary; chunks are 16-byte aligned.
MESH payload: u32 vertices, u32 indices, u32 ranges, u32 flags (1 = 16-bit indices), f32 error_m, f32 distance_m, u32[2]
  ranges (u32 material, u32 first index, u32 index count), padded to 16; vertices (32 bytes); indices, padded to 16.
Vertex, 32 bytes: f32 position[3]; u32 normal (octahedral snorm16 x | y << 16, as shaders/common.glsl unpacks);
  u32 tangent (A2B10G10R10 snorm: xyz, w = bitangent sign); f16 uv0[2]; f16 uv1[2]; u8 colour[4] (r = ambient occlusion,
  g = convexity, b, a reserved).
COLL payload: u32 count, u32[3]; per shape u32 type (0 box, 1 hull, 2 mesh), u32 points, u32 triangles, u32 0, then
  box: f32 centre[3], half[3], rotation xyzw[4]; hull/mesh: f32 points[3n], u32 triangles[3m].
META "content" (added in tool 1.1; older files lack it and stay readable): BLAKE2b-128 hex digests of every payload,
  {"meshes": [per LOD, finest first], "textures": {slot: [per level, level 0 first]}, "collision": d, "asset": d over all
  of them in that order}. The runtime keys shared texture sets on all levels and checks each payload against its digest.
"""
import hashlib, json, struct
import numpy as np

MAGIC, VERSION = 0x31414459, 1
HEADER = struct.Struct('<4I3f3ff3I2I')
CHUNK = struct.Struct('<I4H3IQ')
MESH_HEAD = struct.Struct('<4I2f2I')
VERTEX = np.dtype([('p', '<f4', 3), ('n', '<u4'), ('t', '<u4'), ('uv0', '<f2', 2), ('uv1', '<f2', 2), ('c', 'u1', 4)])
assert HEADER.size == 64 and CHUNK.size == 32 and VERTEX.itemsize == 32 and MESH_HEAD.size == 32
fourcc = lambda s: struct.unpack('<I', s.encode())[0]
META, COLL, MESH, TEXM = (fourcc(s) for s in ('META', 'COLL', 'MESH', 'TEXM'))
NAMES = {META: 'META', COLL: 'COLL', MESH: 'MESH', TEXM: 'TEXM'}
SLOTS = ('albedo', 'normal', 'orm', 'detail')   # detail only where the recipe asks for it (yda.detail)


def oct_pack(n):
    n = n / np.abs(n).sum(1, keepdims=True)
    e = n[:, :2].copy(); neg = n[:, 2] < 0
    e[neg] = (1 - np.abs(n[neg][:, [1, 0]])) * np.where(n[neg][:, :2] >= 0, 1, -1)
    q = np.round(np.clip(e, -1, 1) * 32767).astype(np.int16).view(np.uint16).astype(np.uint32)
    return q[:, 0] | q[:, 1] << 16


def oct_unpack(u):
    xy = np.stack([(u & 0xffff).astype(np.uint16).view(np.int16), (u >> 16).astype(np.uint16).view(np.int16)], 1) / 32767
    z = 1 - np.abs(xy).sum(1, keepdims=True)
    xy = np.where(z < 0, (1 - np.abs(xy[:, ::-1])) * np.where(xy >= 0, 1, -1), xy)
    n = np.column_stack([xy, z])
    return n / np.linalg.norm(n, axis=1, keepdims=True)


def snorm10_pack(t):
    q = lambda x, bits: (np.round(np.clip(x, -1, 1) * ((1 << (bits - 1)) - 1)).astype(np.int64) & ((1 << bits) - 1)).astype(np.uint32)
    return q(t[:, 0], 10) | q(t[:, 1], 10) << 10 | q(t[:, 2], 10) << 20 | q(t[:, 3], 2) << 30


def snorm10_unpack(u):
    def f(shift, bits):
        v = ((u >> shift) & ((1 << bits) - 1)).astype(np.int64)
        v = np.where(v >= 1 << (bits - 1), v - (1 << bits), v)
        return np.maximum(v / ((1 << (bits - 1)) - 1), -1)
    return np.column_stack([f(0, 10), f(10, 10), f(20, 10), f(30, 2)])


def _pad(b, n=16): return b + b'\0' * (-len(b) % n)


def mesh_payload(R, colour, error_m, distance_m):
    v = np.zeros(len(R['P']), VERTEX)
    v['p'] = R['P']; v['n'] = oct_pack(R['N']); v['t'] = snorm10_pack(R['Tn'])
    v['uv0'] = R['UV0']; v['uv1'] = R['UV1']; v['c'] = colour
    small = len(v) <= 65535
    idx = R['I'].ravel().astype('<u2' if small else '<u4')
    head = MESH_HEAD.pack(len(v), len(idx), len(R['ranges']), int(small), error_m, distance_m, 0, 0)
    ranges = b''.join(struct.pack('<3I', *r) for r in R['ranges'])
    return head + _pad(ranges) + v.tobytes() + _pad(idx.tobytes())


def coll_payload(shapes):
    out = [struct.pack('<4I', len(shapes), 0, 0, 0)]
    for s in shapes:
        if s['type'] == 'box':
            out.append(struct.pack('<4I', 0, 0, 0, 0) + struct.pack('<10f', *s['center'], *s['half'], *s['rot']))
        else:
            P = np.asarray(s['points'], '<f4'); T = np.asarray(s['tris'], '<u4')
            out.append(struct.pack('<4I', 1 if s['type'] == 'hull' else 2, len(P), len(T), 0) + P.tobytes() + T.tobytes())
    return b''.join(out)


def digest(b): return hashlib.blake2b(bytes(b), digest_size=16).hexdigest()


def content(lods_payloads, textures, coll):
    """The META "content" object: digests of each mesh (finest first), texture level and the collision payload."""
    c = dict(meshes=[digest(b) for b in lods_payloads],
             textures={name: [digest(d) for d in levels] for name, (fmt, width, levels) in textures.items()},
             collision=digest(coll))
    h = hashlib.blake2b(digest_size=16)
    for d in c['meshes'] + [x for n in SLOTS if n in c['textures'] for x in c['textures'][n]] + [c['collision']]: h.update(bytes.fromhex(d))
    c['asset'] = h.hexdigest()
    return c


def write(path, meta, lods, textures, shapes):
    """lods: [dict(R=render streams, colour=(n,4) u8, error_m, distance_m)] finest first.
    textures: {slot name: (vk format, width, [bytes per mip])}. meta: dict, written as JSON."""
    L = len(lods)
    items = []   # (group, order, type, index, level, p0, p1, payload)
    meshes = [mesh_payload(l['R'], l['colour'], l['error_m'], l['distance_m']) for l in lods]
    for i, l in enumerate(lods):
        items.append((L - 1 - i, 2, MESH, i, 0, len(l['R']['P']), l['R']['I'].size, meshes[i]))
    for name, (fmt, width, levels) in textures.items():
        slot = SLOTS.index(name)
        for m, data in enumerate(levels):
            items.append((max(0, L - 1 - m), 3 + slot, TEXM, slot, m, fmt, max(width >> m, 1), data))
    coll = coll_payload(shapes)
    items.append((0, 1, COLL, 0, 0, len(shapes), 0, coll))
    items.sort(key=lambda x: (x[0], x[1], -x[4]))
    # META goes first; it lists the groups, so lay out everything else, then size META to fit.
    meta = dict(meta)
    meta['content'] = content(meshes, textures, coll)
    for attempt in range(3):
        meta_bytes = json.dumps(meta, separators=(',', ':'), sort_keys=True).encode()
        n = len(items) + 1
        at = HEADER.size + n * CHUNK.size
        table, body, groups = [], [], []
        at = (at + 15) // 16 * 16
        layout = [(0, 0, META, 0, 0, 0, 0, meta_bytes)] + items
        offs, cur_group = [], -1
        for g, _o, t, idx, lvl, p0, p1, payload in layout:
            if g != cur_group:
                if g > 0 or cur_group >= 0: at = (at + 4095) // 4096 * 4096
                groups.append([at, 0]); cur_group = g
            offs.append(at)
            at += len(payload); at = (at + 15) // 16 * 16
            groups[-1][1] = at - groups[-1][0]
        groups[0][1] += groups[0][0]; groups[0][0] = 0   # group 0 starts with the header
        want = [dict(offset=o, size=s) for o, s in groups]
        if meta.get('groups') == want: break
        meta['groups'] = want
    lo, hi = np.asarray(meta['bounds']['min']), np.asarray(meta['bounds']['max'])
    radius = float(np.linalg.norm(lods[0]['R']['P'] - (lo + hi) / 2, axis=1).max())
    out = bytearray(at)
    out[:HEADER.size] = HEADER.pack(MAGIC, VERSION, len(layout), 0, *lo, *hi, radius, L, len(textures), len(groups), 0, 0)
    for k, ((g, _o, t, idx, lvl, p0, p1, payload), off) in enumerate(zip(layout, offs)):
        out[HEADER.size + k * CHUNK.size: HEADER.size + (k + 1) * CHUNK.size] = CHUNK.pack(t, g, idx, lvl, 0, p0, p1, len(payload), off)
        out[off:off + len(payload)] = payload
    with open(path, 'wb') as f: f.write(bytes(out))
    return len(out)


def meta_of(path):
    """The metadata alone: header, chunk table and the META chunk, without reading the rest."""
    with open(path, 'rb') as f:
        h = HEADER.unpack(f.read(HEADER.size))
        if h[0] != MAGIC or h[1] != VERSION: raise ValueError('%s: not a YDA1 file' % path)
        table = f.read(h[2] * CHUNK.size)
        for k in range(h[2]):
            t, g, idx, lvl, _, p0, p1, size, off = CHUNK.unpack_from(table, k * CHUNK.size)
            if t == META:
                f.seek(off)
                return json.loads(f.read(size))
    raise ValueError('%s: no metadata' % path)


def read(path_or_bytes):
    b = path_or_bytes if isinstance(path_or_bytes, (bytes, bytearray)) else open(path_or_bytes, 'rb').read()
    h = HEADER.unpack_from(b, 0)
    if h[0] != MAGIC or h[1] != VERSION: raise ValueError('not a YDA1 file')
    count = h[2]
    chunks = []
    for k in range(count):
        t, g, idx, lvl, _, p0, p1, size, off = CHUNK.unpack_from(b, HEADER.size + k * CHUNK.size)
        chunks.append(dict(type=NAMES.get(t, hex(t)), group=g, index=idx, level=lvl, p0=p0, p1=p1, size=size, offset=off))
    out = dict(header=dict(bounds_min=h[4:7], bounds_max=h[7:10], radius=h[10], lods=h[11], textures=h[12], groups=h[13]),
               chunks=chunks, size=len(b), lods={}, textures={}, shapes=[])
    for c in chunks:
        if c['offset'] + c['size'] > len(b): continue     # a partial read: later groups not loaded yet
        data = b[c['offset']:c['offset'] + c['size']]
        if c['type'] == 'META': out['meta'] = json.loads(data)
        elif c['type'] == 'MESH': out['lods'][c['index']] = read_mesh(data)
        elif c['type'] == 'TEXM': out['textures'].setdefault(SLOTS[c['index']], {})[c['level']] = (c['p0'], c['p1'], bytes(data))
        elif c['type'] == 'COLL': out['shapes'] = read_coll(data)
    return out


def read_mesh(d):
    nv, ni, nr, flags, err, dist, _, _ = MESH_HEAD.unpack_from(d, 0)
    at = MESH_HEAD.size
    ranges = [struct.unpack_from('<3I', d, at + 12 * i) for i in range(nr)]
    at += (12 * nr + 15) // 16 * 16
    v = np.frombuffer(d, VERTEX, nv, at); at += nv * 32
    I = np.frombuffer(d, '<u2' if flags & 1 else '<u4', ni, at).astype(np.int64).reshape(-1, 3)
    return dict(P=v['p'].astype(float), N=oct_unpack(v['n']), Tn=snorm10_unpack(v['t']), UV0=v['uv0'].astype(float),
                UV1=v['uv1'].astype(float), colour=v['c'].copy(), I=I, ranges=ranges, error_m=err, distance_m=dist)


def read_coll(d):
    n = struct.unpack_from('<I', d, 0)[0]
    at, out = 16, []
    for _ in range(n):
        t, np_, nt, _ = struct.unpack_from('<4I', d, at); at += 16
        if t == 0:
            f = struct.unpack_from('<10f', d, at); at += 40
            out.append(dict(type='box', center=list(f[:3]), half=list(f[3:6]), rot=list(f[6:])))
        else:
            P = np.frombuffer(d, '<f4', np_ * 3, at).reshape(-1, 3); at += np_ * 12
            T = np.frombuffer(d, '<u4', nt * 3, at).reshape(-1, 3); at += nt * 12
            out.append(dict(type='hull' if t == 1 else 'mesh', points=P.astype(float).tolist(), tris=T.astype(int).tolist()))
    return out
