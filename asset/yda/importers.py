"""yda.importers: geometry and PBR materials from files made elsewhere.

load(path, blender=None) -> Scene      by extension; cached by the file's content (and that of what it names)
  .obj (+ .mtl)       read here: v, vt, f (polygons, negative indices), o/g, usemtl, mtllib. MTL: Kd (sRGB), d,
                      Pr / Pm (PBR extension), Ns (roughness from the exponent), map_Kd, map_Pr, map_Pm, map_Ka / map_ao,
                      map_Bump / bump / norm (a tangent-space normal map when it has colour, else a height map, -bm scale)
  .glb, .gltf         read here: glTF 2.0 triangles of every node of the default scene with their transforms;
                      pbrMetallicRoughness factors and textures, normal (with scale) and occlusion textures. PNG images
                      are read here, other images go through Blender. Sparse accessors and texture transforms are refused.
  .fbx, .blend, .dae, .ply, .stl, .abc, .usd*   through Blender, which exports a GLB that is then read as above
Scene: meshes [Part(name, P (V,3), T (F,3), uv (F,3,2) or None, material (F,) index)], materials [Material], source
  digest. UVs are image coordinates: u to the right, v down (row = v * height), whatever the file's own convention.
Material: name, albedo (linear rgb factor), rough, metal, ao (1), alpha; maps: albedo (sRGB rgb), rough, metal, ao,
  normal (tangent space, +x right, +y up in the image; `normal_y` -1 for DirectX maps), height (with `bump` metres).
  Maps are float arrays (h, w, c) in 0..1, loaded once; grey images are read as RGB, grey with alpha as RGBA.
  UDIM: an MTL map named with `<UDIM>` (or `.1001.`) reads every tile 1001-1099 beside it as a Tiled map; tile
  1001 + col + 10 * row covers u in [col, col + 1) and v up the image in [row, row + 1), as in Blender. Tiles the
  UVs reach but the folder lacks are reported in `dropped`; yda.transfer.sample picks the tile per point.
  dropped: what the file asks for that the native format has no slot for (emission, opacity, other material
  extensions), as short phrases; the build records them per source and the validator warns (IMPORT_DROPPED).
"""
import base64, hashlib, json, os, re, struct, subprocess, tempfile
import numpy as np
from . import png

BLENDER_FORMATS = ('.fbx', '.blend', '.dae', '.ply', '.stl', '.abc', '.usd', '.usda', '.usdc', '.usdz', '.x3d')


class Tiled:
    """UDIM tiles {(col, row): image (h, w, c)}; indexing (img[..., :3]) applies to every tile."""
    def __init__(self, tiles):
        self.tiles = dict(tiles)
        self.shape = next(iter(self.tiles.values())).shape

    def __getitem__(self, idx): return Tiled({k: v[idx] for k, v in self.tiles.items()})

    def numbers(self): return sorted(1001 + c + 10 * r for c, r in self.tiles)


def udim_tile(uv):
    """(col, row) of each image-coordinate uv (v down): row counts up the image, as UDIM numbers do."""
    uv = np.asarray(uv, float)
    return np.floor(uv[..., 0]).astype(np.int64), np.floor(1 - uv[..., 1]).astype(np.int64)


_UDIM = re.compile(r'<UDIM>|(?<=\.)1001(?=\.)')


def _udim(path, blender, inputs):
    """Every tile file of a UDIM name (<UDIM> or .1001.) -> Tiled, or None when the name is not one."""
    d, name = os.path.split(path)
    if not _UDIM.search(name): return None
    tiles = {}
    for n in range(1001, 1100):
        p = os.path.join(d, _UDIM.sub(str(n), name, count=1))
        if os.path.exists(p):
            inputs.append(p); k = n - 1001
            tiles[(k % 10, k // 10)] = _image(p, blender, p)
    if not tiles: raise ValueError('%s: no UDIM tiles (1001-1099) found' % path)
    return Tiled(tiles)


class Part:
    __slots__ = ('name', 'P', 'T', 'uv', 'material')

    def __init__(self, name, P, T, uv, material):
        self.name, self.P, self.T, self.uv, self.material = name, np.asarray(P, float), np.asarray(T, np.int64), uv, np.asarray(material, np.int64)


class Material:
    def __init__(self, name):
        self.name = name
        self.albedo = np.array([0.5, 0.5, 0.5]); self.rough = 0.8; self.metal = 0.0; self.ao = 1.0; self.alpha = 1.0
        self.maps = {}          # name -> float (h, w, c)
        self.normal_y = 1.0     # -1: green points down (DirectX)
        self.normal_scale = 1.0
        self.bump = 0.0         # metres of height per unit of a height map
        self.dropped = []       # what the source asks for that is not carried (see the module notes)

    def describe(self):
        return dict(name=self.name, albedo=[round(float(x), 4) for x in self.albedo], rough=round(float(self.rough), 4),
                    metal=round(float(self.metal), 4), maps={k: list(v.shape) for k, v in self.maps.items()},
                    **({'udim': {k: v.numbers() for k, v in self.maps.items() if isinstance(v, Tiled)}}
                       if any(isinstance(v, Tiled) for v in self.maps.values()) else {}))


class Scene:
    def __init__(self, path):
        self.path, self.parts, self.materials, self.digest, self.inputs = path, [], [], None, []

    def material(self, name):
        for i, m in enumerate(self.materials):
            if m.name == name: return i
        return -1


def _srgb_to_linear(c):
    c = np.asarray(c, float)
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)


def file_digest(paths):
    h = hashlib.blake2b(digest_size=16)
    for p in sorted(set(paths)):
        h.update(os.path.basename(p).encode() + b'\0')
        with open(p, 'rb') as f:
            for chunk in iter(lambda: f.read(1 << 20), b''): h.update(chunk)
    return h.hexdigest()


def _image(data_or_path, blender=None, what=''):
    """Image bytes or path -> float (h, w, c) in 0..1."""
    data = data_or_path if isinstance(data_or_path, (bytes, bytearray)) else open(data_or_path, 'rb').read()
    if data[:8] == b'\x89PNG\r\n\x1a\n': return _rgb(png.to_float(png.read(data)))
    if blender is None: raise ValueError('%s: only PNG images are read without Blender; convert it or install Blender' % what)
    with tempfile.TemporaryDirectory(prefix='yda-image-') as t:
        src, dst = os.path.join(t, 'in.img'), os.path.join(t, 'out.png')
        open(src, 'wb').write(data)
        blender.job('image', {}, input_file=src, output_file=dst)
        return _rgb(png.to_float(png.read(dst)))


def _rgb(img):
    """Grey -> RGB, grey + alpha -> RGBA, so channel picks (rough in green, metal in blue, alpha fourth) mean the same
    in every image: a grey metallic-roughness map is read as rough = metal = its value, not as an empty channel."""
    if img.ndim == 2: img = img[..., None]
    if img.shape[-1] == 1: return np.repeat(img, 3, -1)
    if img.shape[-1] == 2: return np.concatenate([np.repeat(img[..., :1], 3, -1), img[..., 1:]], -1)
    return img


# ---- OBJ and MTL

def _mtl(path, blender, inputs):
    mats, cur = [], None
    base = os.path.dirname(path)
    def tex(args):
        opts, scale = args.split(), 1.0
        if '-bm' in opts and opts.index('-bm') + 1 < len(opts): scale = float(opts[opts.index('-bm') + 1])
        if not opts: return None, scale
        p = os.path.join(base, opts[-1].replace('\\', '/'))   # options come first, the file name last
        tiled = _udim(p, blender, inputs)
        if tiled is not None: return tiled, scale
        inputs.append(p)
        return _image(p, blender, p), scale
    pbr_rough = set()
    for line in open(path, encoding='utf-8', errors='replace'):
        line = line.strip()
        if not line or line.startswith('#'): continue
        key, _, rest = line.partition(' ')
        key = key.lower(); rest = rest.strip()
        if key == 'newmtl': cur = Material(rest); mats.append(cur); continue
        if cur is None: continue
        v = rest.split()
        if key == 'kd': cur.albedo = _srgb_to_linear([float(x) for x in v[:3]])
        elif key == 'd':
            cur.alpha = float(v[0])
            if cur.alpha < 1: cur.dropped.append('opacity d %.3g' % cur.alpha)
        elif key == 'tr' and float(v[0]) > 0: cur.dropped.append('opacity Tr %.3g' % float(v[0]))
        elif key == 'ke' and max(float(x) for x in v[:3]) > 0: cur.dropped.append('emission Ke')
        elif key in ('map_ke', 'map_d', 'map_tr'): cur.dropped.append({'map_ke': 'emission map', 'map_d': 'opacity map', 'map_tr': 'opacity map'}[key])
        elif key == 'pr': cur.rough = float(v[0]); pbr_rough.add(cur.name)
        elif key == 'pm': cur.metal = float(v[0])
        elif key == 'ns' and cur.name not in pbr_rough: cur.rough = float(np.clip(np.sqrt(2.0 / (float(v[0]) + 2.0)), 0.04, 1))
        elif key == 'map_kd': cur.maps['albedo'] = tex(rest)[0][..., :3]; cur.albedo = np.ones(3)
        elif key == 'map_pr': cur.maps['rough'] = tex(rest)[0][..., :1]; cur.rough = 1.0
        elif key == 'map_pm': cur.maps['metal'] = tex(rest)[0][..., :1]; cur.metal = 1.0
        elif key in ('map_ka', 'map_ao'): cur.maps['ao'] = tex(rest)[0][..., :1]
        elif key in ('map_bump', 'bump', 'norm', 'map_kn'):
            img, scale = tex(rest)
            one = next(iter(img.tiles.values())) if isinstance(img, Tiled) else img
            if one.shape[-1] >= 3 and np.ptp(one[..., :3].reshape(-1, 3).mean(0)) > 0.05 or key in ('norm', 'map_kn'):
                cur.maps['normal'] = img[..., :3]; cur.normal_scale = scale
            else:
                cur.maps['height'] = img[..., :1]; cur.bump = 0.002 * scale
    return mats


def load_obj(path, blender=None):
    s = Scene(path); s.inputs.append(path)
    V, VT = [], []
    faces = {}          # (object, material) -> list of (vertex indices, uv indices)
    obj, mat = 'default', None
    libs = []
    for line in open(path, encoding='utf-8', errors='replace'):
        if not line.strip() or line[0] == '#': continue
        key, _, rest = line.strip().partition(' ')
        if key == 'v': V.append([float(x) for x in rest.split()[:3]])
        elif key == 'vt': VT.append([float(x) for x in rest.split()[:2]] + [0.0] * (2 - len(rest.split()[:2])))
        elif key in ('o', 'g'): obj = rest.strip() or obj
        elif key == 'usemtl': mat = rest.strip()
        elif key == 'mtllib': libs.extend(rest.split())
        elif key == 'f':
            vi, ti = [], []
            for c in rest.split():
                parts = c.split('/')
                a = int(parts[0]); vi.append(a - 1 if a > 0 else len(V) + a)
                if len(parts) > 1 and parts[1]:
                    b = int(parts[1]); ti.append(b - 1 if b > 0 else len(VT) + b)
            faces.setdefault((obj, mat), []).append((vi, ti if len(ti) == len(vi) else None))
    for lib in libs:
        p = os.path.join(os.path.dirname(path), lib)
        if os.path.exists(p):
            s.inputs.append(p)
            s.materials.extend(_mtl(p, blender, s.inputs))
    V = np.asarray(V, float).reshape(-1, 3); VT = np.asarray(VT, float).reshape(-1, 2)
    by_obj = {}
    for (o, mname), fl in faces.items():
        mi = s.material(mname) if mname else -1
        if mi < 0:
            s.materials.append(Material(mname or 'default')); mi = len(s.materials) - 1
        by_obj.setdefault(o, []).append((mi, fl))
    for o, groups in by_obj.items():
        T, UV, M = [], [], []
        has_uv = all(t is not None for _, fl in groups for _, t in fl) and len(VT)
        for mi, fl in groups:
            for vi, ti in fl:
                for k in range(1, len(vi) - 1):         # a fan; OBJ polygons are convex in practice
                    T.append([vi[0], vi[k], vi[k + 1]]); M.append(mi)
                    if has_uv: UV.append([VT[ti[0]], VT[ti[k]], VT[ti[k + 1]]])
        uv = None
        if has_uv:
            uv = np.asarray(UV, float); uv[..., 1] = 1 - uv[..., 1]   # OBJ v runs up the image
        s.parts.append(Part(o, V, np.asarray(T, np.int64), uv, M))
    _missing_tiles(s)
    return s


def _missing_tiles(s):
    """UDIM tiles a material's faces reach (by their centres) that its maps lack: reported in Material.dropped."""
    for mi, mat in enumerate(s.materials):
        tiled = {k: v for k, v in mat.maps.items() if isinstance(v, Tiled)}
        if not tiled: continue
        cs = [p.uv[p.material == mi].mean(1) for p in s.parts if p.uv is not None and (p.material == mi).any()]
        if not cs: continue
        col, row = udim_tile(np.concatenate(cs))
        reached = {1001 + c + 10 * r for c, r in zip(col.tolist(), row.tolist())}
        for k, v in sorted(tiled.items()):
            lack = sorted(reached - set(v.numbers()))
            if lack: mat.dropped.append('UDIM %s tiles missing %s' % (k, ' '.join(map(str, lack))))


# ---- glTF 2.0

_COMP = {5120: ('b', 1), 5121: ('B', 1), 5122: ('h', 2), 5123: ('H', 2), 5125: ('I', 4), 5126: ('f', 4)}
_NCOMP = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


def _quat_matrix(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def _node_matrix(n):
    if 'matrix' in n: return np.asarray(n['matrix'], float).reshape(4, 4).T
    M = np.eye(4)
    M[:3, :3] = _quat_matrix(n.get('rotation', [0, 0, 0, 1])) @ np.diag(n.get('scale', [1, 1, 1]))
    M[:3, 3] = n.get('translation', [0, 0, 0])
    return M


def load_gltf(path, blender=None):
    s = Scene(path); s.inputs.append(path)
    data = open(path, 'rb').read()
    base = os.path.dirname(path)
    bin_chunk = None
    if data[:4] == b'glTF':
        _, version, length = struct.unpack_from('<4sII', data, 0)
        if version != 2: raise ValueError('%s: glTF version %d; only 2 is read' % (path, version))
        pos, doc = 12, None
        while pos + 8 <= min(length, len(data)):
            n, kind = struct.unpack_from('<I4s', data, pos)
            body = data[pos + 8:pos + 8 + n]
            if kind == b'JSON': doc = json.loads(body)
            elif kind == b'BIN\0': bin_chunk = body
            pos += 8 + n
        if doc is None: raise ValueError('%s: no JSON chunk' % path)
    else:
        doc = json.loads(data)
    if doc.get('extensionsRequired'): raise ValueError('%s: needs glTF extensions %s' % (path, ', '.join(doc['extensionsRequired'])))
    buffers = []
    for b in doc.get('buffers', []):
        uri = b.get('uri')
        if uri is None: buffers.append(bin_chunk or b'')
        elif uri.startswith('data:'): buffers.append(base64.b64decode(uri.split(',', 1)[1]))
        else:
            p = os.path.join(base, uri); s.inputs.append(p); buffers.append(open(p, 'rb').read())
    views = doc.get('bufferViews', [])
    def view_bytes(i):
        v = views[i]
        return buffers[v['buffer']][v.get('byteOffset', 0):v.get('byteOffset', 0) + v['byteLength']], v.get('byteStride')
    def accessor(i):
        a = doc['accessors'][i]
        if 'sparse' in a: raise ValueError('%s: sparse accessors are not read' % path)
        fmt, size = _COMP[a['componentType']]
        nc = _NCOMP[a['type']]; count = a['count']
        if 'bufferView' not in a: return np.zeros((count, nc))
        raw, stride = view_bytes(a['bufferView'])
        off = a.get('byteOffset', 0); stride = stride or size * nc
        arr = np.ndarray((count, nc), np.dtype('<' + fmt), raw, off, (stride, size)).astype(float)
        if a.get('normalized'):
            arr /= {'b': 127, 'B': 255, 'h': 32767, 'H': 65535}.get(fmt, 1)
        return arr
    images = {}
    def image(tex_info):
        if tex_info is None: return None
        if tex_info.get('texCoord', 0) != 0: raise ValueError('%s: textures on a second UV set are not read' % path)
        if 'KHR_texture_transform' in tex_info.get('extensions', {}): raise ValueError('%s: texture transforms are not read' % path)
        src = doc['textures'][tex_info['index']]['source']
        if src not in images:
            im = doc['images'][src]
            if 'bufferView' in im: raw = view_bytes(im['bufferView'])[0]
            elif im['uri'].startswith('data:'): raw = base64.b64decode(im['uri'].split(',', 1)[1])
            else:
                p = os.path.join(base, im['uri']); s.inputs.append(p); raw = open(p, 'rb').read()
            images[src] = _image(bytes(raw), blender, '%s image %d' % (path, src))
        return images[src]
    for i, m in enumerate(doc.get('materials', [])):
        mat = Material(m.get('name', 'material_%d' % i))
        pbr = m.get('pbrMetallicRoughness', {})
        f = pbr.get('baseColorFactor', [1, 1, 1, 1])
        mat.albedo, mat.alpha = np.asarray(f[:3], float), float(f[3])
        mat.metal, mat.rough = float(pbr.get('metallicFactor', 1.0)), float(pbr.get('roughnessFactor', 1.0))
        if (img := image(pbr.get('baseColorTexture'))) is not None: mat.maps['albedo'] = img[..., :3]
        if (img := image(pbr.get('metallicRoughnessTexture'))) is not None:
            mat.maps['rough'] = img[..., 1:2]; mat.maps['metal'] = img[..., 2:3]
        if (img := image(m.get('normalTexture'))) is not None:
            mat.maps['normal'] = img[..., :3]; mat.normal_scale = float(m['normalTexture'].get('scale', 1.0))
        if (img := image(m.get('occlusionTexture'))) is not None:
            mat.maps['ao'] = img[..., :1]; mat.ao = float(m['occlusionTexture'].get('strength', 1.0))
        mode = m.get('alphaMode', 'OPAQUE')
        if mode != 'OPAQUE':                                 # in OPAQUE, glTF says alpha is ignored: nothing is lost
            if mat.alpha < 1: mat.dropped.append('opacity %s factor %.3g' % (mode, mat.alpha))
            if 'albedo' in mat.maps:
                a = image(pbr.get('baseColorTexture'))
                if a.shape[-1] == 4 and a[..., 3].min() < 1: mat.dropped.append('opacity %s in the base colour alpha' % mode)
        if m.get('emissiveTexture'): mat.dropped.append('emission map')
        if max(m.get('emissiveFactor', [0, 0, 0])) > 0: mat.dropped.append('emission factor')
        for ext in sorted(m.get('extensions', {})): mat.dropped.append('extension ' + ext)
        s.materials.append(mat)
    default = None
    def walk(ni, parent):
        nonlocal default
        n = doc['nodes'][ni]
        M = parent @ _node_matrix(n)
        if 'mesh' in n:
            me = doc['meshes'][n['mesh']]
            for pi, prim in enumerate(me['primitives']):
                mode = prim.get('mode', 4)
                if mode not in (4, 5): raise ValueError('%s: primitive mode %d (points or lines) is not read' % (path, mode))
                P = accessor(prim['attributes']['POSITION'])[:, :3]
                P = P @ M[:3, :3].T + M[:3, 3]
                I = accessor(prim['indices']).ravel().astype(np.int64) if 'indices' in prim else np.arange(len(P))
                if mode == 5:
                    T = np.array([[I[k], I[k + 1], I[k + 2]] if k % 2 == 0 else [I[k + 1], I[k], I[k + 2]] for k in range(len(I) - 2)])
                else: T = I.reshape(-1, 3)
                if np.linalg.det(M[:3, :3]) < 0: T = T[:, [0, 2, 1]]
                uv = accessor(prim['attributes']['TEXCOORD_0'])[:, :2][T] if 'TEXCOORD_0' in prim['attributes'] else None
                mi = prim.get('material')
                if mi is None:
                    if default is None: s.materials.append(Material('default')); default = len(s.materials) - 1
                    mi = default
                s.parts.append(Part('%s.%d' % (me.get('name', n.get('name', 'mesh')), pi), P, T, uv, np.full(len(T), mi)))
        for c in n.get('children', []): walk(c, M)
    scene = doc.get('scenes', [{}])[doc.get('scene', 0)] if doc.get('scenes') else {'nodes': list(range(len(doc.get('nodes', []))))}
    for ni in scene.get('nodes', []): walk(ni, np.eye(4))
    return s


def load_blender(path, blender):
    if blender is None: raise ValueError('%s: %s files are read through Blender, which was not found' % (path, os.path.splitext(path)[1]))
    with tempfile.TemporaryDirectory(prefix='yda-import-') as t:
        out = os.path.join(t, 'scene.glb')
        blender.job('convert', {}, input_file=os.path.abspath(path), output_file=out)
        s = load_gltf(out, blender)
    s.path, s.inputs = path, [path]
    return s


_cache = {}


def load(path, blender=None):
    path = os.path.abspath(path)
    if not os.path.exists(path): raise FileNotFoundError('import: %s not found' % path)
    ext = os.path.splitext(path)[1].lower()
    key = (path, os.path.getmtime(path), os.path.getsize(path))
    if key in _cache: return _cache[key]
    if ext == '.obj': s = load_obj(path, blender)
    elif ext in ('.glb', '.gltf'): s = load_gltf(path, blender)
    elif ext in BLENDER_FORMATS: s = load_blender(path, blender)
    else: raise ValueError('import: %s: unknown format %r; one of .obj .glb .gltf %s' % (path, ext, ' '.join(BLENDER_FORMATS)))
    s.digest = file_digest([p for p in s.inputs if os.path.exists(p)])
    if not s.parts: raise ValueError('import: %s has no triangles' % path)
    _cache[key] = s
    return s


def input_digest(path):
    """The content digest of an import and what it names, without converting it (for cache keys)."""
    path = os.path.abspath(path)
    ext = os.path.splitext(path)[1].lower()
    paths = [path]
    try:
        if ext == '.obj':
            for line in open(path, encoding='utf-8', errors='replace'):
                if line.startswith('mtllib'):
                    for lib in line.split()[1:]:
                        p = os.path.join(os.path.dirname(path), lib)
                        if os.path.exists(p):
                            paths.append(p)
                            for l2 in open(p, encoding='utf-8', errors='replace'):
                                k, _, rest = l2.strip().partition(' ')
                                if k.lower().startswith('map_') or k.lower() in ('bump', 'norm'):
                                    q = os.path.join(os.path.dirname(p), rest.split()[-1]) if rest.split() else None
                                    if q and os.path.exists(q): paths.append(q)
        elif ext == '.gltf':
            doc = json.load(open(path))
            for x in doc.get('buffers', []) + doc.get('images', []):
                u = x.get('uri')
                if u and not u.startswith('data:') and os.path.exists(os.path.join(os.path.dirname(path), u)): paths.append(os.path.join(os.path.dirname(path), u))
    except (OSError, ValueError):
        pass
    return file_digest(paths)


# ---- writing, for tests and for round trips through other tools

def write_obj(path, P, T, uv=None, material='material', mtl=None):
    """A minimal OBJ (+ MTL dict {Kd, Pr, Pm, map_Kd, ...}); uv per corner (F, 3, 2) in image convention."""
    lines = ['mtllib %s' % (os.path.splitext(os.path.basename(path))[0] + '.mtl')] if mtl else []
    lines += ['v %.6f %.6f %.6f' % tuple(p) for p in P]
    if uv is not None:
        lines += ['vt %.6f %.6f' % (u, 1 - v) for u, v in uv.reshape(-1, 2)]
    lines.append('usemtl %s' % material)
    for k, t in enumerate(T):
        if uv is None: lines.append('f %d %d %d' % tuple(t + 1))
        else: lines.append('f %d/%d %d/%d %d/%d' % (t[0] + 1, 3 * k + 1, t[1] + 1, 3 * k + 2, t[2] + 1, 3 * k + 3))
    open(path, 'w').write('\n'.join(lines) + '\n')
    if mtl:
        m = ['newmtl %s' % material] + ['%s %s' % (k, v if isinstance(v, str) else ' '.join('%g' % x for x in np.atleast_1d(v))) for k, v in mtl.items()]
        open(os.path.splitext(path)[0] + '.mtl', 'w').write('\n'.join(m) + '\n')


def write_glb(path, P, T, uv=None, material=None, images=None):
    """A minimal GLB: one mesh, one node, optional material {baseColorFactor, metallicFactor, roughnessFactor, alphaMode,
    emissiveFactor, extensions} and PNG images {"baseColorTexture" | "metallicRoughnessTexture" | "normalTexture" |
    "occlusionTexture" | "emissiveTexture": png bytes}."""
    P = np.asarray(P, np.float32); T = np.asarray(T, np.uint32)
    if uv is not None:   # glTF UVs are per vertex: one vertex per corner
        P = P[T.ravel()]; UV = np.asarray(uv, np.float32).reshape(-1, 2); T = np.arange(len(P), dtype=np.uint32).reshape(-1, 3)
    blobs, views, accessors = [], [], []
    def add(arr, kind, comp, target=None):
        b = arr.tobytes(); off = sum(len(x) for x in blobs)
        blobs.append(b + b'\0' * (-len(b) % 4))
        views.append(dict(buffer=0, byteOffset=off, byteLength=len(b), **({'target': target} if target else {})))
        a = dict(bufferView=len(views) - 1, componentType=comp, count=len(arr), type=kind)
        if kind == 'VEC3': a.update(min=arr.min(0).tolist(), max=arr.max(0).tolist())
        accessors.append(a); return len(accessors) - 1
    attrs = {'POSITION': add(P, 'VEC3', 5126, 34962)}
    if uv is not None: attrs['TEXCOORD_0'] = add(UV, 'VEC2', 5126, 34962)
    ind = add(T.ravel(), 'SCALAR', 5125, 34963)
    doc = dict(asset=dict(version='2.0', generator='yd-asset'), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0, name='part')],
               meshes=[dict(name='part', primitives=[dict(attributes=attrs, indices=ind, **({'material': 0} if material else {}))])])
    if material:
        pbr = {k: v for k, v in material.items() if k in ('baseColorFactor', 'metallicFactor', 'roughnessFactor')}
        mat = dict(name=material.get('name', 'material'), pbrMetallicRoughness=pbr,
                   **{k: material[k] for k in ('alphaMode', 'emissiveFactor', 'extensions') if k in material})
        if images:
            doc['images'], doc['textures'] = [], []
            for slot, data in images.items():
                off = sum(len(x) for x in blobs)
                blobs.append(data + b'\0' * (-len(data) % 4))
                views.append(dict(buffer=0, byteOffset=off, byteLength=len(data)))
                doc['images'].append(dict(bufferView=len(views) - 1, mimeType='image/png'))
                doc['textures'].append(dict(source=len(doc['images']) - 1))
                ref = dict(index=len(doc['textures']) - 1)
                if slot in ('baseColorTexture', 'metallicRoughnessTexture'): pbr[slot] = ref
                else: mat[slot] = ref
        doc['materials'] = [mat]
    binary = b''.join(blobs)
    doc['buffers'] = [dict(byteLength=len(binary))]; doc['bufferViews'] = views; doc['accessors'] = accessors
    js = json.dumps(doc).encode(); js += b' ' * (-len(js) % 4)
    out = struct.pack('<4sII', b'glTF', 2, 12 + 8 + len(js) + 8 + len(binary))
    out += struct.pack('<I4s', len(js), b'JSON') + js + struct.pack('<I4s', len(binary), b'BIN\0') + binary
    open(path, 'wb').write(out)
