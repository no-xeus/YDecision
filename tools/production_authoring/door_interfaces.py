"""Benchmark D: the industrial door core in two domains, measured against their interfaces and the player.

    python3 -B tools/production_authoring/door_interfaces.py [--engine]

Needs `asset/yd-asset workspace build industrial_door` first. Measures, from the compiled .yda files (what the engine
loads), not from the scripts:
  * mounting: the portal's sockets against the wall module's (asset/recipes/wall_module.json) and the bulkhead's against
    the hull section's (asset/recipes/components/hull_section.json): same height and depth, the 0.5 m grid, and the
    assembler attaching them socket to socket (`yd-asset assemble`, wall line and hull), which fails on a mismatch;
  * passage: the player capsule (src/sim.h TALL 1.8, WIDE 0.3 radius; src/sim.cpp steps 0.35 m) through each host's
    collision proxies with the leaf's own collision hull shut and open 90 degrees about its hinge, in the front view at
    5 mm: the step over the sill, the clear width at every height the capsule fills, the head room;
  * the shared body (models/body.mesh standing, ydb.figure) in the opening: head top and breadth.
Writes build/workspaces/industrial_door/interfaces.json and asset/workspaces/industrial_door/references/interfaces.json.
--engine adds Vulkan pictures of both hosts (`yd --asset-assembly`).
"""
import argparse, importlib.util, json, math, os, sys
import numpy as np
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
sys.path.insert(0, os.path.join(REPO, 'asset'))
from yda import export, workspace as W      # noqa: E402

WS = 'industrial_door'
OUT = os.path.join(REPO, 'build', 'workspaces', WS)
CAPSULE_R, CAPSULE_H, STEP_UP = 0.3, 1.8, 0.35
HINGE = np.array([-0.55, 0.0, -0.05])         # core frame (010_core.py HX, HZ)
CELL = 0.005
HOSTS = {   # piece, the core origin in the host's frame (its `door` socket), the floor either side (core frame y)
    'portal': dict(piece='portal', door=(0.0, 0.0, 0.0), floor=0.0, floor_note='wall module base, y 0'),
    'bulkhead': dict(piece='bulkhead', door=(0.0, -1.2, 0.0), floor=-0.25, floor_note='deck y -1.45 in the hull (inferred: hull_section has no deck)')}


def yda(piece):
    return export.read(os.path.join(OUT, 'assets', '%s_%s.yda' % (WS, piece)))


def shapes_xy(shapes, move=lambda P: P):
    """Each collision shape as its outline in the front view (x, y) after `move` (ship points -> core frame)."""
    out = []
    for s in shapes:
        if s['type'] == 'box':
            c, h = np.asarray(s['center']), np.asarray(s['half'])
            P = np.array([c + h * np.array([i, j, k]) for i in (-1, 1) for j in (-1, 1) for k in (-1, 1)])
        else:
            P = np.asarray(s['points'], float)
        out.append(hull2(move(P)[:, :2]))
    return out


def hull2(p):
    p = sorted(set(map(tuple, np.round(p, 6))))
    if len(p) < 3: return np.array(p)
    def half(pts):
        h = []
        for q in pts:
            while len(h) >= 2 and (h[-1][0] - h[-2][0]) * (q[1] - h[-2][1]) - (h[-1][1] - h[-2][1]) * (q[0] - h[-2][0]) <= 0: h.pop()
            h.append(q)
        return h
    lo, up = half(p), half(p[::-1])
    return np.array(lo[:-1] + up[:-1])


def raster(polys, x0, x1, y0, y1):
    xs = np.arange(x0, x1, CELL) + CELL / 2; ys = np.arange(y0, y1, CELL) + CELL / 2
    X, Y = np.meshgrid(xs, ys)
    occ = np.zeros(X.shape, bool)
    for q in polys:
        if len(q) < 3: continue
        inside = np.ones(X.shape, bool)
        for a, b in zip(q, np.roll(q, -1, 0)):                       # convex, counter-clockwise
            inside &= (b[0] - a[0]) * (Y - a[1]) - (b[1] - a[1]) * (X - a[0]) >= -1e-9
        occ |= inside
    return xs, ys, occ


def passage(polys, floor):
    xs, ys, occ = raster(polys, -1.2, 1.2, floor - 0.05, floor + 2.8)
    mid = np.abs(xs) <= CAPSULE_R
    below = ys < floor + STEP_UP + 0.05
    rows = np.nonzero(below & occ[:, mid].any(1))[0]
    step_top = float(ys[rows].max() + CELL / 2) if len(rows) else floor
    step = step_top - floor
    above = np.nonzero((ys > step_top) & occ[:, mid].any(1))[0]
    head = float(ys[above].min() - CELL / 2) if len(above) else math.inf
    widths = []
    for i in np.nonzero((ys > step_top) & (ys < step_top + CAPSULE_H))[0]:
        free = ~occ[i]; c = np.argmin(np.abs(xs))
        if not free[c]: widths.append((0.0, float(ys[i]))); continue
        l = c
        while l > 0 and free[l - 1]: l -= 1
        r = c
        while r < len(xs) - 1 and free[r + 1]: r += 1
        widths.append((float(xs[r] - xs[l] + CELL), float(ys[i])))
    w, at = min(widths)
    return dict(step=round(step, 4), step_ok=bool(step <= STEP_UP), head_room=round(head - step_top, 4),
                head_ok=bool(head - step_top >= CAPSULE_H), clear_width=round(w, 4), narrowest_at_y=round(at, 3),
                width_ok=bool(w >= 2 * CAPSULE_R), side_margin=round((w - 2 * CAPSULE_R) / 2, 4),
                top_margin=round(head - step_top - CAPSULE_H, 4))


def leaf_move(deg):
    t = math.radians(deg)
    R = np.array([[math.cos(t), 0, math.sin(t)], [0, 1, 0], [-math.sin(t), 0, math.cos(t)]])   # +x turns to -z (outward)
    return lambda P: P @ R.T + HINGE


def body():
    spec = importlib.util.spec_from_file_location('ydb_figure', os.path.join(REPO, 'asset', 'blender', 'ydb', 'figure.py'))
    F = importlib.util.module_from_spec(spec); spec.loader.exec_module(F)
    b = F.Body(); p = F.standing(b, (0, 0, 0)); P = p['P']
    B, Wt = np.asarray(b.B), np.asarray(b.W)
    dom = B[np.arange(len(B)), Wt.argmax(1)]
    arms = [F.BONES.index(n) for n in ('upperarm_l', 'lowerarm_l', 'hand_l', 'upperarm_r', 'lowerarm_r', 'hand_r')]
    trunk = P[~np.isin(dom, arms)]
    return dict(stature=round(float(np.ptp(P[:, 1])), 4), breadth_without_arms=round(float(np.ptp(trunk[:, 0])), 4),
                breadth_rest_pose=round(float(np.ptp(P[:, 0])), 4), depth=round(float(np.ptp(P[:, 2])), 4),
                note='rest pose has the arms out (A-pose); walking carries them at the sides')


def mounting():
    wall = export.read(os.path.join(REPO, 'build', 'assets', 'library', 'wall_module.yda'))['meta']
    hull = export.read(os.path.join(REPO, 'build', 'assets', 'library', 'hull_section.yda'))['meta']
    portal, bulk = yda('portal')['meta'], yda('bulkhead')['meta']
    lo, hi = np.asarray(portal['bounds']['min']), np.asarray(portal['bounds']['max'])
    wlo, whi = np.asarray(wall['bounds']['min']), np.asarray(wall['bounds']['max'])
    sock = lambda m, n: next(s for s in m['sockets'] if s['name'] == n)
    width = hi[0] - lo[0]
    return dict(
        wall=dict(width=round(float(width), 4), on_grid=bool(abs(width / 0.5 - round(width / 0.5)) < 1e-6),
                  height=[round(float(hi[1]), 4), round(float(whi[1]), 4)], depth=[round(float(hi[2] - lo[2]), 4), round(float(whi[2] - wlo[2]), 4)],
                  sockets_level=bool(sock(portal, 'left')['at'][1] == sock(wall, 'right')['at'][1] and sock(portal, 'left')['at'][2] == sock(wall, 'right')['at'][2])),
        hull=dict(plate_radius=round(float(np.asarray(bulk['bounds']['max'])[0]), 4), ring_radius=round(float(np.asarray(hull['bounds']['max'])[0]), 4),
                  socket=sock(bulk, 'aft'), against=sock(hull, 'fore')))


LAYOUTS = {
    'wall_line': dict(components={'wall': 'asset/recipes/wall_module.json', 'portal': 'portal', 'leaf': 'leaf', 'seal': 'seal', 'hinge': 'hinge'},
                      instances=[{'name': 'wall_a', 'component': 'wall', 'at': [-2.75, 0, 0]},
                                 {'name': 'door', 'component': 'portal', 'attach': {'socket': 'left', 'to': 'wall_a.right'}},
                                 {'name': 'wall_b', 'component': 'wall', 'attach': {'socket': 'left', 'to': 'door.right'}},
                                 {'name': 'leaf', 'component': 'leaf', 'attach': {'socket': 'mount', 'to': 'door.door'}},
                                 {'name': 'seal', 'component': 'seal', 'attach': {'socket': 'mount', 'to': 'door.door'}},
                                 {'name': 'hinge', 'component': 'hinge', 'attach': {'socket': 'mount', 'to': 'door.door'}}]),
    'hull': dict(components={'hull': 'asset/recipes/components/hull_section.json', 'bulkhead': 'bulkhead', 'leaf': 'leaf', 'seal': 'seal', 'hinge': 'hinge'},
                 instances=[{'name': 'hull', 'component': 'hull', 'at': [0, 1.7, 1.5]},
                            {'name': 'bulkhead', 'component': 'bulkhead', 'attach': {'socket': 'aft', 'to': 'hull.fore'}},
                            {'name': 'leaf', 'component': 'leaf', 'attach': {'socket': 'mount', 'to': 'bulkhead.door'}},
                            {'name': 'seal', 'component': 'seal', 'attach': {'socket': 'mount', 'to': 'bulkhead.door'}},
                            {'name': 'hinge', 'component': 'hinge', 'attach': {'socket': 'mount', 'to': 'bulkhead.door'}}])}
SHOTS = {'wall_line': {'front34': ((-3.0, 1.7, -4.2), (0.0, 1.2, 0.0)), 'door': ((0.6, 1.5, -2.4), (0.0, 1.2, 0.0)),
                       'latch': ((0.9, 1.25, -0.9), (0.45, 1.05, -0.05))},
           'hull': {'front34': ((-2.6, 2.4, -4.6), (0.0, 1.7, 0.0)), 'door': ((0.4, 2.0, -3.2), (0.0, 1.6, -0.1))}}


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--engine', action='store_true'); a = ap.parse_args()
    leaf = yda('leaf')
    rep = dict(schema='yddoor/1', capsule=dict(radius=CAPSULE_R, height=CAPSULE_H, step_up=STEP_UP, source='src/sim.h, src/sim.cpp'),
               mounting=mounting(), body=body(), passage={})
    for host, h in HOSTS.items():
        sh = yda(h['piece'])['shapes']; d = np.asarray(h['door'])
        fixed = shapes_xy(sh, lambda P, d=d: P - d)
        rep['passage'][host] = dict(floor=h['floor'], floor_note=h['floor_note'], collision_shapes=len(sh),
                                    shut_closes=not passage(fixed + shapes_xy(leaf['shapes'], leaf_move(0)), h['floor'])['width_ok'],
                                    open_90=passage(fixed + shapes_xy(leaf['shapes'], leaf_move(90)), h['floor']))
    assembled = {}
    for name, lay in LAYOUTS.items():
        try:
            assembled[name] = dict(ok=True, **W.engine(WS, SHOTS[name], layout=lay, name=name, log=None, render=False))
            if a.engine: assembled[name]['pictures'] = W.engine(WS, SHOTS[name], layout=lay, name=name, log=None)
        except Exception as e:
            assembled[name] = dict(ok=False, error=str(e)[-800:])
    rep['assembled'] = assembled
    for p in (os.path.join(OUT, 'interfaces.json'), os.path.join(W.load(WS)['_dir'], 'references', 'interfaces.json')):
        with open(p, 'w') as f: json.dump(rep, f, indent=1); f.write('\n')
    m = rep['mounting']
    print('wall: width %.2f (grid %s), height %s, depth %s, sockets level %s' % (m['wall']['width'], m['wall']['on_grid'], m['wall']['height'], m['wall']['depth'], m['wall']['sockets_level']))
    print('hull: plate r %.3f, ring r %.3f' % (m['hull']['plate_radius'], m['hull']['ring_radius']))
    print('body: stature %(stature).3f, breadth %(breadth_without_arms).3f without arms (%(breadth_rest_pose).3f rest pose)' % rep['body'])
    for host, r in rep['passage'].items():
        q = r['open_90']
        print('%-9s leaf shut closes the opening: %s; open 90: step %.3f%s, width %.3f (margin %.3f a side)%s, head room %.3f%s' % (
              host, r['shut_closes'], q['step'], '' if q['step_ok'] else ' TOO HIGH', q['clear_width'], q['side_margin'],
              '' if q['width_ok'] else ' BLOCKED', q['head_room'], '' if q['head_ok'] else ' LOW'))
    for n, r in assembled.items(): print('assembled %-9s %s' % (n, 'ok' if r['ok'] else 'FAILED: ' + r['error']))


if __name__ == '__main__':
    main()
