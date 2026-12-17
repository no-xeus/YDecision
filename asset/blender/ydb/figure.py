"""The shared player body for scale, clearance and reach checks: models/body.mesh with models/skeleton.json, posed the way
src/figure.cpp poses it, not an estimated shoulder point or a bounding box.

  Body(kinds=None) -> the rest mesh of the chosen parts (default: the human body, work clothes, boots), skin weights
  pose(body, turns) -> posed vertices and joints. turns: {bone: (x, y, z) degrees about the standing body's axes},
      composed as Figure::posed does (glm::quat of the Euler angles, z.y.x, applied over the bone's rest rotation and
      carried down the parent chain). SIT and STAND are Figure's own sit_ and rest.
  seated(body, eye_ship) -> posed figure moved so its eye lies on eye_ship (the seat fixes the eye, as in Figure:
      the eye is EYE_AHEAD 0.13 m ahead of and EYE_ABOVE 0.13 m above the neck), facing ship -z
  standing(body, feet_ship, facing=(0, 0, -1))
  add_to_scene(posed, name='yd_figure', collection=None) -> Blender object (ship -> Blender axes)
  measure(posed) -> eye, head top, shoulders, elbows, wrists, hips, knees, ankles and balls in ship metres,
      arm lengths from the skeleton, and reach_limit (Figure::reach clamps the wrist to 0.995 of the arm length)
  reach(posed, targets, grip=0.07) -> for each ship point: distance from the nearer shoulder to the wrist position it
      needs (grip metres short of the target along the line), and whether that is within reach_limit

Model space of the body file: metres, y up, facing +z, the left side at +x. Ship space: x right, y up, -z forward, so
the seated body is turned half round y. Other body proportions: Look's stature lengthens the spine (Figure adds it
between pelvis and neck); `stature` here does the same for standing checks.
"""
import json, math, os, struct
import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
MODELS = os.path.normpath(os.path.join(HERE, '..', '..', '..', 'models'))
VERTEX = np.dtype([('p', '<3f'), ('n', '<u4'), ('look', '<u4'), ('b', '4u1'), ('w', '4u1'), ('c', '4u1')])
PART = struct.Struct('<4Ii20s')
BONES = ['pelvis', 'spine_01', 'spine_02', 'spine_03', 'neck_01', 'head', 'clavicle_l', 'upperarm_l', 'lowerarm_l', 'hand_l', 'clavicle_r',
         'upperarm_r', 'lowerarm_r', 'hand_r', 'thigh_l', 'calf_l', 'foot_l', 'ball_l', 'thigh_r', 'calf_r', 'foot_r', 'ball_r']
PARENT = [-1, 0, 1, 2, 3, 4, 3, 6, 7, 8, 3, 10, 11, 12, 0, 14, 15, 16, 0, 18, 19, 20]
SLOTS = ['Helmet', 'Neck', 'Torso', 'Waist', 'Pelvis', 'Pack', 'UpperArmL', 'UpperArmR', 'ForearmL', 'ForearmR', 'HandL', 'HandR', 'ThighL', 'ThighR',
         'ShinL', 'ShinR', 'FootL', 'FootR', 'Head', 'Hair', 'Top', 'SleeveL', 'SleeveR', 'Trousers', 'LegL', 'LegR', 'Wrap']
DEFAULT_KINDS = dict({s: 'human' for s in SLOTS[2:16] if s != 'Pack'}, FootL='boot', FootR='boot', Head=None, Top='work',
                     SleeveL='work', SleeveR='work', Trousers='work', LegL='work', LegR='work')
# src/figure.cpp, Figure::Figure: sit_ (degrees about the standing body's axes).
SIT = {'pelvis': (-8, 0, 0), 'spine_01': (3, 0, 0), 'thigh_l': (-76, 0, -3), 'calf_l': (72, 0, 0), 'foot_l': (10, 0, 0),
       'thigh_r': (-76, 0, 3), 'calf_r': (72, 0, 0), 'foot_r': (10, 0, 0), 'upperarm_l': (10, 0, -20), 'lowerarm_l': (-20, 0, 0),
       'upperarm_r': (10, 0, 20), 'lowerarm_r': (-20, 0, 0)}
STAND = {}
EYE_AHEAD = EYE_ABOVE = 0.13


def _quat_euler(d):
    """glm::quat(vec3 radians): q = qz * qy * qx -> 3x3 matrix."""
    x, y, z = (math.radians(a) for a in d)
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    Rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]]); Ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    Rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return Rz @ Ry @ Rx


class Body:
    def __init__(self, kinds=None, path=None):
        path = path or os.path.join(MODELS, 'body.mesh')
        with open(os.path.join(MODELS, 'skeleton.json')) as f: sk = json.load(f)
        self.rest = np.array([sk[b]['at'] for b in BONES], float)
        want = dict(DEFAULT_KINDS); want.update(kinds or {})
        with open(path, 'rb') as f:
            head = struct.unpack('<8I', f.read(32))
            magic, count, links, nv, ni, tones, rev, _ = head
            if magic != 0x59444F43: raise ValueError('%s is not a body.mesh' % path)
            parts = [PART.unpack(f.read(PART.size)) for _ in range(count)]
            f.read(tones * 32 + 22 * 28 + 24 + links * 32)
            V = np.fromfile(f, VERTEX, nv); I = np.fromfile(f, '<u4', ni)
        chosen, first_head = [], None
        for start, n, slot, mask, bit, label in parts:
            lab = label.rstrip(b'\0').decode()
            if slot >= len(SLOTS) or SLOTS[slot] not in want: continue
            k = want[SLOTS[slot]]
            if SLOTS[slot] == 'Head' and k is None:
                first_head = first_head or lab; k = first_head
            if lab == k: chosen.append((slot, I[start:start + n]))
        self.kinds = {SLOTS[s]: want[SLOTS[s]] or first_head for s, _ in chosen}
        idx = np.unique(np.concatenate([t for _, t in chosen]))
        remap = np.full(nv, -1, np.int64); remap[idx] = np.arange(len(idx))
        self.T = remap[np.concatenate([t for _, t in chosen])].reshape(-1, 3)
        v = V[idx]
        self.P = v['p'].astype(float)
        b = v['b'].astype(np.int64); w = v['w'].astype(float) / 255.0
        # Face and finger links (indices past the 22 moving bones) follow the nearest of head and hands.
        far = b >= len(BONES)
        if far.any():
            anchors = np.array([5, 9, 13])
            d = np.linalg.norm(self.P[:, None] - self.rest[anchors][None], axis=2)
            near = anchors[d.argmin(1)]
            b = np.where(far, near[:, None], b)
        self.B, self.W = b, w / np.maximum(w.sum(1, keepdims=True), 1e-9)
        self.slot_of_vertex = None


def pose(body, turns, stature=0.0):
    D = [None] * len(BONES); J = np.zeros_like(body.rest)
    for i, name in enumerate(BONES):
        q = _quat_euler(turns.get(name, (0, 0, 0)))
        p = PARENT[i]
        if p < 0:
            D[i] = q; J[i] = body.rest[i]
        else:
            D[i] = D[p] @ q
            J[i] = J[p] + D[p] @ (body.rest[i] - body.rest[p])
    if stature:
        up = J[4] - J[0]; up /= np.linalg.norm(up)
        for i in range(1, 14): J[i] = J[i] + up * stature * min(i / 4.0, 1.0)
    P = np.zeros_like(body.P)
    for k in range(4):
        bi = body.B[:, k]
        R = np.stack(D)[bi]
        loc = body.P - body.rest[bi]
        P += body.W[:, k:k + 1] * (np.einsum('nij,nj->ni', R, loc) + J[bi])
    return dict(P=P, J=J, T=body.T, space='body')


def _to_ship(posed, offset, turn_half=True):
    P, J = posed['P'].copy(), posed['J'].copy()
    if turn_half: P[:, [0, 2]] *= -1; J[:, [0, 2]] *= -1
    return dict(P=P + offset, J=J + offset, T=posed['T'], space='ship')


def eye_of(posed_body_space):
    J = posed_body_space['J']
    return J[4] + np.array([0, EYE_ABOVE, EYE_AHEAD])


def seated(body, eye_ship, turns=None):
    p = pose(body, turns or SIT)
    e = eye_of(p) * np.array([-1, 1, -1])
    return dict(_to_ship(p, np.asarray(eye_ship, float) - e), pose='seated')


def standing(body, feet_ship=(0, 0, 0), stature=0.0):
    p = pose(body, STAND, stature)
    floor = p['P'][:, 1].min()
    return dict(_to_ship(p, np.asarray(feet_ship, float) - np.array([0, floor, 0])), pose='standing')


def measure(posed):
    J, P = posed['J'], posed['P']
    j = {n: J[i].round(4).tolist() for i, n in enumerate(BONES)}
    a = float(np.linalg.norm(J[8] - J[7])); b = float(np.linalg.norm(J[9] - J[8]))
    neck = J[4]
    fwd = np.array([0, 0, -1.0]) if posed['space'] == 'ship' else np.array([0, 0, 1.0])
    eye = neck + np.array([0, EYE_ABOVE, 0]) + fwd * EYE_AHEAD
    return dict(eye=eye.round(4).tolist(), head_top=float(P[:, 1].max()), lowest=float(P[:, 1].min()),
                width=float(np.ptp(P[:, 0])), depth=float(np.ptp(P[:, 2])), joints=j,
                arm_upper=a, arm_lower=b, reach_limit=(a + b) * 0.995, units='m', axes='ship' if posed['space'] == 'ship' else 'body')


def reach(posed, targets, grip=0.07):
    m = measure(posed)
    J = posed['J']
    out = []
    for t in np.asarray(targets, float).reshape(-1, 3):
        best = None
        for side, s in (('left', 7), ('right', 11)):
            d = float(np.linalg.norm(t - J[s]))
            need = max(d - grip, 0.0)
            if best is None or need < best['wrist_distance']:
                best = dict(side=side, shoulder=J[s].round(4).tolist(), distance=round(d, 4), wrist_distance=round(need, 4))
        best['reachable'] = best['wrist_distance'] <= m['reach_limit']
        best['margin'] = round(m['reach_limit'] - best['wrist_distance'], 4)
        out.append(best)
    return out


def onto_seat(posed, back_origin, recline_deg, back_face, pan_top, pan_z, half_width=0.21, back_height=0.60):
    """The posed body moved (translation only; the pose is the engine's) until it rests on a seat: its back just touching
    the back cushion's face (a plane through `back_origin`, reclined `recline_deg` aft, `back_face` metres in front of it)
    and its buttocks just on the pan top (`pan_top` y over z range `pan_z`). Ship space. -> (posed, shift)"""
    t = np.radians(recline_deg)
    O = np.asarray(back_origin, float); up = np.array([0, np.cos(t), np.sin(t)]); n = np.array([0, np.sin(t), -np.cos(t)])
    P = posed['P']; d = np.zeros(3)
    for _ in range(6):
        Q = P + d; h = (Q - O) @ up
        m = (h > 0) & (h < back_height) & (np.abs(Q[:, 0]) < half_width)
        d = d + n * (back_face - ((Q[m] - O) @ n).min())
        Q = P + d; sel = (Q[:, 2] > pan_z[0]) & (Q[:, 2] < pan_z[1]) & (np.abs(Q[:, 0]) < half_width + 0.01)
        d = d + np.array([0, pan_top - Q[sel, 1].min(), 0])
    return dict(posed, P=P + d, J=posed['J'] + d), d


def clearance(posed, triangles, above=0.0, cell=0.01):
    """Vertical room over the body: the lowest of `triangles` (n,3,3 ship) above each body vertex higher than `above`,
    on an xz grid of `cell`. -> (smallest gap in metres, the vertex) or (None, None) when nothing is overhead"""
    T = np.asarray(triangles, float)
    lo = {}
    for tri in T:
        a, b, c = tri
        k = max(2, int(np.ceil(max(np.linalg.norm(b - a), np.linalg.norm(c - a)) / (cell * 0.5))))
        for i in range(k + 1):
            for j in range(k + 1 - i):
                q = a + (b - a) * (i / k) + (c - a) * (j / k)
                key = (int(np.floor(q[0] / cell)), int(np.floor(q[2] / cell)))
                if q[1] < lo.get(key, np.inf): lo[key] = q[1]
    best, at = None, None
    for v in posed['P'][posed['P'][:, 1] > above]:
        y = lo.get((int(np.floor(v[0] / cell)), int(np.floor(v[2] / cell))))
        if y is not None and y > v[1] - 0.05 and (best is None or y - v[1] < best): best, at = y - v[1], v
    return best, at


def reach_foot(posed, targets):
    """Each target (a pedal face, ship metres) against the nearer leg: hip (thigh joint) to ball of foot, with the leg's
    own lengths (thigh, calf, foot to ball) at 0.995 straight. -> [{side, hip, distance, limit, reachable, margin}]"""
    J = posed['J']
    out = []
    for t in np.asarray(targets, float).reshape(-1, 3):
        best = None
        for side, (h, k, a, b) in (('left', (14, 15, 16, 17)), ('right', (18, 19, 20, 21))):
            limit = 0.995 * float(np.linalg.norm(J[k] - J[h]) + np.linalg.norm(J[a] - J[k]) + np.linalg.norm(J[b] - J[a]))
            d = float(np.linalg.norm(t - J[h]))
            if best is None or d - limit < best['distance'] - best['limit']:
                best = dict(side=side, hip=J[h].round(4).tolist(), distance=round(d, 4), limit=round(limit, 4))
        best['reachable'] = best['distance'] <= best['limit']
        best['margin'] = round(best['limit'] - best['distance'], 4)
        out.append(best)
    return out


def add_to_scene(posed, name='yd_figure', collection=None):
    import bpy
    from .axes import to_blender
    P = posed['P'] if posed['space'] == 'ship' else posed['P']
    Bv = np.column_stack([P[:, 0], -P[:, 2], P[:, 1]]) if posed['space'] == 'ship' else np.column_stack([P[:, 0], P[:, 2], P[:, 1]])
    me = bpy.data.meshes.new(name)
    me.vertices.add(len(Bv)); me.vertices.foreach_set('co', Bv.astype(np.float32).ravel())
    T = posed['T']
    me.loops.add(T.size); me.loops.foreach_set('vertex_index', T.astype(np.int32).ravel())
    me.polygons.add(len(T)); me.polygons.foreach_set('loop_start', (np.arange(len(T)) * 3).astype(np.int32)); me.polygons.foreach_set('loop_total', np.full(len(T), 3, np.int32))
    me.update(calc_edges=True); me.validate(clean_customdata=False)
    me.polygons.foreach_set('use_smooth', np.ones(len(T), bool))
    ob = bpy.data.objects.new(name, me)
    (collection or bpy.context.scene.collection).objects.link(ob)
    ob['yd_figure'] = json.dumps(dict(pose=posed.get('pose'), source='models/body.mesh + models/skeleton.json'))
    return ob
