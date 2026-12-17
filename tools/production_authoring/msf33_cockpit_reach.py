"""Benchmark C, step 1: every MSF-33 cockpit control against the shared player body, seated at the design eye.

    python3 -B tools/production_authoring/msf33_cockpit_reach.py

Targets come from the study's own definitions, not from estimates: control touch points from the built ship
(build/assets/craft/msf33_study/msf33_study.ship.json, `controls[].at`), inceptor grips from tools/msf33/cockpit.py
(stick grip at rest and at the ends of its pitch and roll travel, throttle grip at idle and full, gear handle knob,
canopy lever grip) and pedal treads. The body is models/body.mesh posed as src/figure.cpp poses a seated pilot, eye at
cockpit.EYE, and the same pose moved until it rests on the study's seat cushions (ydb.figure.onto_seat): the design eye
puts the pelvis inside the seat back, so both placements are reported. Hands reach to a grip point 0.07 m beyond the
wrist; feet to the ball of the foot; head room is measured under the closed canopy. numpy only: no Blender.
Writes asset/workspaces/msf33_cockpit/references/reach.json (the numbers) and prints the misses.
"""
import importlib.util, json, math, os, sys
import numpy as np
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'asset')); sys.path.insert(0, os.path.join(REPO, 'tools'))
from yda import workspace as W          # noqa: E402
from msf33 import cockpit as C          # noqa: E402
from yda import export                  # noqa: E402
_spec = importlib.util.spec_from_file_location('ydb_figure', os.path.join(REPO, 'asset', 'blender', 'ydb', 'figure.py'))
F = importlib.util.module_from_spec(_spec); _spec.loader.exec_module(F)
STUDY = os.path.join(REPO, 'build', 'assets', 'craft', 'msf33_study')
# The seat's surfaces, from tools/msf33/cockpit.py seat(): pan cushion top and extent, back cushion face off the back plane
PAN_TOP = 0.045 + 0.075 / 2; PAN_Z = (-4.19 - 0.21, -4.19 + 0.21); BACK_FACE = 0.04 + 0.075 / 2

WS = 'msf33_cockpit'


def rot_x(p, pivot, deg):
    a = math.radians(deg); y, z = p[1] - pivot[1], p[2] - pivot[2]
    return [p[0], pivot[1] + y * math.cos(a) - z * math.sin(a), pivot[2] + y * math.sin(a) + z * math.cos(a)]


def rot_z(p, pivot, deg):
    a = math.radians(deg); x, y = p[0] - pivot[0], p[1] - pivot[1]
    return [pivot[0] + x * math.cos(a) - y * math.sin(a), pivot[1] + x * math.sin(a) + y * math.cos(a), p[2]]


def targets():
    with open(os.path.join(REPO, 'build', 'assets', 'craft', 'msf33_study', 'msf33_study.ship.json')) as f: ship = json.load(f)
    hands = {c['id']: c['at'] for c in ship['controls']}
    px, py, pz = C.STICK['pivot']; L = C.STICK['length']
    grip = [px, py + L - 0.065, pz + 0.065]
    hands['stick'] = grip
    # rot_x as cockpit.tilt: +deg turns +y aft (+z). Pull back (grip aft) and push forward, the study's +-12 deg; roll either side
    hands['stick_full_aft'] = rot_x(grip, C.STICK['pivot'], 12); hands['stick_full_forward'] = rot_x(grip, C.STICK['pivot'], -12)
    hands['stick_full_left'] = rot_z(grip, C.STICK['pivot'], 12); hands['stick_full_right'] = rot_z(grip, C.STICK['pivot'], -12)
    tx, ty, tz = C.THROTTLE['pivot']; TL = C.THROTTLE['length']
    tg = [tx + 0.01, ty + TL + 0.02, tz]
    hands['throttle_idle'] = rot_x(tg, C.THROTTLE['pivot'], C.THROTTLE_IDLE)      # idle, the rest: aft of upright
    hands['throttle_full'] = rot_x(tg, C.THROTTLE['pivot'], -C.THROTTLE_IDLE)     # full thrust: as far forward
    p = C.panel_plate(); hands['gear_handle'] = list(p.at(C.GEAR_HANDLE['u'], C.GEAR_HANDLE['v'] + 0.02, 0.085))
    cx, cy, cz = C.CANOPY_LEVER['pivot']; hands['canopy_lever'] = [cx - 0.012, cy + 0.032, cz - 0.18]
    feet = {}
    for side, s in (('port', -1), ('starboard', 1)):
        x, y, z = s * C.PEDAL['x'], C.PEDAL['pivot_y'], C.PEDAL['pivot_z']
        feet['pedal_' + side] = [x, y - 0.194, z + 0.172]
    return {k: [round(float(v), 4) for v in xyz] for k, xyz in hands.items()}, feet


def canopy_triangles():
    with open(os.path.join(STUDY, 'msf33_study.ship.json')) as f: at = {a['id']: a.get('at', [0, 0, 0]) for a in json.load(f)['assets']}
    T = []
    for i in ('msf33_canopy_glass', 'msf33_windscreen_glass', 'msf33_canopy'):
        g = export.read(os.path.join(STUDY, i + '.yda'))['lods'][0]
        P = np.asarray(g['P'], float) + at[i]; T.append(P[np.asarray(g['I']).reshape(-1, 3)])
    return np.concatenate(T)


def placement(posed, hands, feet, glass, shift=None):
    m = F.measure(posed)
    h, f = F.reach(posed, list(hands.values())), F.reach_foot(posed, list(feet.values()))
    gap, _ = F.clearance(posed, glass, above=0.8)
    t = np.radians(C.RECLINE); O = np.asarray(C.SEAT_BACK, float)
    up = np.array([0, np.cos(t), np.sin(t)]); n = np.array([0, np.sin(t), -np.cos(t)]); P = posed['P']
    sel = ((P - O) @ up > 0) & ((P - O) @ up < 0.6) & (np.abs(P[:, 0]) < 0.21)
    return dict(eye=m['eye'], shift=None if shift is None else np.round(shift, 4).tolist(),
                into_seat_back=round(float(max(0.0, BACK_FACE - ((P[sel] - O) @ n).min())), 4), head_room=round(float(gap), 4),
                shoulders={k: m['joints'][k] for k in ('upperarm_l', 'upperarm_r')}, hips={k: m['joints'][k] for k in ('thigh_l', 'thigh_r')},
                hands={k: dict(v, at=hands[k]) for k, v in zip(hands, h)}, feet={k: dict(v, at=feet[k]) for k, v in zip(feet, f)},
                reachable='%d of %d' % (sum(v['reachable'] for v in h), len(h)))


def main():
    try: W.load(WS)
    except ValueError:
        ws = W.create(WS, 'interior', 'MSF-33 cockpit section: tub, seat, inceptors, panel, consoles, seated pilot')
        os.remove(os.path.join(ws['_dir'], 'scripts', '010_start.py')); ws['source']['scripts'] = []; W.save(ws)
    hands, feet = targets(); glass = canopy_triangles()
    body = F.Body()
    at_eye = F.seated(body, C.EYE)
    on_seat, d = F.onto_seat(at_eye, C.SEAT_BACK, C.RECLINE, BACK_FACE, PAN_TOP, PAN_Z)
    m = F.measure(at_eye)
    rep = dict(schema='ydreach/1',
               body=dict(source='models/body.mesh, seated pose of src/figure.cpp (ydb.figure)', arm_upper=round(m['arm_upper'], 4),
                         arm_lower=round(m['arm_lower'], 4), reach_limit=round(m['reach_limit'], 4), grip_beyond_wrist=0.07),
               study_estimate=dict(eye=list(C.EYE), shoulder=list(C.SHOULDER), limits='0.60-0.87 m shoulder to grip (MSF33Study.md, estimate)'),
               seat=dict(back_origin=list(C.SEAT_BACK), recline=C.RECLINE, back_face=BACK_FACE, pan_top=PAN_TOP, pan_z=list(PAN_Z)),
               placements=dict(design_eye=placement(at_eye, hands, feet, glass), on_seat=placement(on_seat, hands, feet, glass, d)))
    ws = W.load(WS)
    p = os.path.join(ws['_dir'], 'references', 'reach.json')
    with open(p, 'w') as f: json.dump(rep, f, indent=1); f.write('\n')
    print('arm %.3f + %.3f m (straight-arm limit %.3f, grip %.2f beyond the wrist)' % (m['arm_upper'], m['arm_lower'], m['reach_limit'], 0.07))
    for name, pl in rep['placements'].items():
        print('\n%s: eye %s, %.3f m into the seat back, head room %.3f, hands %s' % (name, pl['eye'], pl['into_seat_back'], pl['head_room'], pl['reachable']))
        for k in ('stick', 'stick_full_aft', 'stick_full_forward', 'throttle_idle', 'throttle_full', 'gear_handle', 'canopy_lever', 'master_warning', 'battery'):
            v = pl['hands'][k]; print('  %-20s %+.3f m' % (k, v['margin']))
        for k, v in pl['feet'].items(): print('  %-20s %+.3f m' % (k, v['margin']))
    print('->', p)


if __name__ == '__main__':
    main()
