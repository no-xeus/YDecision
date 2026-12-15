"""Non-destructive finishing pass on the shared, revision-one wardrobe."""
import json
import sys
import struct
from pathlib import Path
import numpy as np
from wardrobe import PART, VERTEX, pack, unpack, unit, NAVY, SILVER


def ramp(x, lo, hi):
    u = np.clip((x-lo)/(hi-lo), 0, 1)
    return u*u*(3-2*u)


def sculpt(p, profile, code):
    # Local, soft tissue edits in metres. Leave eyes and the neck attachment fixed.
    x, y, z = p.T
    side = abs(x)
    front = ramp(z, .057, .123)
    jaw, cheek, bridge, chin, lip, smile = profile
    def patch(u, v, w, h):
        return front*np.exp(-((side-u)/w)**2 - ((y-v)/h)**2)
    a = patch(.054, 1.622, .031, .024)
    b = patch(.045, 1.661, .023, .017)
    nose = patch(.010, 1.657, .013, .018)
    mouth = patch(.022, 1.626, .017, .011)
    # Give upper lids a more relaxed aperture. Move the lash line with the lid.
    eye_y = 1.6947 if code == 2 else 1.688 if code == 3 else 1.6924
    lid = patch(.031,eye_y+.005,.017,.007)
    dx = np.tanh(x/.012)*(jaw*a + cheek*b + bridge*nose + lip*mouth)
    dy = -.0016*lid + smile*mouth*np.tanh(x/.014) - chin*patch(0, 1.601, .029, .015)
    dz = .7*cheek*b + chin*patch(.005, 1.604, .022, .017) - bridge*nose
    return p + np.column_stack((dx, dy, dz))


def face(v, name):
    # ID also selects the matching brow, eye centre and age detail in suit.frag.
    profiles = {
        'Adisa': (1, (-.002, .003, .001, -.001, .001, .0008)),
        'Maren': (2, (-.002, .001, -.001, .001, .001, -.001)),
        'Teodor': (3, (.004, -.001, .002, .002, -.001, .0006)),
        'Rin': (4, (-.004, .0005, -.002, .002, -.002, .0014)),
    }
    if name not in profiles:
        return
    code, profile = profiles[name]
    v['look'] |= np.uint32(code << 20)
    p = v['p'].astype(float)
    q = sculpt(p, profile, code)
    # Transform existing smooth normals with the local deformation gradient.
    u, w, h = [(sculpt(p+d, profile, code)-q)/.00001 for d in np.eye(3)*.00001]
    normal = unpack(v['n'])
    v['n'] = pack(unit(np.cross(w,h)*normal[:,0:1] + np.cross(h,u)*normal[:,1:2] +
                       np.cross(u,w)*normal[:,2:3]))
    v['p'] = q


def flare_cuff(v, slot, skeleton):
    # A cut knee ends over a joint housing. Flare the hem around the thigh
    # axis, keeping the turned edge and the stripe together.
    suffix = '_l' if slot == 24 else '_r'
    start = np.array(skeleton['thigh'+suffix]['at'])
    axis = np.array(skeleton['calf'+suffix]['at']) - start
    delta = v['p'] - start
    along = delta @ axis / (axis @ axis)
    radial = delta - along[:,None]*axis
    strength = ramp(along,.56,.77)
    v['p'] += unit(radial)*(.014*strength[:,None])


def tailor(v, slot, kind):
    p = v['p']
    x,y,z = p.T.copy()
    if slot == 18:
        face(v, kind)
    if slot == 19:
        # Legacy hair includes floating brow tufts from the donor face.
        # Brows are now attached to the skin. Retain the hairline and beard.
        p[:,2] -= .026*ramp(y,1.691,1.698)*(1-ramp(y,1.72,1.732))*ramp(z,.108,.122)*(1-ramp(abs(x),.054,.064))
    if slot == 27 and kind == 'peak':
        # The old peak crossed the brow and cast a solid shadow over the eyes.
        p[:,1] += .022 + .048*(z-.05)
        p[:,0] *= 1.045
        p[:,2] = .05 + (z-.05)*1.055
        gold = v['c'][:,0] == 192
        v['c'][gold,:3] = SILVER
        v['c'][v['c'][:,0] == 24,:3] = NAVY
    if slot == 26 and kind == 'mantle':
        v['c'][v['c'][:,0] == 192,:3] = SILVER
    if slot == 20 and kind == 'work':
        v['look'] |= 2 << 20
        # Tuck the shirt inside the work belt. Narrow the flared collar.
        tuck = 1-ramp(y,1.055,1.14)
        neck = ramp(y,1.46,1.565)*(1-ramp(abs(x),.104,.154))
        p[:,0] *= 1-.17*tuck-.19*neck
        p[:,2] = .018+(z-.018)*(1-.24*tuck-.15*neck)
    if slot == 20 and kind in ('shell','transit','parka'):
        v['look'] |= 3 << 20
    if slot == 20 and kind != 'work':
        hip = 1-ramp(y,.96,1.15)
        p[:,0] *= 1+.06*hip
        p[:,2] = .016+(z-.016)*(1+.09*hip)
    if slot == 27 and kind == 'storm':
        # Break up the original bead-like hood rim into a continuous fleece edge.
        fleece = (v['c'][:,0]>122) & (z>.12)
        angle = np.arctan2((y-1.678)/.18,x/.122)
        rx,ry = .122*np.cos(angle),.18*np.sin(angle)
        p[fleece,0] = (rx+.68*(x-rx))[fleece]
        p[fleece,1] = (1.678+ry+.68*(y-1.678-ry))[fleece]
        p[fleece,2] = (.174+.55*(z-.174))[fleece]
        v['c'][fleece,:3] = (121,112,94)
        v['look'][fleece] |= 4 << 20
    if slot == 29:
        # Keep the strap clear of the pocket flaps, and bags outside the belt.
        p[:,2] += np.where(y < 1.028,.051,.011)
    if slot == 26:
        # Give the draped cloth a wider arc around the elbow and a rolled edge.
        swing = ramp(abs(x),.22,.38)*ramp(y,.74,.98)*(1-ramp(y,1.29,1.45))
        p[:,0] += np.sign(x)*swing*.019
        p[:,2] += np.tanh((z-.018)/.05)*swing*.015
        # Allow room under the drape for hip plates and waist hardware.
        fall = ramp(y,.67,.95)*(1-ramp(y,1.24,1.45))
        p[:,2] += np.tanh((z-.018)/.06)*fall*.036
        p[:,0] *= 1+.055*fall


def neckline():
    # A two-bone knit insert inside the open work collar, including a turned edge.
    # (height, half width, back, front, neck share) in bind coordinates.
    rings = np.array([
        [1.389,.106,-.070,.129,.00], [1.412,.121,-.077,.134,.00],
        [1.450,.128,-.078,.116,.00], [1.484,.117,-.061,.102,.04],
        [1.511,.102,-.052,.101,.20], [1.528,.093,-.046,.102,.34],
        [1.533,.094,-.047,.104,.39], [1.539,.091,-.046,.103,.47],
        [1.546,.089,-.045,.103,.54], [1.551,.089,-.045,.104,.58],
        [1.554,.086,-.043,.101,.60], [1.551,.079,-.036,.094,.60],
        [1.545,.072,-.032,.089,.56]])
    count = 128
    angle = np.arange(count)*2*np.pi/count
    y, width, back, front, weight = rings.T[:,:,None]
    x = width*np.sin(angle)
    z = ((front+back) + (front-back)*np.cos(angle))*.5
    p = np.stack((x,y-.006*np.cos(angle),z),axis=-1)
    n = unit(np.cross(np.roll(p,-1,1)-np.roll(p,1,1),np.gradient(p,axis=0)).reshape(-1,3))
    v = np.zeros(len(rings)*count,VERTEX)
    v['p'],v['n'] = p.reshape(-1,3),pack(n)
    v['look'] = 17 | (197 << 8) | (1 << 20)
    v['c'] = [37,40,41,255]
    v['c'][6*count:7*count] = [66,69,67,255]
    v['c'][9*count:10*count] = [55,57,57,255]
    v['b'][:,:2] = [3,4]
    v['w'][:,1] = np.repeat(np.rint(weight*255),count)
    v['w'][:,0] = 255-v['w'][:,1]
    a = np.arange(len(v)-count,dtype=np.uint32)
    b = a//count*count + (a+1)%count
    return v, np.column_stack((a,b,a+count,b,b+count,a+count)).reshape(-1,3)


def finish(source, output):
    with open(source,'rb') as f:
        head = list(struct.unpack('<8I', f.read(32)))
        magic, count, links, nv, ni, tones, revision, _ = head
        if magic != 0x59444F43 or revision != 1:
            raise ValueError('Expected the complete revision-one body.mesh')
        parts = [PART.unpack(f.read(PART.size)) for _ in range(count)]
        rig = f.read(tones*32 + 22*28 + 24 + links*32)
        verts = np.fromfile(f, VERTEX, nv)
        indices = np.fromfile(f, '<u4', ni)
        if len(indices) != ni or f.read(1):
            raise ValueError('Incomplete mesh')
    groups = {}
    for start,n,s,mask,bit,label in parts:
        groups.setdefault((s,label.rstrip(b'\0').decode()),[]).append(indices[start:start+n])
    skeleton = json.loads(Path(__file__).with_name('skeleton.json').read_text())
    for (s,k), chunks in groups.items():
        if s not in (18,19,20,26,27,29) and not (s in (24,25) and k == "work cut"):
            continue
        ids = np.unique(np.concatenate(chunks))
        v = verts[ids]
        if s in (24,25):
            flare_cuff(v, s, skeleton)
        else:
            tailor(v,s,k)
        verts[ids] = v

    # Split the waistband so long coats hide the belt, but an open waist still
    # shows the complete trousers. Preserve slot, kind, material and all rig data.
    collar, collar_faces = neckline()
    verts = np.concatenate((verts, collar))
    head[3] += len(collar)
    head[4] += collar_faces.size
    records, chunks = [], []
    offset = 0
    for start,n,s,mask,bit,label in parts:
        tris = indices[start:start+n].reshape(-1,3)
        if s == 20 and label.rstrip(b'\0') == b'work':
            tris = np.concatenate((tris, collar_faces+nv))
        cuts = [(mask,tris)]
        if s == 23:
            covered = verts['p'][tris,1].min(1) > .977
            cuts = [(mask,tris[~covered]),(mask | (1 << 3),tris[covered])]
        if s == 26 and label.rstrip(b'\0') == b'grower':
            # Cover the transition between the organic neck and mechanical chest.
            # Existing tops supply their own collars and must not draw this twice.
            cuts.append(((1 << 2) | (1 << 3), collar_faces+nv))
            head[4] += collar_faces.size
        for hidden, tri in cuts:
            if tri.size:
                records.append(PART.pack(offset,tri.size,s,hidden,bit,label))
                chunks.append(tri)
                offset += tri.size
    assert offset == head[4] and np.isfinite(verts['p']).all()
    head[1] = len(records)
    tmp = output.with_suffix('.tmp')
    with tmp.open('wb') as f:
        f.write(struct.pack('<8I',*head))
        f.write(b''.join(records))
        f.write(rig)
        verts.tofile(f)
        np.concatenate(chunks).tofile(f)
    tmp.replace(output)


if __name__ == '__main__':
    source, output = map(Path, sys.argv[1:])
    if source.resolve() == output.resolve():
        raise ValueError('Use a separate output mesh')
    finish(source, output)
