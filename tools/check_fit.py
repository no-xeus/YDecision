"""Count intersecting triangle pairs in selected clothing layers of real poses.
A contact is a review signal, not proof of a visible defect. No scene changes.
"""
from pathlib import Path
import struct
import sys
import numpy as np
from mathutils.bvhtree import BVHTree

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'models'))
from wardrobe import VERTEX


def smooth(a, b, t):
    x = np.clip((t-a)/(b-a), 0, 1)
    return x*x*(3-2*x)


def tree(vertices, selected, mats, shape):
    # Reproduce suit.vert for body garments only. Head, wraps and hair have
    # their own deformation paths and are deliberately outside this test.
    unique, tri = np.unique(np.concatenate(selected), return_inverse=True)
    g = vertices[unique]
    p = g['p'].copy()
    x, y, z = p.T
    region = smooth(.55,.94,y)*(1-smooth(1.43,1.56,y))*(1-smooth(.225,.43,abs(x)))
    width = shape[2]+(shape[1]-shape[2])*smooth(.93,1.14,y)
    width += (shape[0]-width)*smooth(1.14,1.37,y)
    waist = smooth(.92,1.115,y)*(1-smooth(1.115,1.31,y))
    hip = smooth(.59,.87,y)*(1-smooth(.87,1.06,y))
    core = 1-smooth(.16,.29,abs(x))
    front = smooth(-.05,.10,z)
    x *= 1+(width-1)*region
    z *= 1+(shape[3]-1)*region+core*((shape[1]-1)*waist*front+(shape[2]-1)*hip*(1-front))
    weights = g['w'].astype(float)
    weights /= weights.sum(1,keepdims=True)
    posed = np.zeros_like(p)
    for j in range(4):
        mat = mats[g['b'][:,j]]
        posed += (np.einsum('ijk,ik->ij',mat[:,:3,:3],p)+mat[:,:3,3])*weights[:,j:j+1]
    return BVHTree.FromPolygons(posed.tolist(), tri.reshape(-1,3).tolist(), all_triangles=True)


def check(mesh, poses):
    with open(mesh, 'rb') as f:
        magic, count, links, nv, ni, tones, revision, _ = struct.unpack('<8I', f.read(32))
        assert magic == 0x59444F43 and revision == 1
        f.seek(count*40 + tones*32 + 22*28 + 24 + 32*links, 1)
        vertices = np.fromfile(f, VERTEX, nv)
        indices = np.fromfile(f, '<u4', ni)
    sums = np.zeros((3, 3), dtype=int)
    print('pose,person,top-trousers,body-trousers,body-harness')
    with open(poses) as f:
        for name in f:
            action, *shape = map(float, next(f).split())
            mats = np.fromstring(next(f), sep=' ').reshape(22+3*links, 4, 3).transpose(0,2,1)
            ranges = np.fromstring(next(f), dtype=int, sep=' ').reshape(-1,3)
            groups = {'body': [], 'top': [], 'pants': [], 'harness': []}
            for slot, start, n in ranges:
                if slot < 18:
                    group = 'body'
                elif slot == 20:
                    group = 'top'
                elif 23 <= slot <= 25:
                    group = 'pants'
                elif slot == 29:
                    group = 'harness'
                else:
                    continue
                groups[group].append(indices[start:start+n])
            trees = {k:tree(vertices,v,mats,shape) for k,v in groups.items() if v}
            pairs = [('top','pants'), ('body','pants'), ('body','harness')]
            counts = [len(trees[a].overlap(trees[b])) if a in trees and b in trees else 0 for a,b in pairs]
            sums[int(action)] += counts
            print(('idle','run','seat')[int(action)], name.strip(), *counts, sep=',')
    print('Totals by pose', sums, sep='\n')


if __name__ == '__main__':
    check(*sys.argv[sys.argv.index('--')+1:])
