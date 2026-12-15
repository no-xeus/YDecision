"""Finish body.py's baked mesh. Reuse its rig, cloth folds, occlusion and coverage bits.
For a quick iteration: python3 models/wardrobe.py base.mesh models/body.mesh
"""
import struct
from pathlib import Path
import numpy as np
from federation import NAVY, SILVER

VERTEX = np.dtype([('p', '<3f'), ('n', '<u4'), ('look', '<u4'), ('b', '4u1'), ('w', '4u1'), ('c', '4u1')])
PART = struct.Struct('<4Ii20s')
FABRIC, LEATHER, HAIR = 17, 18, 16
TOP, LEFT, RIGHT, WRAP, HAT, IMPLANT, HARNESS, GUARDS = 20, 21, 22, 26, 27, 28, 29, 30
INK, GOLD = (32, 36, 44), (192, 146, 67)


def unit(p):
    return p / np.maximum(np.linalg.norm(p, axis=-1, keepdims=True), 1e-10)


def pack(n):
    n = n / np.maximum(abs(n).sum(1, keepdims=True), 1e-10)
    xy = np.where(n[:, 2:] < 0, (1 - abs(n[:, [1, 0]])) * np.where(n[:, :2] >= 0, 1, -1), n[:, :2])
    q = np.round(xy * 32767).astype(np.int32) & 65535
    return q[:, 0] | q[:, 1] << 16


def unpack(n):
    xy = n.copy().view('<i2').reshape(-1, 2) / 32767
    z = 1 - abs(xy).sum(1, keepdims=True)
    return unit(np.column_stack((xy - np.sign(xy) * np.maximum(-z, 0), z)))


class Mesh:
    def __init__(self, path):
        with open(path, 'rb') as f:
            self.head = list(struct.unpack('<8I', f.read(32)))
            magic, count, links, nv, ni, tones, revision, _ = self.head
            if magic != 0x59444F43 or revision:
                raise ValueError('Expected an unextended body.py mesh')
            self.parts = [PART.unpack(f.read(PART.size)) for _ in range(count)]
            self.rig = f.read(tones * 32 + 22 * 28 + 24 + 32 * links)
            self.vertices = [np.frombuffer(f.read(nv * 32), VERTEX)]
            self.indices = [np.frombuffer(f.read(ni * 4), '<u4')]

    def append(self, slot, kind, v, t, mask=0, bit=-1):
        assert len(kind.encode()) < 20 and np.isfinite(v['p']).all()
        self.parts.append((self.head[4], t.size, slot, mask, bit, kind.encode()))
        self.indices.append((t.ravel() + self.head[3]).astype('<u4'))
        self.vertices.append(v)
        self.head[3] += len(v)
        self.head[4] += t.size

    def cut(self, slot, source, kind, tailor):
        for start, count, s, mask, bit, label in list(self.parts):
            if s != slot or label.rstrip(b'\0').decode() != source:
                continue
            ids, local = np.unique(self.indices[0][start:start+count], return_inverse=True)
            v = self.vertices[0][ids]
            t = tailor(v, local.reshape(-1, 3))
            self.append(slot, kind, v, t, mask, bit)

    def save(self, path):
        self.head[1] = len(self.parts)
        self.head[6] = 1
        with open(path, 'wb') as f:
            f.write(struct.pack('<8I', *self.head))
            for part in self.parts:
                f.write(PART.pack(*part))
            f.write(self.rig)
            for data in self.vertices + self.indices:
                f.write(data.tobytes())


def panels(v, t):
    # Connected components by position, ignoring split normals and colour seams.
    _, ids = np.unique(v['p'].round(5), axis=0, return_inverse=True)
    corners = ids.ravel()[t]
    group = np.arange(ids.max() + 1)
    while True:
        before = group.copy()
        np.minimum.at(group, corners.ravel(), np.repeat(group[corners].min(1), 3))
        group = group[group]
        if np.array_equal(before, group):
            return group[corners[:, 0]]


def clothes(mesh):
    for slot in (TOP, LEFT, RIGHT):
        for kind in ('transit', 'shell', 'parka'):
            def tailor(v, t):
                # Remove rank strips, badges and the service belt before reshaping the cloth.
                t = t[((v['look'][t] & 255) == FABRIC).all(1)]
                p = v['p']
                if slot == TOP:
                    groups = panels(v, t)
                    # Keep the collar and torso, discard four separate uniform pocket flaps.
                    upper = np.unique(groups[p[t, 1].max(1) > 1.45])
                    t = t[np.isin(groups, upper)]
                x, y, z = p.T.copy()
                n = unpack(v['n'])
                strength = np.interp(y, [0.92, 1.24, 1.48, 1.59], [1, 1, 0.8, 0])
                strength *= np.interp(abs(x), [0.38, 0.51], [1, 0])
                # Keep the seam displacement continuous across both halves of the armhole.
                amount = {'transit': -0.003, 'shell': 0.027, 'parka': 0.039}[kind]
                p += n * (strength * amount)[:, None]
                torso = np.clip((0.31 - abs(x)) / 0.115, 0, 1)
                if kind == 'parka':
                    hem = np.clip((1.18 - y) / 0.25, 0, 1) * torso
                    p[:, 1] -= 0.29 * hem
                    p[:, 0] *= 1 + 0.16 * hem
                    p[:, 2] += 0.036 * hem * np.sign(z - 0.025)
                    if slot == TOP:
                        # Follow the advancing thigh below the hips. Share the centre seam.
                        low = p[:, 1] < .99
                        blend = np.clip((.99-p[low,1])/.22, 0, 1)
                        left = np.clip(.5 + p[low,0]/.16, 0, 1)
                        v['b'][low] = [0,14,18,0]
                        v['w'][low] = np.rint(255*np.column_stack((1-blend, blend*left, blend*(1-left), 0*blend)))
                if kind == 'shell':
                    p[:, 1] += 0.055 * np.clip((1.15 - y) / 0.22, 0, 1) * torso
                # Preserve the baked abrasion in a neutral slate dye base.
                v['c'][:, :3] = np.clip(v['c'][:, 2:3] / 61 * [76, 91, 103], 0, 255)
                if kind != 'transit':
                    trim = ((abs(x) < 0.008) & (z > 0.09)) | ((y < 0.949) & (abs(x) < 0.24))
                    v['c'][trim, :3] = INK
                    v['c'][(y > 1.52) & (abs(x) < 0.11), :3] = (186, 218, 91) if kind == 'shell' else (202, 185, 157)
                return t
            mesh.cut(slot, 'uniform', kind, tailor)

    for kind in ('mantle', 'desert'):
        def drape(v, t):
            p = v['p']
            x, y, z = p.T.copy()
            fall = np.clip((1.43 - y) / 0.82, 0, 1)
            if kind == 'mantle':
                p[:, 1] += fall * (0.18 + 0.28 * np.tanh(x * 7))
                p[:, 2] += fall * 0.025
            else:
                p[:, 1] += fall * (0.16 - 0.12 * np.tanh(x * 8))
            # Clear belt hardware and the folded sleeve beneath the front panel.
            front = np.clip((z - .035) * 12, 0, 1)
            p[:, 2] += .051 * front * np.clip((1.48 - y) * 4, 0, 1)
            edge = v['c'][:, 0].astype(float) > v['c'][:, 1] * 1.35
            v['c'][edge, :3] = SILVER if kind == 'mantle' else (82, 52, 39)
            return t
        mesh.cut(WRAP, 'grower', kind, drape)

    # A swept, close crop with a lower hairline. Keep the existing eyebrow and eye weights.
    def crop(v, t):
        p = v['p']
        p[:, 0] *= .87
        p[:, 1] = 1.68 + (p[:, 1] - 1.68) * .89
        p[:, 2] = .045 + (p[:, 2] - .045) * .92
        v['c'][:, :3] = np.clip(v['c'][:, :3] * [.50,.31,.23], 0, 255)
        return t
    mesh.cut(19, 'Maren', 'Rin', crop)

    def sculpt(v, t):
        x,y,z = v['p'].T.copy()
        jaw = np.exp(-((y-1.622)/.035)**2)
        cheek = np.exp(-((y-1.664)/.023)**2)
        nose = np.exp(-(x/.017)**2 - ((y-1.654)/.021)**2) * np.clip((z-.125)*40,0,1)
        v['p'][:,0] *= 1 + .105*jaw + .034*cheek
        v['p'][:,2] += .009*nose + .005*jaw
        return t
    mesh.cut(18, 'Adisa', 'Rin', sculpt)
    mesh.head[5] += 1
    end = (mesh.head[5]-1)*32
    mesh.rig = mesh.rig[:end] + struct.pack('<20s3f', b'Rin', .40,.205,.135) + mesh.rig[end:]

    # Inlaid ceramic tracks follow the same skin weights as the surrounding forearm.
    for slot, sign in ((8, 1), (9, -1), (14, 1), (15, -1)):
        def inlay(v, t):
            p = v['p'] * [sign, 1, 1]
            axis = np.array([0.135, -0.129, 0.191])
            rel = p - [0.375, 1.248, 0.021]
            u = rel @ axis / (axis @ axis)
            r = rel - u[:, None] * axis
            width = abs(r @ unit(np.cross(axis, [1, 1, 0])))
            if slot >= 14:
                axis = np.array([.046,-.45,-.015])
                rel = p - [.153,.524,.031]
                u = rel @ axis / (axis @ axis)
                r = rel - u[:, None] * axis
                edge = np.maximum(abs(u - .18) / .16, abs(r[:,0]) / .039)
                edge[r[:,2] < .01] = 2
            else:
                edge = np.maximum(abs(u - 0.49) / 0.39, width / 0.029)
            on = (edge < 1) & ((slot >= 14) | (r[:, 0] + r[:, 1] > 0))
            v['look'][on] = (v['look'][on] & 0xffffff00) | 3
            v['look'][on & (edge < 0.82)] = (v['look'][on & (edge < 0.82)] & 0xffffff00) | 14
            v['p'][on] += 0.003 * unit(r[on]) * [sign, 1, 1]
            return t
        mesh.cut(slot, 'human', 'inlaid', inlay)


def accessories(mesh):
    # Closed rings, in metres in the rig's rest frame. Rings also form elliptical pads.
    def rings(slot, name, bone, rows, color, mat=LEATHER, segments=48):
        angle = np.arange(segments) * (2 * np.pi / segments)
        pts = np.concatenate([np.column_stack((x + rx*np.sin(angle), y + tilt*np.cos(angle), z + rz*np.cos(angle)))
                              for x, y, z, rx, rz, tilt in rows])
        if slot == HARNESS:
            centre = (pts.max(0) + pts.min(0)) * .5
            size = np.maximum(pts.max(0) - centre, 1e-6)
            a = (pts - centre) / size
            pts = centre + size * np.sign(a) * abs(a)**.34
        p = pts.reshape(len(rows), segments, 3)
        n = unit(np.cross(np.roll(p, -1, 1) - np.roll(p, 1, 1), np.gradient(p, axis=0)))
        v = np.zeros(len(pts), VERTEX)
        v['p'], v['n'] = pts, pack(n.reshape(-1, 3))
        v['w'][:, 0], v['b'][:, 0] = 255, bone
        v['look'] = mat | (220 << 8)
        v['c'] = [*color, 125]
        i = np.arange((len(rows)-1) * segments)
        j = i + np.where(i % segments == segments-1, 1-segments, 1)
        mesh.append(slot, name, v, np.column_stack((i,j,i+segments,j,j+segments,i+segments)))

    def pad(slot, name, bone, pos, size, color, mat=LEATHER):
        x,y,z = pos
        rx,ry,rz = size
        rings(slot, name, bone, [(x,y+ry*np.sin(t),z,rx*np.cos(t),rz*np.cos(t),0)
                                 for t in np.linspace(-np.pi/2,np.pi/2,13)], color, mat, 28)

    rings(HAT,'peak',5,[(0,y,0.051,rx,rz,k) for y,rx,rz,k in [
        (1.702,.082,.107,.008),(1.725,.086,.11,.008),(1.762,.106,.133,.018),
        (1.798,.105,.134,.021),(1.817,.088,.116,.017),(1.826,0,0,0)]], NAVY,FABRIC)
    pad(HAT,'peak',5,(0,1.713,.143),(.081,.009,.067),INK)
    rings(HAT,'peak',5,[(0,1.724,.051,.087,.112,.008),(0,1.731,.051,.092,.117,.009)],SILVER)
    pad(HAT,'peak',5,(0,1.769,.186),(.012,.017,.005),SILVER)
    # A deep hood with an open face. Reorient the ring axis from vertical to forward.
    rings(HAT,'storm',5,[(0,z,0,w,h,0) for z,w,h in [
        (-.145,0,0),(-.13,.089,.129),(-.08,.14,.188),(.02,.159,.219),(.12,.147,.207),
        (.175,.127,.189),(.183,.114,.171),(.157,.106,.16),(.12,.098,.153)]],(53,64,63),FABRIC)
    hood = mesh.vertices[-1]
    hood['p'] = hood['p'][:,[0,2,1]] * [1,-1,1] + [0,1.678,0]
    hood['n'] = pack(unpack(hood['n'])[:,[0,2,1]] * [1,-1,1])
    hood['c'][-4*48:,:3] = (214,196,164)
    # Dense, tapered fleece tufts follow the rim rather than a row of spheres.
    rng = np.random.default_rng(800)
    for i in range(136):
        a = i*np.pi/68
        x, y = np.cos(a), np.sin(a)
        r = rng.uniform(.009,.027)
        pad(HAT,'storm',5,((.122+r*.25)*x,1.678+(.18+r*.25)*y,.171+r*.4),
            (.012+r*abs(x),.011+r*abs(y),r), np.array([202,188,167])*rng.uniform(.82,1.1),FABRIC)
    # A scarf stacks offset folds round the neck with an uneven, low front edge.
    for i in range(3):
        y = 1.49 + .031*i
        w = .157 - .012*i
        rings(31,'sirocco',4,[(0,y-.025,.025,w*.8,w*.84,-.028),
                               (0,y-.012,.025,w,w,-.032),
                               (0,y+.016,.025,w*.98,w*.99,-.021),
                               (0,y+.031,.025,w*.85,w*.9,-.016)],
              (135+14*i,78+12*i,44+10*i),FABRIC)
    for sign in (-1,1):
        pad(IMPLANT,'temple',5,(.071*sign,1.671,.093),(.011,.026,.022),INK)
        pad(IMPLANT,'temple',5,(.078*sign,1.672,.096),(.006,.015,.014),GOLD)
        pad(IMPLANT,'temple',5,(.082*sign,1.672,.096),(.004,.008,.008),INK)
    for sign, bone in [(1,7),(-1,11)]:
        pad(GUARDS,'ceramic',bone,(.247*sign,1.439,.024),(.106,.105,.119),INK)
        pad(GUARDS,'ceramic',bone,(.25*sign,1.46,.025),(.111,.103,.119),(206,209,196))
        pad(GUARDS,'ceramic',bone,(.25*sign,1.475,.136),(.041,.014,.006),(168,55,33))
    # Hip pouches hang from the pelvis, independent of the trouser cut.
    for sign in (-1,1):
        x = sign*.167
        pad(HARNESS,'field',0,(x,.946,.125),(.068,.095,.044),(74,54,37))
        pad(HARNESS,'field',0,(x,.978,.141),(.069,.052,.04),(112,86,57))
        pad(HARNESS,'field',0,(x,.954,.18),(.009,.009,.005),GOLD)


    # Cut a diagonal leather strap over the work jacket. Use the same weights at each
    # row as the underlying coat, so a torso twist carries the band with it.
    start, count, *_ = next(part for part in mesh.parts if part[2] == TOP and part[5].rstrip(bytes(1)) == b'work')
    cloth = mesh.vertices[0][np.unique(mesh.indices[0][start:start+count])]
    samples = cloth[cloth['p'][:, 2] > .035]
    points = samples['p']
    steps = 52
    band = np.zeros(steps*6, VERTEX)
    tris = []
    for j in range(steps):
        t = j/(steps-1)
        x, y = -.143+.285*t, 1.036+.448*t
        for k, off in enumerate((-.031,-.027,-.023,.023,.027,.031)):
            u, h = x+off, y-off*.64
            d = (points[:,0]-u)**2 + (points[:,1]-h)**2
            close = np.argpartition(d, 18)[:18]
            row = band[6*j+k]
            band[6*j+k] = samples[close[0]]
            row['p'] = (u,h,np.max(points[close,2])+.012)
            row['look'] = LEATHER | (206 << 8)
            row['c'] = [*(GOLD if j in (20,21,26) else (133,103,63) if k in (1,4) else (70,54,38)),128]
            if j and k:
                a = 6*j+k
                tris.extend([a-7,a-6,a,a-7,a,a-1])
    mesh.append(HARNESS,'field',band,np.array(tris))


def finish(source, output):
    mesh = Mesh(source)
    clothes(mesh)
    accessories(mesh)
    mesh.save(output)


if __name__ == '__main__':
    import sys
    finish(Path(sys.argv[1]), Path(sys.argv[2]))
