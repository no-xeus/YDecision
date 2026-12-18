"""ydb.topo.canonical: a mesh whose vertices, faces and loop starts were shuffled comes out identical to the original,
UVs following their corners; a union exports the same mesh on every run. Needs Blender (YD_BLENDER or on the PATH)."""
import json, os, subprocess, sys, tempfile, unittest
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from yda import blender

YDB = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'blender')

SCRIPT = r'''
import sys, json, random
sys.path.insert(0, %(ydb)r)
import bpy, bmesh
from ydb import topo as T


def box(name, lo, hi):
    bm = bmesh.new()
    v = [bm.verts.new([(lo, hi)[(k >> i) & 1][i] for i in range(3)]) for k in range(8)]
    for f in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
        bm.faces.new([v[i] for i in f])
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    ob = bpy.data.objects.new(name, me); bpy.context.scene.collection.objects.link(ob)
    return ob


def dump(bm):
    uv = bm.loops.layers.uv.active
    return dict(P=[[round(c, 9) for c in v.co] for v in bm.verts],
                F=[[f.material_index] + [l.vert.index for l in f.loops] for f in bm.faces],
                UV=[[[round(c, 6) for c in l[uv].uv] for l in f.loops] for f in bm.faces] if uv else None)


runs = []
for _ in range(3):
    for o in list(bpy.data.objects): bpy.data.objects.remove(o)
    a = box('a', (0, 0, 0), (1, 1, 0.2)); b = box('b', (0.3, 0.3, 0.1), (0.6, 0.7, 0.5)); c = box('c', (0.2, 0.0, 0.2), (0.8, 0.1, 0.3))
    u = T.union([a, b, c], 'u')
    bm = bmesh.new(); bm.from_mesh(u.data); bm.verts.ensure_lookup_table()
    runs.append(dump(bm)); bm.free()

# the property: shuffle order and loop starts (a UV per corner from its position), canonical gives back the same mesh
bm = bmesh.new(); bm.from_mesh(u.data)
uv = bm.loops.layers.uv.new('UVMap')
for f in bm.faces:
    f.material_index = f.index %% 2
    for l in f.loops: l[uv].uv = (l.vert.co.x + 0.5 * l.vert.co.z, l.vert.co.y)
T.canonical(bm); want = dump(bm)
rng = random.Random(7)
for f in list(bm.faces):
    vs = [l.vert for l in f.loops]; uvs = [tuple(l[uv].uv) for l in f.loops]; m = f.material_index; k = rng.randrange(len(vs))
    bmesh.ops.delete(bm, geom=[f], context='FACES_ONLY')
    g = bm.faces.new(vs[k:] + vs[:k]); g.material_index = m
    for l, t in zip(g.loops, uvs[k:] + uvs[:k]): l[uv].uv = t
for seq in (bm.verts, bm.faces, bm.edges):
    r = {e: rng.random() for e in seq}; seq.sort(key=lambda e: r[e]); seq.index_update()
for v in bm.verts: v.co.x += 1e-8                                  # last-bit noise, as the exact solver leaves
shuffled = dump(bm)
T.canonical(bm); got = dump(bm)
print('YDRESULT ' + json.dumps(dict(runs=runs, want=want, got=got, shuffled_differs=shuffled != want)))
'''


@unittest.skipIf(blender.find() is None, 'needs Blender')
class Canonical(unittest.TestCase):
    def test_order_independent(self):
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, 'check.py')
            with open(p, 'w') as f: f.write(SCRIPT % dict(ydb=os.path.abspath(YDB)))
            out = subprocess.run([blender.find().exe, '-b', '--factory-startup', '--python-exit-code', '1', '--python', p],
                                 capture_output=True, text=True, timeout=300)
        line = [l for l in out.stdout.splitlines() if l.startswith('YDRESULT ')]
        self.assertTrue(line, out.stdout[-2000:] + out.stderr[-2000:])
        r = json.loads(line[0][9:])
        self.assertTrue(r['shuffled_differs'])                        # the shuffle did change the order
        self.assertEqual(r['got'], r['want'])
        self.assertEqual(r['runs'][0], r['runs'][1]); self.assertEqual(r['runs'][0], r['runs'][2])
        F = r['runs'][0]['F']
        self.assertTrue(all(f[1] == min(f[1:]) for f in F))          # each face starts at its lowest vertex
        self.assertEqual(F, sorted(F, key=lambda f: (f[0], f[1:])))


if __name__ == '__main__':
    unittest.main()
