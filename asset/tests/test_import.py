"""A6.2: imports (PNG, OBJ/MTL, glTF/GLB, high-poly sources), the content-addressed cache, assemblies and older files."""
import copy, json, os, shutil, struct, sys, tempfile, unittest, zlib
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import assembly, build, export, geom, importers, nearest, png, validate
from yda.cache import Cache, Off

QUIET = lambda *a: None


def _png(img, filt, depth=8, colour=None, palette=None):
    """A PNG with every row filtered by `filt` (0-4), for the reader's tests."""
    a = np.asarray(img)
    if a.ndim == 2: a = a[..., None]
    h, w, c = a.shape
    colour = colour if colour is not None else {1: 0, 2: 4, 3: 2, 4: 6}[c]
    raw = (a.astype('>u2') if depth == 16 else a.astype(np.uint8)).reshape(h, -1).view(np.uint8).reshape(h, -1)
    if depth < 8:
        bits = np.unpackbits(a.reshape(h, w, 1).astype(np.uint8), axis=2)[:, :, 8 - depth:].reshape(h, -1)
        raw = np.packbits(bits, axis=1)
    bpp = max(1, (depth * c) // 8)
    rows, prev = [], np.zeros(raw.shape[1], np.int32)
    for y in range(h):
        line = raw[y].astype(np.int32)
        left = np.concatenate([np.zeros(bpp, np.int32), line[:-bpp]])
        upleft = np.concatenate([np.zeros(bpp, np.int32), prev[:-bpp]])
        if filt == 0: f = line
        elif filt == 1: f = line - left
        elif filt == 2: f = line - prev
        elif filt == 3: f = line - (left + prev) // 2
        else:
            p = left + prev - upleft
            pa, pb, pc = abs(p - left), abs(p - prev), abs(p - upleft)
            f = line - np.where((pa <= pb) & (pa <= pc), left, np.where(pb <= pc, prev, upleft))
        rows.append(bytes([filt]) + (f & 255).astype(np.uint8).tobytes())
        prev = line
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    out = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, depth, colour, 0, 0, 0))
    if palette is not None: out += chunk(b'PLTE', np.asarray(palette, np.uint8).tobytes())
    return out + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b'')


class Png(unittest.TestCase):
    def test_filters_and_types(self):
        rng = np.random.default_rng(1)
        for c in (1, 2, 3, 4):
            img = rng.integers(0, 256, (7, 9, c), dtype=np.uint8)
            for f in range(5):
                self.assertTrue(np.array_equal(png.read(_png(img, f)), img), 'channels %d filter %d' % (c, f))
        img16 = rng.integers(0, 65536, (5, 6, 3), dtype=np.uint16)
        for f in range(5): self.assertTrue(np.array_equal(png.read(_png(img16, f, depth=16)), img16))
        pal = rng.integers(0, 256, (4, 3), dtype=np.uint8)
        idx = rng.integers(0, 4, (6, 10), dtype=np.uint8)
        self.assertTrue(np.array_equal(png.read(_png(idx, 4, depth=2, colour=3, palette=pal)), pal[idx]))

    def test_refusals(self):
        with self.assertRaises(ValueError): png.read(b'not a png at all')


class Nearest(unittest.TestCase):
    def test_against_brute_force(self):
        s = geom.icosphere(0.5, 1)
        rng = np.random.default_rng(2)
        q = rng.normal(size=(300, 3)) * 0.35
        face, bary, _ = nearest.closest(q, s.P, s.T, reach=0.6)
        tri = s.P[s.T]
        best = np.full(len(q), np.inf)
        for k in range(len(s.T)):   # brute force over every triangle
            d = np.sqrt(nearest._point_triangle(q, tri[k, 0], tri[k, 1], tri[k, 2])[1])
            best = np.minimum(best, d)
        ok = face >= 0
        point = np.einsum('kj,kjd->kd', bary[ok], tri[face[ok]])
        d = np.full(len(q), np.inf); d[ok] = np.linalg.norm(point - q[ok], axis=1)
        self.assertTrue(ok[best < 0.6].all())
        self.assertLess(np.abs(d[ok] - best[ok]).max(), 1e-9)


def _box_corners(size=(0.6, 0.4, 0.4)):
    b = geom.box(size)
    return b.P, b.T


def _recipe(file, mat, **extra):
    r = {"id": "imp_%s" % os.path.splitext(os.path.basename(file))[0].replace('.', '_'), "class": "prop",
         "materials": {mat: {"import": mat}},
         "parts": [{"name": "body", "shape": "import", "file": file, "material": mat}],
         "collision": {"mode": "hull"}, "bake": {"ao": False}}
    r.update(extra)
    return r


def _texels(out_dir, rid, slot):
    """The written atlas texels that the mask covers (PNG output, as written by --png)."""
    img = png.read(os.path.join(out_dir, '%s.%s.png' % (rid, slot)))
    return img.reshape(-1, img.shape[-1]).astype(float) / 255


class Imports(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.d = cls.tmp.name
        cls.cache = Cache(os.path.join(cls.d, 'cache'))

    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()

    def test_obj_mtl_two_materials(self):
        P, T = _box_corners()
        # Faces facing +x are "red", the rest "blue"; each by its MTL colour, and blue also with a texture.
        n = np.cross(P[T[:, 1]] - P[T[:, 0]], P[T[:, 2]] - P[T[:, 0]])
        red = n[:, 0] > 0.5 * np.linalg.norm(n, axis=1)
        path = os.path.join(self.d, 'two.obj')
        lines = ['mtllib two.mtl'] + ['v %.6f %.6f %.6f' % tuple(p) for p in P]
        for name, sel in (('red', red), ('blue', ~red)):
            lines.append('usemtl %s' % name)
            lines += ['f %d %d %d' % tuple(t + 1) for t in T[sel]]
        open(path, 'w').write('\n'.join(lines) + '\n')
        open(os.path.join(self.d, 'two.mtl'), 'w').write('newmtl red\nKd 0.8 0.1 0.1\nPr 0.3\nPm 0\nnewmtl blue\nKd 0.1 0.2 0.8\nPr 0.7\n')
        sc = importers.load(path)
        self.assertEqual(sorted(m.name for m in sc.materials), ['blue', 'red'])
        r = {"id": "imp_two", "class": "prop", "materials": {"red": {"import": "red"}, "blue": {"import": "blue"}},
             "parts": [{"name": "body", "shape": "import", "file": path}], "collision": {"mode": "hull"}, "bake": {"ao": False}}
        rep = build.build(r, self.d, texture_max=64, preview=False, pngs=True, log=QUIET, cache=self.cache)
        self.assertNotEqual(rep['status'], 'fail', [c for c in rep['checks'] if c['status'] == 'fail'])
        a = _texels(self.d, 'imp_two', 'albedo')
        reddish = (a[:, 0] > a[:, 2] + 0.3).mean()
        bluish = (a[:, 2] > a[:, 0] + 0.3).mean()
        self.assertGreater(reddish, 0.04); self.assertGreater(bluish, 0.2)
        self.assertGreater(bluish, reddish)   # one face of six against five, give or take packing
        meta = export.meta_of(rep['file'])
        self.assertEqual([m['name'] for m in meta['materials']], ['red', 'blue'])
        self.assertEqual(meta['sources'][0]['file'], 'two.obj')

    def test_glb_with_textures(self):
        s = geom.icosphere(0.3, 3)
        P, T = s.P, s.T
        # Spherical source UVs; a base colour texture split left (green) and right (yellow); roughness 0.25 everywhere.
        c = P[T]
        u = (np.arctan2(c[..., 2], c[..., 0]) / (2 * np.pi)) % 1
        v = np.arccos(np.clip(c[..., 1] / 0.3, -1, 1)) / np.pi
        uv = np.stack([u, v], -1)
        base = np.zeros((16, 16, 3), np.uint8); base[:, :8] = (40, 180, 40); base[:, 8:] = (200, 200, 30)
        mr = np.zeros((8, 8, 3), np.uint8); mr[..., 1] = 64; mr[..., 2] = 0
        path = os.path.join(self.d, 'ball.glb')
        importers.write_glb(path, P, T, uv=uv, material=dict(name='paint', baseColorFactor=[1, 1, 1, 1], roughnessFactor=1.0, metallicFactor=1.0),
                            images=dict(baseColorTexture=_png(base, 4), metallicRoughnessTexture=_png(mr, 1)))
        sc = importers.load(path)
        self.assertEqual(len(sc.parts), 1)
        r = _recipe(path, 'paint', collision={"mode": "hull", "max_points": 64})   # a ball needs more hull points than 32
        rep = build.build(r, self.d, texture_max=64, preview=False, pngs=True, log=QUIET, cache=self.cache)
        self.assertNotEqual(rep['status'], 'fail', [c for c in rep['checks'] if c['status'] == 'fail'])
        a = _texels(self.d, r['id'], 'albedo')
        green = ((a[:, 1] > 0.5) & (a[:, 0] < 0.45)).mean()
        yellow = ((a[:, 0] > 0.6) & (a[:, 1] > 0.6) & (a[:, 2] < 0.45)).mean()
        self.assertGreater(green, 0.15); self.assertGreater(yellow, 0.15)
        orm = _texels(self.d, r['id'], 'orm')
        covered = orm[:, 1] < 0.99   # empty texels stay rough
        self.assertLess(abs(np.median(orm[covered, 1]) - 64 / 255), 0.06)
        self.assertLess(np.median(orm[covered, 2]), 0.05)

    def test_refusals(self):
        with self.assertRaises(FileNotFoundError): importers.load(os.path.join(self.d, 'missing.obj'))
        bad = os.path.join(self.d, 'thing.xyz'); open(bad, 'w').write('x')
        with self.assertRaises(ValueError): importers.load(bad)

    def test_high_poly_source_cpu_bake(self):
        # Low: a box. High: the same box with a raised bump on +z. The bake must find the bump and leave the rest flat.
        low = os.path.join(self.d, 'low.obj'); high = os.path.join(self.d, 'high.obj')
        P, T = _box_corners((0.4, 0.4, 0.4))
        importers.write_obj(low, P, T, material='paint')
        hb = geom.subdivide(geom.box((0.4, 0.4, 0.4)))
        for _ in range(3): hb = geom.subdivide(hb)
        Q = hb.P.copy()
        r2 = Q[:, 0] ** 2 + Q[:, 1] ** 2
        top = Q[:, 2] > 0.199
        Q[top, 2] += 0.03 * np.exp(-r2[top] / 0.002)
        importers.write_obj(high, Q, hb.T, material='paint')
        r = _recipe(low, 'paint', id='imp_high', bake={"ao": False, "highpoly": "cpu", "source": {"file": high}, "reach": 0.03})
        r['materials'] = {"paint": "painted_steel_green"}
        rep = build.build(r, self.d, texture_max=64, preview=False, pngs=True, log=QUIET, cache=self.cache, blender=None)
        self.assertNotEqual(rep['status'], 'fail', [c for c in rep['checks'] if c['status'] == 'fail'])
        meta = export.meta_of(rep['file'])
        self.assertTrue(meta['bake']['highpoly'])
        self.assertGreater(meta['bake']['coverage'], 0.95)
        n = _texels(self.d, 'imp_high', 'normal') * 2 - 1
        tilted = (n[:, 2] < 0.97).mean()
        self.assertLess(n[:, 2].min(), 0.96)   # the bump is there (slopes to 0.5, softened at 64 px)
        self.assertGreater(tilted, 0.0005)
        self.assertLess(tilted, 0.05)          # and the rest, most of the box, is flat


class Caching(unittest.TestCase):
    def test_stages_and_equivalence(self):
        here = os.path.dirname(os.path.abspath(__file__))
        recipe = json.load(open(os.path.join(here, 'fixture.json')))
        with tempfile.TemporaryDirectory() as d:
            c = Cache(os.path.join(d, 'cache'))
            a = build.build(recipe, os.path.join(d, 'a'), texture_max=64, preview=False, log=QUIET, cache=c)
            self.assertTrue(all(v['hit'] == 0 for v in a['cache'].values()))
            again = build.build(recipe, os.path.join(d, 'a'), texture_max=64, preview=False, log=QUIET, cache=Cache(c.root))
            self.assertEqual(again['cache'], 'up to date')
            forced = build.build(recipe, os.path.join(d, 'a'), texture_max=64, preview=False, log=QUIET, cache=Cache(c.root), force=True)
            self.assertTrue(all(v['miss'] == 0 for v in forced['cache'].values()), forced['cache'])
            # One material changed: geometry, LODs and collision come from the cache; only the materials are redone.
            r2 = copy.deepcopy(recipe); name = list(r2['materials'])[0]
            r2['materials'][name] = 'bare_steel' if r2['materials'][name] != 'bare_steel' else 'painted_steel_green'
            b = build.build(r2, os.path.join(d, 'b'), texture_max=64, preview=False, log=QUIET, cache=Cache(c.root))
            for st in ('geometry', 'lod', 'collision'): self.assertEqual(b['cache'][st], dict(hit=1, miss=0), st)
            self.assertGreater(b['cache']['textures']['miss'], 0)
            # A file built from the cache is the one built without it.
            off = build.build(recipe, os.path.join(d, 'off'), texture_max=64, preview=False, log=QUIET, cache=Off())
            ma, mo = export.meta_of(forced['file']), export.meta_of(off['file'])
            self.assertEqual(ma['content'], mo['content'])
            self.assertEqual(ma['build_key'], export.meta_of(a['file'])['build_key'])

    def test_import_change_is_a_change(self):
        with tempfile.TemporaryDirectory() as d:
            P, T = _box_corners()
            path = os.path.join(d, 'box.obj')
            importers.write_obj(path, P, T, material='paint')
            r = _recipe(path, 'paint'); r['materials'] = {"paint": "bare_steel"}
            c = Cache(os.path.join(d, 'cache'))
            build.build(r, d, texture_max=64, preview=False, log=QUIET, cache=c)
            importers.write_obj(path, P * 1.1, T, material='paint')
            b = build.build(r, d, texture_max=64, preview=False, log=QUIET, cache=Cache(c.root))
            self.assertIsInstance(b['cache'], dict)
            self.assertEqual(b['cache']['geometry'], dict(hit=0, miss=1))


class Assemblies(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        d = cls.d = cls.tmp.name
        cls.cache = Cache(os.path.join(d, 'cache'))
        cls.opts = dict(texture_max=64, preview=False, cache=cls.cache)
        piece = {"id": "piece", "class": "kit", "materials": {"m": "bare_steel"},
                 "parts": [{"name": "slab", "shape": "box", "size": [2, 1, 0.2], "at": [0, 0.5, 0]}],
                 "sockets": [{"name": "left", "at": [-1, 0, 0], "dir": [-1, 0, 0]}, {"name": "right", "at": [1, 0, 0], "dir": [1, 0, 0]}],
                 "collision": {"mode": "hull"}, "bake": {"ao": False}}
        json.dump(piece, open(os.path.join(d, 'piece.json'), 'w'))

    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()

    def _build(self, r):
        return assembly.build(r, os.path.join(self.d, 'out'), self.d, log=QUIET, **self.opts)

    def _inst(self, path):
        return {i['name']: i for i in json.load(open(path))['instances']}

    def test_attach_turn_keys_and_check(self):
        r = {"id": "run", "kind": "assembly", "components": {"p": "piece.json"},
             "instances": [{"name": "a", "component": "p", "at": [0, 0, 0]},
                           {"name": "c", "component": "p", "attach": {"socket": "left", "to": "b.right", "turn": 0}},
                           {"name": "b", "component": "p", "attach": {"socket": "left", "to": "a.right"}},
                           {"name": "corner", "component": "p", "rot": [0, 90, 0], "attach": {"socket": "left", "to": "c.right", "gap": 0.1}}],
             "sockets": [{"name": "end", "from": "corner.right"}]}
        rep = self._build(r)
        self.assertEqual(rep['status'], 'pass', rep['checks'])
        man = json.load(open(rep['file']))
        inst = self._inst(rep['file'])
        self.assertAlmostEqual(inst['b']['px'], 2.0, places=9)   # in any order, socket to socket
        self.assertAlmostEqual(inst['c']['px'], 4.0, places=9)
        # The corner piece was turned 90 degrees, but attaching turns it back to meet c: its left meets c's right, 0.1 m on.
        self.assertAlmostEqual(inst['corner']['px'], 6.1, places=6)
        self.assertEqual(len(man['sockets']), 1)
        self.assertAlmostEqual(man['sockets'][0]['at'][0], 7.1, places=6)
        self.assertEqual(man['totals'], dict(instances=4, distinct_assets=1, lod0_faces=man['totals']['lod0_faces'], bytes=man['totals']['bytes']))
        keys = {n: i['key'] for n, i in inst.items()}
        # Reordered, and with one more: the keys of those there before stay.
        r2 = copy.deepcopy(r); r2['instances'].reverse(); r2['instances'].append({"name": "extra", "component": "p", "at": [0, 0, 3]})
        rep2 = self._build(r2)
        keys2 = {n: i['key'] for n, i in self._inst(rep2['file']).items()}
        for n, k in keys.items(): self.assertEqual(keys2[n], k)
        self.assertTrue(rep2['rewritten'])
        self.assertFalse(self._build(r2)['rewritten'])   # nothing changed
        # A component rewritten behind the manifest's back is found.
        comp = os.path.join(self.d, 'out', json.load(open(rep2['file']))['components'][0]['file'])
        saved = open(comp, 'rb').read()
        meta = export.meta_of(comp); meta['content']['asset'] = '0' * 32
        try:
            from yda import identity
            identity.set_meta(comp, meta)
            self.assertEqual(assembly.check(rep2['file'])['status'], 'fail')
        finally:
            open(comp, 'wb').write(saved)
        self.assertEqual(assembly.check(rep2['file'])['status'], 'pass')

    def test_nesting_and_errors(self):
        inner = {"id": "inner", "kind": "assembly", "components": {"p": "piece.json"},
                 "instances": [{"name": "x", "component": "p", "at": [0, 0, 0]}, {"name": "y", "component": "p", "at": [0, 1, 0]}],
                 "sockets": [{"name": "out", "from": "x.right"}]}
        json.dump(inner, open(os.path.join(self.d, 'inner.json'), 'w'))
        outer = {"id": "outer", "kind": "assembly", "components": {"i": {"assembly": "inner.json"}},
                 "instances": [{"name": "one", "component": "i", "at": [0, 0, 5], "rot": [0, 180, 0], "scale": 2}]}
        inst = self._inst(self._build(outer)['file'])
        self.assertEqual(sorted(inst), ['one/x', 'one/y'])
        self.assertAlmostEqual(inst['one/y']['py'], 2.0, places=9)
        self.assertAlmostEqual(inst['one/y']['s'], 2.0, places=12)
        self.assertAlmostEqual(abs(inst['one/y']['qy']), 1.0, places=9)
        loop = {"id": "loop", "kind": "assembly", "components": {"p": "piece.json"},
                "instances": [{"name": "a", "component": "p", "attach": {"socket": "left", "to": "b.right"}},
                              {"name": "b", "component": "p", "attach": {"socket": "left", "to": "a.right"}}]}
        with self.assertRaisesRegex(ValueError, 'cannot be placed'): self._build(loop)
        dup = {"id": "dup", "kind": "assembly", "components": {"p": "piece.json"},
               "instances": [{"name": "a", "component": "p"}, {"name": "a", "component": "p"}]}
        with self.assertRaisesRegex(ValueError, 'unique'): self._build(dup)
        nosock = {"id": "nosock", "kind": "assembly", "components": {"p": "piece.json"},
                  "instances": [{"name": "a", "component": "p"}, {"name": "b", "component": "p", "attach": {"socket": "top", "to": "a.right"}}]}
        with self.assertRaisesRegex(ValueError, 'no socket'): self._build(nosock)


class OlderFiles(unittest.TestCase):
    def test_files_before_content_digests(self):
        here = os.path.dirname(os.path.abspath(__file__))
        recipe = json.load(open(os.path.join(here, 'fixture.json')))
        with tempfile.TemporaryDirectory() as d:
            rep = build.build(recipe, d, texture_max=64, preview=False, log=QUIET, cache=Off())
            from yda import identity
            meta = export.meta_of(rep['file'])
            for k in ('content', 'build_key', 'sources'): meta.pop(k, None)
            meta['tool']['version'] = '1.0.0'
            identity.set_meta(rep['file'], meta)
            old = validate.check(rep['file'])
            content = [c for c in old['checks'] if c['code'] == 'CONTENT'][0]
            self.assertEqual(content['status'], 'warn')
            self.assertNotEqual(old['status'], 'fail')
            a = export.read(rep['file'])
            self.assertEqual(len(a['lods']), len(meta['lods']))
            # And the build sees a file it did not make from these inputs, so it rebuilds it.
            again = build.build(recipe, d, texture_max=64, preview=False, log=QUIET, cache=Cache(os.path.join(d, 'c')))
            self.assertIsInstance(again['cache'], dict)
            self.assertIn('content', export.meta_of(rep['file']))


if __name__ == '__main__':
    unittest.main()
