"""Pack the pinned Poly Haven glTF grass sources for Flora's fixed indirect draws."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import urllib.request

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / 'asset'))
from yda import texture


def sources(folder, fetch):
    folder.mkdir(parents=True, exist_ok=True)
    for url, sha in json.loads((HERE / 'sources.json').read_text()).items():
        target = folder / url.split('/')[-1]
        if fetch and not target.exists():
            request = urllib.request.Request(url, headers={'User-Agent': 'YDecision/1.0 (grass asset import)'})
            with urllib.request.urlopen(request, timeout=60) as response:
                data = response.read()
            if hashlib.sha256(data).hexdigest() != sha:
                raise ValueError(f'Unexpected download for {target}')
            target.write_bytes(data)
        if hashlib.sha256(target.read_bytes()).hexdigest() != sha:
            raise ValueError(f'Grass source checksum mismatch for {target}')


def tile(folder, name, diffuse='diff'):
    def raw(path, fmt, channels):
        data = subprocess.check_output(['ffmpeg', '-v', 'error', '-i', str(folder / path),
                                        '-pix_fmt', fmt, '-f', 'rawvideo', '-'])
        return np.frombuffer(data, np.uint8).reshape(1024, 1024, channels).astype(np.float32) / 255
    colour = texture.linear(raw(f'{name}_{diffuse}_1k.jpg', 'rgb24', 3))
    mask = raw(f'{name}_alpha_1k.png', 'gray', 1)
    # Filter in premultiplied linear space. The fragment shader divides
    # surviving texels by coverage to avoid dark edges in distant tufts.
    return np.concatenate([colour * mask, mask], axis=2)


def atlas(folder):
    top = np.concatenate([tile(folder, 'grass_medium_01'), tile(folder, 'grass_medium_01', 'dry_diff')], axis=1)
    bottom = np.concatenate([tile(folder, 'grass_medium_02'), tile(folder, 'grass_bermuda_01')], axis=1)
    bc7 = texture._encoders()['bc7']
    for mip in texture.mips(np.concatenate([top, bottom], axis=0))[:7]:
        rgba = np.concatenate([texture.srgb(mip[..., :3]), mip[..., 3:]], axis=2)
        yield bc7(texture.to8(rgba))


def blades(folder, name, variants, budget):
    """Read only the tightly packed, single primitive sources in sources.json.
    Nodes are laid out for presentation. Each mesh already has a root pivot.
    """
    doc = json.loads((folder / f'{name}_1k.gltf').read_text())
    buf = (folder / f'{name}.bin').read_bytes()

    def read(index):
        a = doc['accessors'][index]
        view = doc['bufferViews'][a['bufferView']]
        cols = {'VEC3': 3, 'VEC2': 2, 'SCALAR': 1}[a['type']]
        dtype = {5126: '<f4', 5123: '<u2'}[a['componentType']]
        start = view.get('byteOffset', 0) + a.get('byteOffset', 0)
        return np.frombuffer(buf, dtype, a['count'] * cols, start).reshape(-1, cols)

    nodes = {n['name']: n['mesh'] for n in doc['nodes']}
    for suffix in variants:
        geom = doc['meshes'][nodes[name+'_'+suffix]]['primitives'][0]
        tri = read(geom['indices']).reshape(-1, 3)
        pos, normal, uv = (read(geom['attributes'][k]).copy() for k in ('POSITION', 'NORMAL', 'TEXCOORD_0'))
        # Keep whole connected blades. Prioritize taller blades, then fill
        # any remaining budget with short ones. Never slice a triangle strip.
        group = np.arange(len(pos))
        for a, b, c in tri:
            group[(group == group[b]) | (group == group[c])] = group[a]
        parts = [tri[group[tri[:, 0]] == i] for i in np.unique(group)]
        # A detached seed head only has a supporting stem in the full
        # plant. For reduced meshes use pieces reaching the root plane.
        if len(tri) > budget:
            parts = [t for t in parts if pos[t, 1].min() <= .012 * pos[:, 1].max()]
        parts.sort(key=lambda t: -pos[t, 1].max())
        selected = []
        for part in parts:
            if len(selected) + len(part) <= budget:
                selected.extend(part)
        if not selected:
            raise ValueError(f'No blade fits {name} {suffix}')
        vertices = np.concatenate([pos, normal, uv], axis=1)[np.array(selected).ravel()]
        vertices[:, :3] /= vertices[:, 1].max()
        if not np.isfinite(vertices).all() or np.abs(vertices[:, :3]).max() > 2:
            raise ValueError('Grass vertex out of bounds')
        print(name, suffix, len(selected), 'triangles')
        # Degenerate padding has a valid normal and UV.
        yield np.pad(vertices, ((0, budget*3 - len(vertices)), (0, 0)), mode='edge').astype('<f4').tobytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cache', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--fetch', action='store_true', help='Download missing pinned inputs')
    args = parser.parse_args()
    sources(args.cache, args.fetch)
    data = [struct.pack('<4sIII', b'YDG2', 9, 198, 2304)]
    data.extend(blades(args.cache, 'grass_medium_01', ['tall_a_LOD0', 'tall_b_LOD0', 'tall_c_LOD0'], 66))
    data.extend(blades(args.cache, 'grass_medium_02', ['a', 'c', 'e'], 66))
    data.extend(blades(args.cache, 'grass_bermuda_01', ['medium_c', 'medium_e', 'medium_f'], 66))
    data.extend(blades(args.cache, 'grass_medium_01', ['small_a_LOD0', 'mid_c_LOD0', 'mid_b_LOD0'], 768))
    data.extend(blades(args.cache, 'grass_medium_02', ['a', 'c', 'd'], 768))
    # A Bermuda seedling is much smaller. Fan five intact seedlings out
    # from one pivot, rotating positions and normals together.
    seedlings = list(blades(args.cache, 'grass_bermuda_01', ['seedling_a', 'seedling_b', 'seedling_c'], 152))
    for variant in range(3):
        cluster = []
        for i in range(5):
            part = np.frombuffer(seedlings[(variant+i)%3], '<f4').reshape(-1, 8).copy()
            angle = i*2.399963
            c, s = np.cos(angle), np.sin(angle)
            for x in (0, 3):
                part[:, [x, x+2]] = part[:, [x, x+2]] @ np.array([[c, s], [-s, c]])
            part[:, [0, 2]] += np.array([c, s])*.48
            cluster.append(part)
        data.append(np.pad(np.vstack(cluster), ((0, 24), (0, 0)), mode='edge').tobytes())
    data.extend(atlas(args.cache))
    args.output.write_bytes(b''.join(data))


if __name__ == '__main__':
    main()
