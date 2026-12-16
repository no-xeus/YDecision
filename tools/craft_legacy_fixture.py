import json, sys
import numpy as np
com = np.array([0, 0.32, 0.60]); M = 24000.0; I = np.array([255e3, 320e3, 105e3])
comps = []
def add(id, type, at, m, size):
    comps.append(dict(id=id, type=type, at=[round(float(v), 4) for v in at], m=m, size=np.array(size)))
T = dict(main=(900, [0.9, 0.9, 1.6]), brake=(400, [0.5, 0.5, 0.8]), lift=(350, [0.2, 0.3, 0.2]), down=(150, [0.4, 0.3, 0.4]), side=(150, [0.4, 0.4, 0.4]))
for s, n in ((-1, 'port'), (1, 'starboard')):
    add(f'main_{n}', 'legacy_main_thruster', [3.1*s, com[1], 5.8], *T['main'])
    add(f'brake_{n}', 'legacy_brake_thruster', [2.6*s, com[1], -2.95], *T['brake'])
    for z, zn in ((-1, 'fore'), (1, 'aft')):
        add(f'lift_{zn}_{n}', 'legacy_lift_thruster', [2.0*s, -0.45, com[2]+4.3*z], *T['lift'])
        add(f'down_{zn}_{n}', 'legacy_down_thruster', [2.0*s, 2.75, com[2]+4.3*z], *T['down'])
        add(f'side_{zn}_{n}', 'legacy_side_thruster', [(2.4 if z < 0 else 3.95)*s, com[1], com[2]+4.3*z], *T['side'])
for i, (x, z) in enumerate(((-1.8, -3.9), (1.8, -3.9), (-1.8, 3.9), (1.8, 3.9))):
    add(['leg_fore_port', 'leg_fore_starboard', 'leg_aft_port', 'leg_aft_starboard'][i], 'legacy_leg', [x, -0.1-0.6, z], 250, [0.2, 1.2, 0.2])
add('helm_seat', 'legacy_helm_seat', [0, 0, -3.3], 40, [0.6, 1.2, 0.7])
Mc = sum(c['m'] for c in comps); Ms = M - Mc
mid = lambda c: np.array(c['at']) + [0, c['size'][1]/2, 0]
cs = (M*com - sum(c['m']*mid(c) for c in comps))/Ms
def own(m, a): return m/12*np.array([a[1]**2+a[2]**2, a[0]**2+a[2]**2, a[0]**2+a[1]**2])
def par(m, p): r = p-com; return m*np.array([r[1]**2+r[2]**2, r[0]**2+r[2]**2, r[0]**2+r[1]**2])
Ic = sum(own(c['m'], c['size']) + par(c['m'], mid(c)) for c in comps) + par(Ms, cs)
R = (I - Ic)*12/Ms  # = [b2+c2, a2+c2, a2+b2]
A = np.array([[0,1,1],[1,0,1],[1,1,0]]); sq = np.linalg.solve(A, R); dims = np.sqrt(sq)
box = dict(min=[round(float(v),4) for v in cs-dims/2], max=[round(float(v),4) for v in cs+dims/2])
print(Ms, cs, dims, file=sys.stderr)
types = []
def thr(id, f, ve, m, size, push):
    types.append(dict(id=id, family='thruster', name=f'legacy {id.split("_")[1]} thruster', mass_kg=m, size=size, capabilities=dict(thrust_n=f, exhaust_velocity_m_s=ve),
        power_w=2000, needs=[], ports=[dict(id='propellant', network='propellant', dir='in'), dict(id='power', network='power', dir='in'), dict(id='data', network='data', dir='in')],
        service=dict(access='panel', replace_s=3600)))
for k, f in (('main', 260e3), ('brake', 110e3), ('lift', 100e3), ('down', 40e3), ('side', 45e3)):
    thr(f'legacy_{k}_thruster', f, 3000, T[k][0], T[k][1], None)
types.append(dict(id='legacy_leg', family='landing_gear', mass_kg=250, size=[0.2, 1.2, 0.2], capabilities=dict(load_n=120e3, travel_m=0.5, spring_n_m=290e3, damping_n_s_m=52e3), service=dict(access='exposed')))
types.append(dict(id='legacy_helm_seat', family='seat', mass_kg=40, size=[0.6, 1.2, 0.7], capabilities=dict(helm=True, occupants=1)))
ship = {"format": "ydship/1", "id": "legacy_utility", "name": "Embedded utility craft (legacy fixture)", "preset": "test",
 "provenance": "Describes src/ship.h and src/ship.cpp thrusters(); not a migration. Thruster masses, exhaust velocity and the structure box are test values solved so mass, centre of mass and inertia match ship::MASS and ship::INERTIA.",
 "role": "utility", "environment": "both", "dimensions": {"length": 12.2, "width": 8.0, "height": 4.1}, "size_class": "small",
 "crew": {"min": 1, "max": 1, "passengers": 4},
 "declared": {"mass_kg": M, "inertia": I.tolist(), "com": com.tolist(), "tolerance": 0.01},
 "types": types,
 "structure": [{"id": "hull_shell", "box": box, "mass_kg": round(Ms, 3)}],
 "decks": [{"id": "main", "floor_y": 0, "height": 2.4}],
 "compartments": [
   {"id": "cockpit", "kind": "cockpit", "deck": "main", "volumes": [{"min": [-2, 0, -5], "max": [2, 2.4, -2.4]}]},
   {"id": "hold", "kind": "cargo", "deck": "main", "volumes": [{"min": [-2, 0, -2.4], "max": [2, 2.4, 5]}]}],
 "openings": [
   {"id": "cabin_door", "kind": "door", "between": ["cockpit", "hold"], "at": [0, 1.0, -2.4], "size": {"width": 1.25, "height": 2.0}, "seals": False, "normally": "open"},
   {"id": "ramp", "kind": "ramp", "between": ["hold", "exterior"], "at": [0, 1.2, 5.0], "size": {"width": 3.2, "height": 2.4}, "seals": True, "joint": "ramp_hinge"}],
 "joints": [{"id": "ramp_hinge", "kind": "hinge", "at": [0, 0, 5.0], "axis": [1, 0, 0], "limits": [-37.24, 90], "rest": 90}],
 "components": [dict(id=c['id'], type=c['type'], at=c['at'], **({'compartment': 'cockpit'} if c['id']=='helm_seat' else {})) for c in comps]}
import os; sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import craft_format  # the compact layout of every SDK fixture
open(sys.argv[1], 'w').write(craft_format.render(craft_format.parse(json.dumps(ship)), 0, 150) + '\n')
