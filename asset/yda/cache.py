"""yda.cache: content-addressed results of the build's stages, so a rebuild redoes only what its inputs changed.

Each stage's key is a digest of everything it depends on: the recipe parts it reads, the keys of the stages before it,
the contents of imported files, the Blender version where Blender works on it, and the source of the modules that
compute it. Equal keys mean equal results, so a result is stored under its key and found again by any recipe, any
variant and any output folder that needs the same thing: two drums that differ only in paint share their geometry,
LODs and collision; changing one material re-synthesises that material alone.

Cache(root=None)          root: $YDA_CACHE, else build/assets/.cache beside the asset/ folder
  key(stage, *parts) -> hex          parts: anything JSON can write, NumPy arrays, or other keys
  get(stage, key) -> value or None   put(stage, key, value)   value: dicts, lists, NumPy arrays, numbers, strings
  stats -> {stage: {"hit": n, "miss": n}}   bytes() -> size on disk
Values are pickled (protocol 5) and written through a temporary file, so a killed build leaves no half entry.
The cache is the build tree's; delete it at any time.
"""
import hashlib, json, os, pickle, tempfile
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
# What each stage's results are computed by. A change to any of these files is a change to the stage's key.
CODE = {
    'geometry': ('build.py', 'geom.py', 'hull.py', 'mesh.py', 'uv.py', 'importers.py', 'blender.py', 'spec.py', '../blender/run.py', '../../models/kit.py'),
    'lod': ('lod.py', 'mesh.py', 'bake.py'),
    'collision': ('collision.py',),
    'high': ('bake.py', 'blender.py', 'transfer.py', 'nearest.py', 'raster.py', '../blender/run.py'),
    'material': ('material.py', 'noise.py', 'bake.py', 'raster.py', 'transfer.py', 'nearest.py', 'importers.py', 'png.py',
                 'library/materials.py', 'library/texset.py'),
    # textures are made from the synthesised materials: their code keys them too, or a change to a layer (material.py)
    # leaves every built file "up to date" with the old texels
    'textures': ('texture.py', 'raster.py', 'build.py', 'detail.py', '../../models/portrait/pack.py', 'material.py', 'noise.py', 'bake.py',
                 'transfer.py', 'nearest.py', 'importers.py', 'png.py', 'library/materials.py', 'library/texset.py'),
}
_code = {}


def code(stage):
    if stage not in _code:
        h = hashlib.blake2b(digest_size=16)
        for f in CODE[stage]:
            p = os.path.normpath(os.path.join(HERE, f))
            h.update(f.encode() + b'\0')
            if os.path.exists(p):
                with open(p, 'rb') as fh: h.update(fh.read())
        _code[stage] = h.hexdigest()
    return _code[stage]


def _feed(h, x):
    if isinstance(x, np.ndarray):
        h.update(b'nd' + str(x.dtype).encode() + str(x.shape).encode()); h.update(np.ascontiguousarray(x).tobytes())
    elif isinstance(x, (list, tuple)) and any(isinstance(y, np.ndarray) for y in x):
        h.update(b'[')
        for y in x: _feed(h, y)
        h.update(b']')
    else:
        h.update(json.dumps(x, sort_keys=True, separators=(',', ':'), default=str).encode())
    h.update(b'\1')


class Cache:
    def __init__(self, root=None):
        self.root = root or os.environ.get('YDA_CACHE') or os.path.normpath(os.path.join(HERE, '..', '..', 'build', 'assets', '.cache'))
        self.stats = {}

    def key(self, stage, *parts):
        h = hashlib.blake2b(digest_size=16)
        _feed(h, stage); _feed(h, code(stage.split(':')[0]))   # the whole name: material:paint and material:steel differ
        for p in parts: _feed(h, p)
        return h.hexdigest()

    def _path(self, key): return os.path.join(self.root, key[:2], key + '.pkl')

    def get(self, stage, key):
        s = self.stats.setdefault(stage.split(':')[0], dict(hit=0, miss=0))
        try:
            with open(self._path(key), 'rb') as f: v = pickle.load(f)
            s['hit'] += 1
            return v
        except (OSError, EOFError, pickle.UnpicklingError, AttributeError, ImportError):
            s['miss'] += 1
            return None

    def put(self, stage, key, value):
        p = self._path(key)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=os.path.dirname(p), suffix='.part')
        try:
            with os.fdopen(fd, 'wb') as f: pickle.dump(value, f, protocol=5)
            os.replace(tmp, p)
        except BaseException:
            if os.path.exists(tmp): os.remove(tmp)
            raise

    def bytes(self):
        n = 0
        for d, _, files in os.walk(self.root):
            for f in files: n += os.path.getsize(os.path.join(d, f))
        return n


class Off:
    """No cache: every stage computed, nothing stored."""
    root = None

    def __init__(self): self.stats = {}
    def key(self, stage, *parts): return None
    def get(self, stage, key):
        self.stats.setdefault(stage.split(':')[0], dict(hit=0, miss=0))['miss'] += 1
        return None
    def put(self, stage, key, value): pass
    def bytes(self): return 0
