"""Benchmark C, step 2: the MSF-33 with the SDK toggle lever, staged beside the study and pictured by the engine.

    python3 -B tools/production_authoring/msf33_cockpit_variant.py [--engine]

Builds an asset tree at build/workspaces/msf33_cockpit/variant/assets in which every file is a link to build/assets
except two: craft/msf33_study/recipes/msf33_piece_lever.json and craft/msf33_study/msf33_piece_lever.yda, rebuilt from
the workspace's toggle_lever recipe under the study's id. The ship definition (craft/ships), its joints (sw_<control>),
controls, procedures and every dressing placement are the study's own, unchanged: only the lever's geometry differs.
build/assets is never written. --engine then runs `yd --validate --craft-inspect` on the variant (Vulkan).
"""
import argparse, json, os, shutil, subprocess, sys
REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
SRC = os.path.join(REPO, 'build', 'assets')
WSB = os.path.join(REPO, 'build', 'workspaces', 'msf33_cockpit')
VAR = os.path.join(WSB, 'variant', 'assets')
REPLACED = 'msf33_piece_lever'


def link_tree(src, dst, skip=()):
    os.makedirs(dst, exist_ok=True)
    for n in sorted(os.listdir(src)):
        if n in skip: continue
        t = os.path.join(dst, n)
        if os.path.lexists(t): os.remove(t) if not os.path.isdir(t) or os.path.islink(t) else shutil.rmtree(t)
        os.symlink(os.path.join(src, n), t)


def stage():
    if os.path.isdir(os.path.join(WSB, 'variant')): shutil.rmtree(os.path.join(WSB, 'variant'))
    link_tree(SRC, VAR, skip=('craft',))
    link_tree(os.path.join(SRC, 'craft'), os.path.join(VAR, 'craft'), skip=('msf33_study',))
    study = os.path.join(SRC, 'craft', 'msf33_study'); out = os.path.join(VAR, 'craft', 'msf33_study')
    link_tree(study, out, skip=('recipes', REPLACED + '.yda', REPLACED + '.report.json'))
    link_tree(os.path.join(study, 'recipes'), os.path.join(out, 'recipes'), skip=(REPLACED + '.json',))
    with open(os.path.join(WSB, 'recipes', 'toggle_lever.json')) as f: r = json.load(f)
    with open(os.path.join(study, 'recipes', REPLACED + '.json')) as f: old = json.load(f)
    r['id'] = REPLACED
    r['texture'] = old.get('texture', r.get('texture', {}))        # the study's trim sheet layout for this piece
    r['provenance'] = dict(r['provenance'], replaces='%s (study, %s)' % (REPLACED, old['provenance']['author']))
    rp = os.path.join(out, 'recipes', REPLACED + '.json')
    with open(rp, 'w') as f: json.dump(r, f, indent=1)
    b = subprocess.run([sys.executable, '-B', os.path.join(REPO, 'asset', 'yd-asset'), 'build', rp, '-o', out], capture_output=True, text=True)
    if b.returncode: sys.exit(b.stdout + b.stderr)
    print((b.stdout.strip().splitlines() or [''])[-1])
    changed = [p for p in (os.path.join(out, REPLACED + '.yda'), rp) if not os.path.islink(p)]
    links = sum(len(fs) for _, _, fs in os.walk(VAR))
    print('variant: %s (%d entries; real files: %s)' % (VAR, links, ', '.join(os.path.relpath(p, VAR) for p in changed)))


def bindings():
    """Every placed asset that uses the replaced lever is on a joint that shows a control of the ship (`shows`:
    control id, or id.guard), the joint's pivot is the asset's placement, and the control's kind moves a lever."""
    with open(os.path.join(SRC, 'craft', 'msf33_study', 'msf33_study.ship.json')) as f: s = json.load(f)
    J = {j['id']: j for j in s['joints']}; C = {c['id']: c for c in s['controls']}
    users = [a for a in s['assets'] if a.get('file') == 'recipes/%s.json' % REPLACED and 'at' in a]
    bad = []
    for a in users:
        j = J.get(a.get('joint'))
        if j is None: bad.append('%s: no joint' % a['id']); continue
        c = C.get(j.get('shows', '').split('.')[0])
        if c is None: bad.append('%s: joint %s shows no control' % (a['id'], j['id'])); continue
        if max(abs(u - v) for u, v in zip(j['at'], a['at'])) > 1e-6: bad.append('%s: pivot %s is not the joint %s' % (a['id'], a['at'], j['at']))
        if c['kind'] not in ('toggle', 'guarded'): bad.append('%s: %s is a %s' % (a['id'], c['id'], c['kind']))
    kinds = sorted({C[J[a['joint']]['shows'].split('.')[0]]['kind'] for a in users if a.get('joint') in J})
    print('bindings: %d placed levers, %d on control joints (%s)%s' % (len(users), len(users) - len(bad), ', '.join(kinds),
                                                                         ''.join('\n  ' + b for b in bad)))
    return not bad


def engine():
    out = os.path.join(WSB, 'variant', 'inspect')
    args = [os.path.join(REPO, 'build', 'yd'), '--validate', '--size', '1600x900', '--assets', VAR, '--craft-inspect', out, '--craft-only', 'msf33_study']
    print(' '.join(os.path.relpath(a, REPO) if a.startswith(REPO) else a for a in args))
    r = subprocess.run(args, capture_output=True, text=True)
    tail = (r.stdout + r.stderr).strip().splitlines()[-6:]
    print('\n'.join(tail))
    if r.returncode: sys.exit('yd failed (%d)' % r.returncode)


if __name__ == '__main__':
    ap = argparse.ArgumentParser(); ap.add_argument('--engine', action='store_true'); a = ap.parse_args()
    stage()
    if not bindings(): sys.exit(1)
    if a.engine: engine()
