"""Bake and import regression after native compilation (yda.bakecheck): normal map orientation, detail transfer,
colour space. Every case reads the built .yda (BC5/BC7, regenerated UVs, stored tangents), not the bake's arrays."""
import os, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import bakecheck, build, export, geom, importers, texture   # noqa: E402
from yda.cache import Off                                             # noqa: E402
from test_import import _png, _box_corners, _recipe, QUIET           # noqa: E402


def _quad_glb(path, images, name='paint', **material):
    """A 1 m square facing +z; glTF UVs: u = x + 0.5, v = 0.5 - y (image top at +y). material: extra glTF fields."""
    P = np.array([[-0.5, -0.5, 0], [0.5, -0.5, 0], [0.5, 0.5, 0], [-0.5, 0.5, 0]], float)
    T = np.array([[0, 1, 2], [0, 2, 3]])
    uv = np.stack([P[T][..., 0] + 0.5, 0.5 - P[T][..., 1]], -1)
    importers.write_glb(path, P, T, uv=uv, material=dict(dict(name=name, baseColorFactor=[1, 1, 1, 1], roughnessFactor=1.0, metallicFactor=0.0), **material),
                        images=images)


def _covered(path, slot):
    a = export.read(path); size = a['meta']['texture']['size']
    fmt, _, data = a['textures'][slot][0]
    img = texture.decode(fmt, data, size)
    from yda.raster import coverage
    L = a['lods'][0]
    mask = coverage(L['UV0'][L['I']] * size, size, size) > 0
    return img[mask]


class Bump(unittest.TestCase):
    """Low: a box. High: the same box with a raised bump on +z (as test_import's CPU bake)."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(); d = cls.tmp.name
        low, high = os.path.join(d, 'low.obj'), os.path.join(d, 'high.obj')
        P, T = _box_corners((0.4, 0.4, 0.4)); importers.write_obj(low, P, T, material='paint')
        hb = geom.subdivide(geom.box((0.4, 0.4, 0.4)))
        for _ in range(3): hb = geom.subdivide(hb)
        Q = hb.P.copy(); top = Q[:, 2] > 0.199
        Q[top, 2] += 0.03 * np.exp(-(Q[top, 0] ** 2 + Q[top, 1] ** 2) / 0.002)
        importers.write_obj(high, Q, hb.T, material='paint')
        cls.high = (Q, hb.T)
        r = _recipe(low, 'paint', id='bk_bump', bake={"ao": False, "highpoly": "cpu", "source": {"file": high}, "reach": 0.03})
        r['materials'] = {"paint": "painted_steel_green"}
        # cache off on purpose: that path once skipped the high-poly bake without a word (flat normal map shipped)
        cls.rep = build.build(r, d, texture_max=128, preview=False, log=QUIET, cache=Off(), blender=None)

    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()

    def test_bump_drawn_raised(self):
        self.assertTrue(export.meta_of(self.rep['file'])['bake']['highpoly'])
        r = bakecheck.check(self.rep['file'], *self.high, n=6000, reach=0.03)
        self.assertGreater(r['hit'], 0.95)
        self.assertGreater(r['detail'], 30)
        self.assertGreater(r['agree'], 0.8, r)
        self.assertLess(r['inverted'], 0.05, r)
        self.assertLess(r['false_tilt'], 0.02, r)

    def test_inverted_green_is_caught(self):
        r = bakecheck.check(self.rep['file'], *self.high, n=6000, reach=0.03, flip_green=True)
        self.assertGreater(r['inverted'], 0.25, r)

    def test_chart_borders_clean(self):
        r = bakecheck.check(self.rep['file'], *self.high, n=6000, reach=0.03)
        self.assertGreater(r['border'], 0.05, r)                     # enough points sit on border texels to judge
        self.assertLess(r['false_tilt_border'], 0.05, r)

    def test_border_bleeding_is_caught(self):
        # what a neighbour chart bleeding in looks like: border texels of every chart drawn leaning 0.6 along red
        def bleed(img, lab):
            img[bakecheck.near_border(lab, 1) & (lab >= 0)] = [0.6, 0.0]
            return img
        r = bakecheck.check(self.rep['file'], *self.high, n=6000, reach=0.03, edit_map=bleed)
        self.assertGreater(r['false_tilt_border'], 0.3, r)
        self.assertLess(r['false_tilt_inner'], 0.02, r)


def _bumped_box(at, mirror=False):
    """High-poly 0.4 m box at `at` with an off-centre ridge on +z (leaning along +x and +y); mirrored in x if asked."""
    hb = geom.subdivide(geom.box((0.4, 0.4, 0.4)))
    for _ in range(3): hb = geom.subdivide(hb)
    Q = hb.P.copy(); top = Q[:, 2] > 0.199
    Q[top, 2] += 0.03 * np.exp(-((Q[top, 0] - 0.06) ** 2 / 0.004 + (Q[top, 1] + 0.03) ** 2 / 0.001))
    T = hb.T
    if mirror: Q[:, 0] = -Q[:, 0]; T = T[:, [0, 2, 1]]
    return Q + at, T


class MirroredPart(unittest.TestCase):
    """Low: a box part at x +0.4 with `mirror: x`, so a reflected copy at -0.4 whose UV charts come out of the part
    wound the other way. High: one source with both boxes, the ridge mirrored with them. The reflected copy must draw
    the ridge raised, the way the high-poly leans, as the original does."""
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory(); d = cls.tmp.name
        low, high = os.path.join(d, 'low.obj'), os.path.join(d, 'high.obj')
        P, T = _box_corners((0.4, 0.4, 0.4)); importers.write_obj(low, P, T, material='paint')
        (a, ta), (b, tb) = _bumped_box([0.4, 0, 0]), _bumped_box([-0.4, 0, 0], mirror=True)
        cls.high = (np.vstack([a, b]), np.vstack([ta, tb + len(a)]))
        importers.write_obj(high, *cls.high, material='paint')
        r = _recipe(low, 'paint', id='bk_mirror', bake={"ao": False, "highpoly": "cpu", "source": {"file": high}, "reach": 0.03})
        r['parts'][0].update(at=[0.4, 0, 0], mirror='x')
        r['materials'] = {"paint": "painted_steel_green"}
        cls.rep = build.build(r, d, texture_max=256, preview=False, log=QUIET, cache=Off(), blender=None)

    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()

    def test_both_sides_drawn_raised(self):
        for side, sel in (('original', lambda p: p[:, 0] > 0), ('mirrored', lambda p: p[:, 0] < 0)):
            r = bakecheck.check(self.rep['file'], *self.high, n=8000, reach=0.03, select=sel)
            self.assertGreater(r['hit'], 0.95, (side, r))
            self.assertGreater(r['detail'], 20, (side, r))
            self.assertGreater(r['agree'], 0.8, (side, r))
            self.assertLess(r['inverted'], 0.05, (side, r))
            self.assertLess(r['false_tilt_border'], 0.05, (side, r))
            # uv.pack turns reflected charts the right way round (_norm_charts): the copy gets its own texels and
            # right-handed frames, so no side draws a mirrored frame. If that changes, this test must cover sign -1.
            self.assertLess(r['mirrored'], 0.01, (side, r))

    def test_blender_bake_keeps_hard_edges(self):
        # the same part baked by Cycles: the high-poly is shaded with its own corner normals (split beyond 60 degrees).
        # Smoothed across the box edges, it drew 18% of the flat sides leaning (p95 angle 31 degrees) near every edge.
        from yda import blender
        B = blender.find()
        if B is None: self.skipTest('needs Blender')
        d = self.tmp.name
        r = _recipe(os.path.join(d, 'low.obj'), 'paint', id='bk_mirror_cycles',
                    bake={"ao": False, "highpoly": "blender", "source": {"file": os.path.join(d, 'high.obj')}, "reach": 0.03})
        r['parts'][0].update(at=[0.4, 0, 0], mirror='x')
        r['materials'] = {"paint": "painted_steel_green"}
        rep = build.build(r, d, texture_max=256, preview=False, log=QUIET, cache=Off(), blender=B)
        for side, sel in (('original', lambda p: p[:, 0] > 0), ('mirrored', lambda p: p[:, 0] < 0)):
            c = bakecheck.check(rep['file'], *self.high, n=8000, reach=0.03, select=sel)
            self.assertGreater(c['agree'], 0.8, (side, c))
            self.assertLess(c['inverted'], 0.05, (side, c))
            self.assertLess(c['angle_deg'][1], 3.0, (side, c))
            self.assertLess(c['false_tilt'], 0.02, (side, c))

    def test_stored_frames_match_uvs(self):
        from yda import uv as U
        L = export.read(self.rep['file'])['lods'][0]
        self.assertLess(U.frame_errors(L['P'], L['N'], L['Tn'], L['UV0'], L['I']), 0.001)


class Imported(unittest.TestCase):
    @classmethod
    def setUpClass(cls): cls.tmp = tempfile.TemporaryDirectory()

    @classmethod
    def tearDownClass(cls): cls.tmp.cleanup()

    def build(self, name, images, report=False, **material):
        path = os.path.join(self.tmp.name, name + '.glb'); _quad_glb(path, images, **material)
        r = _recipe(path, 'paint', id='bk_' + name, collision={"mode": "none"})
        rep = build.build(r, self.tmp.name, texture_max=64, preview=False, log=QUIET, cache=Off(), blender=None)
        self.assertNotEqual(rep['status'], 'fail', [c for c in rep['checks'] if c['status'] == 'fail'])
        return (rep['file'], rep) if report else rep['file']

    def dropped(self, rep):
        c = [c for c in rep['checks'] if c['code'] == 'IMPORT_DROPPED']
        return c[0] if c and c[0]['status'] != 'pass' else None

    def test_emission_and_opacity_reported_not_mixed_in(self):
        # Base colour sRGB 186 with alpha 64 (BLEND) and a bright emission map: the file has no emission or opacity
        # slot. The albedo must stay 186 (not premultiplied by alpha, not brightened by emission) and the build must
        # say what was left out.
        base = np.dstack([np.full((8, 8, 3), 186, np.uint8), np.full((8, 8), 64, np.uint8)])
        emit = np.full((8, 8, 3), 255, np.uint8)
        f, rep = self.build('glow', dict(baseColorTexture=_png(base, 0), emissiveTexture=_png(emit, 0)), report=True,
                            alphaMode='BLEND', emissiveFactor=[1, 0.5, 0], extensions={'KHR_materials_emissive_strength': {'emissiveStrength': 4}})
        alb = _covered(f, 'albedo')[:, :3].astype(float)
        self.assertLess(abs(np.median(alb) - 186), 4, np.median(alb))
        c = self.dropped(rep)
        self.assertIsNotNone(c, rep['checks'])
        self.assertEqual(c['status'], 'warn')
        for what in ('emission map', 'emission factor', 'opacity BLEND in the base colour alpha', 'extension KHR_materials_emissive_strength'):
            self.assertIn(what, c['msg'])
        self.assertEqual(export.meta_of(f)['sources'][0]['dropped']['paint'][0], 'opacity BLEND in the base colour alpha')

    def test_mapped_to_a_preset_is_not_reported(self):
        # the same glowing, blended source material mapped to a preset: the recipe did not ask for its look
        path = os.path.join(self.tmp.name, 'glow_preset.glb')
        base = np.dstack([np.full((8, 8, 3), 186, np.uint8), np.full((8, 8), 64, np.uint8)])
        _quad_glb(path, dict(baseColorTexture=_png(base, 0)), alphaMode='BLEND', emissiveFactor=[1, 1, 1])
        r = _recipe(path, 'paint', id='bk_glow_preset', collision={"mode": "none"}); r['materials'] = {'paint': 'painted_steel_green'}
        rep = build.build(r, self.tmp.name, texture_max=64, preview=False, log=QUIET, cache=Off(), blender=None)
        self.assertIsNone(self.dropped(rep))

    def test_opaque_alpha_is_not_reported(self):
        # glTF OPAQUE ignores alpha: a base colour image with alpha loses nothing, and its colour stays as it is
        base = np.dstack([np.full((8, 8, 3), 186, np.uint8), np.full((8, 8), 10, np.uint8)])
        f, rep = self.build('opaque_alpha', dict(baseColorTexture=_png(base, 0)), report=True)
        self.assertIsNone(self.dropped(rep))
        self.assertLess(abs(np.median(_covered(f, 'albedo')[:, :3].astype(float)) - 186), 4)

    def test_grey_images(self):
        # a grey metallic-roughness map is rough = metal = its value (it was an empty channel), grey + alpha base
        # colour is its grey: both linear and sRGB data keep their value whatever the channel count
        mr = np.full((8, 8), 64, np.uint8)
        base = np.dstack([np.full((8, 8), 186, np.uint8), np.full((8, 8), 255, np.uint8)])
        f = self.build('grey_maps', dict(baseColorTexture=_png(base, 0), metallicRoughnessTexture=_png(mr, 0)), metallicFactor=1.0)
        orm = _covered(f, 'orm')[:, :3].astype(float)
        self.assertLess(abs(np.median(orm[:, 1]) - 64), 4, np.median(orm[:, 1]))
        self.assertLess(abs(np.median(orm[:, 2]) - 64), 4, np.median(orm[:, 2]))
        self.assertLess(abs(np.median(_covered(f, 'albedo')[:, :3].astype(float)) - 186), 4)

    def test_base_colour_stays_srgb(self):
        # sRGB 186 grey must come out as 186 in the BC7 sRGB albedo (not 221 or 128: a double or missing conversion);
        # roughness 64 and metal 0 are linear data and must not be converted at all.
        base = np.full((8, 8, 3), 186, np.uint8)
        mr = np.zeros((8, 8, 3), np.uint8); mr[..., 1] = 64
        f = self.build('grey', dict(baseColorTexture=_png(base, 0), metallicRoughnessTexture=_png(mr, 0)))
        alb = _covered(f, 'albedo')[:, :3].astype(float); orm = _covered(f, 'orm')[:, :3].astype(float)
        self.assertLess(abs(np.median(alb) - 186), 4, np.median(alb))
        self.assertLess(abs(np.median(orm[:, 1]) - 64), 4, np.median(orm[:, 1]))
        self.assertLess(np.median(orm[:, 2]), 4)

    def test_imported_normal_map_orientation(self):
        # A constant tangent-space normal leaning 0.3 along red, then along green (glTF: +x right, +y up the image).
        # On the quad, red must lean the surface towards +x, green towards +y (the image's top).
        for ch, axis in ((0, 0), (1, 1)):
            n = np.full((8, 8, 3), 128, np.uint8); n[..., 2] = 250; n[..., ch] = int(round((0.3 * 0.5 + 0.5) * 255))
            base = np.full((8, 8, 3), 128, np.uint8)
            f = self.build('lean%d' % ch, dict(baseColorTexture=_png(base, 0), normalTexture=_png(n, 0)))
            W = bakecheck.world_normals(f, 2000)
            front = W['N'][:, 2] > 0.9                      # the face towards +z (the quad's front)
            lean = W['M'][front].mean(0)
            self.assertGreater(lean[axis], 0.2, (ch, lean))
            self.assertLess(abs(lean[1 - axis]), 0.1, (ch, lean))


if __name__ == '__main__':
    unittest.main()
