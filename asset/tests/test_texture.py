import os, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import texture, material, bake, geom, uv, mesh


class Texture(unittest.TestCase):
    def picture(self, n=64):
        y, x = np.mgrid[0:n, 0:n] / n
        return np.stack([x, y, 0.5 + 0.5 * np.sin(x * 9) * np.cos(y * 7)], -1)

    def test_bc7_round_trip(self):
        a = self.picture()
        fmt, levels = texture.encode('orm', a)
        self.assertEqual(fmt, texture.BC7_UNORM)
        self.assertEqual(len(levels), 5)                      # 64 .. 4
        self.assertEqual([len(l) for l in levels], [4096, 1024, 256, 64, 16])
        d = texture.decode(fmt, levels[0], 64)
        self.assertGreater(texture.psnr(d[..., :3], texture.to8(a)), 38)

    def test_bc5_round_trip(self):
        a = self.picture()
        n = np.stack([a[..., 0] - 0.5, a[..., 1] - 0.5, np.ones(a.shape[:2])], -1)
        fmt, levels = texture.encode('normal', n)
        d = texture.decode(fmt, levels[0], 64)
        ref = texture.to8((n / np.linalg.norm(n, axis=-1, keepdims=True))[..., :2] * 0.5 + 0.5)
        self.assertGreater(texture.psnr(d, ref), 40)

    def test_png(self):
        with tempfile.TemporaryDirectory() as t:
            p = os.path.join(t, 'a.png')
            texture.png(p, self.picture(32))
            self.assertEqual(open(p, 'rb').read(8), b'\x89PNG\r\n\x1a\n')

    def test_presets_calibrated(self):
        for name, p in material.PRESETS.items():
            lum = np.dot(p['albedo'], [0.2126, 0.7152, 0.0722])
            if p['metal']: self.assertGreaterEqual(lum, 0.45, name)
            else: self.assertTrue(0.012 <= lum <= 0.8, name)

    def test_bake_and_synthesis(self):
        m = uv.charts(geom.rounded_box((0.6, 0.4, 0.4), 0.03, seg=4))
        m, size, d = uv.pack(m, 128, 128)
        R = mesh.to_render(m, m.uv)
        maps = bake.surface_maps(R, size)
        self.assertGreater(maps['mask'].mean(), 0.4)
        c = bake.curvature(maps, 1 / d)
        self.assertGreater(c[maps["mask"]].max(), 0.2)          # the 3 cm round edges are convex
        self.assertLess(np.median(np.abs(c[maps['mask']])), 0.1)  # the sides are flat
        ao = bake.texture_ao(R, maps, size)
        self.assertGreater(np.median(ao[maps['mask']]), 0.8)    # a lone box is mostly open
        k = maps['mask']
        ctx = material.Ctx(maps['P'][k], maps['N'][k], ao[k], c[k])
        spec = {'preset': 'painted_steel_green', 'layers': [{'type': 'edge_wear', 'to': 'bare_steel'}, {'type': 'grime'}]}
        alb, rough, metal, h = material.synthesise(spec, ctx)
        self.assertEqual(alb.shape, (k.sum(), 3))
        self.assertGreater(metal.max(), 0.5)                    # some edges are worn to steel
        self.assertLess(metal.mean(), 0.3)

    def test_voxel_ao_enclosed(self):
        outer = geom.box((1, 1, 1))
        R = mesh.to_render(outer, np.zeros((len(outer.T), 3, 2)))
        v = bake.Voxels(R, res=48)
        inside = v.ao(np.array([[0, 0, 0.0]]), np.array([[0, 1, 0.0]]), 0.4)
        outside = v.ao(np.array([[0, 0.5, 0.0]]), np.array([[0, 1, 0.0]]), 0.4)
        self.assertLess(inside[0], 0.3); self.assertGreater(outside[0], 0.95)

    def test_periodic_noise(self):
        from yda import noise
        p = np.random.default_rng(1).random((50, 3)) * 3
        a = noise.fbm(p, 4, period=(4, None, None)); b = noise.fbm(p + [4, 0, 0], 4, period=(4, None, None))
        self.assertLess(np.abs(a - b).max(), 1e-9)


    def test_png_reader_filters(self):
        # The game's PNGs come filtered (stb_image_write): read every filter type back exactly.
        import struct, zlib
        from yda import compare
        rng = np.random.default_rng(1)
        img = rng.integers(0, 256, (9, 7, 3)).astype(np.uint8)
        rows, prev = [], np.zeros(7 * 3, int)
        for y in range(9):
            line = img[y].reshape(-1).astype(int)
            f = y % 5
            left = np.concatenate([[0] * 3, line[:-3]])
            ul = np.concatenate([[0] * 3, prev[:-3]])
            if f == 0: enc = line
            elif f == 1: enc = line - left
            elif f == 2: enc = line - prev
            elif f == 3: enc = line - (left + prev) // 2
            else:
                pa, pb, pc = np.abs(prev - ul), np.abs(left - ul), np.abs(left + prev - 2 * ul)
                enc = line - np.where((pa <= pb) & (pa <= pc), left, np.where(pb <= pc, prev, ul))
            rows.append(bytes([f]) + (enc & 255).astype(np.uint8).tobytes())
            prev = line
        chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
        data = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 7, 9, 8, 2, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(b''.join(rows))) + chunk(b'IEND', b''))
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'f.png')
            open(path, 'wb').write(data)
            self.assertTrue((compare.read_png(path) == img).all())
            texture.png(path, img)
            self.assertTrue((compare.read_png(path) == img).all())


if __name__ == '__main__':
    unittest.main()
