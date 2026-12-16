"""Blender adapter checks; skipped when Blender is not installed (set YD_BLENDER to choose one)."""
import os, subprocess, sys, tempfile, unittest
import numpy as np
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import blender, geom, uv, mesh, bake, build, export, importers
from yda.cache import Cache

B = blender.find()


def volume(m):
    p = m.P[m.T]
    return np.einsum('ij,ij->i', p[:, 0], np.cross(p[:, 1], p[:, 2])).sum() / 6


@unittest.skipIf(B is None, 'Blender not found')
class Blender(unittest.TestCase):
    def test_bevel_and_cut(self):
        box = geom.box((1, 1, 1))
        hole = mesh.transform(geom.box((0.4, 0.4, 2)), mesh.matrix(at=(0, 0, 0)))
        out = B.process(box, {'bevel': 0.05, 'segments': 2}, [hole])
        _, c = mesh.edges(out.T)
        self.assertTrue((c == 2).all())                                   # closed
        self.assertLess(abs(volume(out) - (1 - 0.16)), 0.03)               # the hole is gone, bevels shave a little
        self.assertLess(np.abs(out.P).max(), 0.5 + 1e-6)

    def test_bake_flat_box(self):
        m, size, _ = uv.pack(uv.charts(geom.rounded_box((0.6, 0.4, 0.4), 0.02)), 64, 64)
        R = mesh.to_render(m, m.uv)
        out = B.bake(R, geom.subdivide(geom.rounded_box((0.6, 0.4, 0.4), 0.02)), 64, samples=8, log=lambda *a: None)
        k = bake.surface_maps(R, 64)['mask']
        self.assertGreater(out['coverage'], 0.97)
        self.assertGreater(np.median(out['normal'][k][:, 2]), 0.99)       # same shape: flat normal map
        self.assertGreater(np.median(out['ao'][k]), 0.95)                 # nothing around it: open


    def test_import_fbx_and_blend(self):
        """A GLB made here goes into Blender and out as FBX (in centimetres, z up) and as a .blend with a modifier;
        both come back through the importer with the shape, the material and the modifier applied."""
        with tempfile.TemporaryDirectory() as d:
            box = geom.box((0.6, 0.4, 0.2))
            glb = os.path.join(d, 'box.glb')
            importers.write_glb(glb, box.P, box.T, material=dict(name='paint', baseColorFactor=[0.7, 0.2, 0.1, 1], roughnessFactor=0.4, metallicFactor=0))
            # FBX as other tools write it: ASCII 7.4, centimetres, z up. (Blender's own FBX exporter is not used: in some
            # packages its Python add-on does not run.)
            V = box.P[:, [0, 2, 1]] * [100, -100, 100]
            idx = ','.join('%d,%d,%d' % (a, b, -c - 1) for a, b, c in box.T)
            fbx_text = """; FBX 7.4.0 project file
FBXHeaderExtension:  {
\tFBXHeaderVersion: 1003
\tFBXVersion: 7400
}
GlobalSettings:  {
\tVersion: 1000
\tProperties70:  {
\t\tP: "UpAxis", "int", "Integer", "",2
\t\tP: "UpAxisSign", "int", "Integer", "",1
\t\tP: "FrontAxis", "int", "Integer", "",1
\t\tP: "FrontAxisSign", "int", "Integer", "",-1
\t\tP: "CoordAxis", "int", "Integer", "",0
\t\tP: "CoordAxisSign", "int", "Integer", "",1
\t\tP: "UnitScaleFactor", "double", "Number", "",1
\t}
}
Objects:  {
\tGeometry: 1000, "Geometry::box", "Mesh" {
\t\tVertices: *%d {
\t\t\ta: %s
\t\t}
\t\tPolygonVertexIndex: *%d {
\t\t\ta: %s
\t\t}
\t\tGeometryVersion: 124
\t\tLayerElementMaterial: 0 {
\t\t\tVersion: 101
\t\t\tName: ""
\t\t\tMappingInformationType: "AllSame"
\t\t\tReferenceInformationType: "IndexToDirect"
\t\t\tMaterials: *1 {
\t\t\t\ta: 0
\t\t\t}
\t\t}
\t\tLayer: 0 {
\t\t\tVersion: 100
\t\t\tLayerElement:  {
\t\t\t\tType: "LayerElementMaterial"
\t\t\t\tTypedIndex: 0
\t\t\t}
\t\t}
\t}
\tModel: 2000, "Model::box", "Mesh" {
\t\tVersion: 232
\t}
\tMaterial: 3000, "Material::paint", "" {
\t\tVersion: 102
\t\tShadingModel: "phong"
\t\tProperties70:  {
\t\t\tP: "DiffuseColor", "Color", "", "A",0.7,0.2,0.1
\t\t}
\t}
}
Connections:  {
\tC: "OO",2000,0
\tC: "OO",1000,2000
\tC: "OO",3000,2000
}
""" % (V.size, ','.join('%.4f' % x for x in V.ravel()), box.T.size, idx)
            open(os.path.join(d, 'box.fbx'), 'w').write(fbx_text)
            script = (
                "import bpy\n"
                "bpy.ops.wm.read_factory_settings(use_empty=True)\n"
                "bpy.ops.import_scene.gltf(filepath=%r)\n"
                "ob = [o for o in bpy.data.objects if o.type == 'MESH'][0]\n"
                "ob.modifiers.new('sub', 'SUBSURF').levels = 1\n"
                "bpy.ops.wm.save_as_mainfile(filepath=%r)\n") % (glb, os.path.join(d, 'box.blend'))
            r = subprocess.run([B.exe, '-b', '--factory-startup', '--python-exit-code', '1', '--python-expr', script], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr[-2000:])
            fbx = importers.load(os.path.join(d, 'box.fbx'), B)
            P = np.vstack([p.P for p in fbx.parts])
            self.assertLess(np.abs(np.ptp(P, 0) - [0.6, 0.4, 0.2]).max(), 1e-3)   # metres and y up, after the round trip
            self.assertEqual([m.name for m in fbx.materials], ['paint'])
            self.assertLess(np.abs(np.asarray(fbx.materials[0].albedo) - [0.7, 0.2, 0.1]).max(), 0.01)   # its colour came through
            blend = importers.load(os.path.join(d, 'box.blend'), B)
            nb = sum(len(p.T) for p in blend.parts)
            self.assertGreater(nb, 4 * 12 - 1)   # the subdivision modifier applied: more than the 12 triangles
            # And through a recipe, cached: the second build of the same .blend is up to date.
            rec = {"id": "imp_blend", "class": "prop", "materials": {"paint": {"import": "paint"}},
                   "parts": [{"name": "body", "shape": "import", "file": os.path.join(d, 'box.blend')}],
                   "collision": {"mode": "hull"}, "bake": {"ao": False}}
            c = Cache(os.path.join(d, 'cache'))
            rep = build.build(rec, d, texture_max=64, preview=False, blender=B, log=lambda *a: None, cache=c)
            self.assertNotEqual(rep['status'], 'fail', [x for x in rep['checks'] if x['status'] == 'fail'])
            self.assertEqual(export.meta_of(rep['file'])['sources'][0]['file'], 'box.blend')
            self.assertEqual(build.build(rec, d, texture_max=64, preview=False, blender=B, log=lambda *a: None, cache=Cache(c.root))['cache'], 'up to date')


if __name__ == '__main__':
    unittest.main()
