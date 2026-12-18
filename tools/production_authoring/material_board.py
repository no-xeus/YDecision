"""Benchmark B: six production material types, each as procedural, imported, and imported with procedural layers, on
the same swatch under the same light. Writes recipes and an assembly into asset/benchmarks/materials/, builds them with
yd-asset, renders the CPU board (yd-asset views) and, with --engine, the Vulkan assembly capture.

    python3 -B tools/production_authoring/material_board.py [--engine] [--texture-max 1024]

The imported materials must already be acquired (yd-asset material acquire ...; the manifests are in
asset/library/materials/): this script does not download anything. Glazing has no imported variant: there is no scanned
map of clear glass that means anything, so its three columns are clean, dusty and scratched procedural glass.
"""
import argparse, json, os, subprocess, sys

REPO = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
OUT = os.path.join(REPO, 'asset', 'benchmarks', 'materials')
BUILD = os.path.join(REPO, 'build', 'benchmarks', 'materials')
VARIANTS = ('procedural', 'imported', 'layered')
ROW = 1.2

# Physical intent, per type: what each variant is, and why. Values are linear albedo, roughness, metalness.
COAT_P = {'albedo': [0.040, 0.042, 0.046], 'rough': 0.55, 'metal': 0, 'variation': 0.05, 'scale': 0.4}
# chipped edges (3 mm flakes): a band of one width was either a bright rim line or nothing (Benchmark B, first runs)
WEAR = [{'type': 'edge_wear', 'width': 1.0, 'amount': 0.8, 'scale': 0.05, 'chips': 0.003, 'to': 'bare_steel', 'seed': 3},
        {'type': 'grime', 'scale': 0.25, 'seed': 4},
        {'type': 'scratches', 'density': 10, 'length': 0.06, 'width': 0.0004, 'seed': 5, 'to': {'albedo': [0.09, 0.09, 0.095], 'rough': 0.35, 'metal': 0}}]
TYPES = {
    'coating': dict(
        title='Aerospace coating (dark matte exterior paint)',
        procedural=COAT_P,
        # Metal027 is a dark metallic plate; a painted coating is a dielectric, so metalness is set to 0 and the
        # scan supplies only the colour, roughness and surface relief (recorded in the material's notes).
        imported={'source': 'acg_metal027', 'metal': 0.0, 'albedo_scale': 0.8},
        layered={'source': 'acg_metal027', 'metal': 0.0, 'albedo_scale': 0.8, 'layers': WEAR}),
    'metal': dict(
        title='Exposed metal (brushed steel fittings)',
        procedural={'preset': 'bare_steel', 'layers': [{'type': 'height', 'kind': 'grooves', 'direction': [1, 0, 0], 'scale': 0.0008, 'amp': 0.00003}]},
        # Metal009's colour map averages 0.29 linear; steel reflects about 0.5-0.56, and yd-asset's METAL_ALBEDO check
        # refuses metal below 0.4. The scan keeps its pattern; its level is scaled to steel (recorded in the results).
        imported={'source': 'acg_metal009', 'albedo_scale': 1.85},
        layered={'source': 'acg_metal009', 'albedo_scale': 1.85, 'layers': [{'type': 'grime', 'scale': 0.2, 'seed': 6},
                                                      {'type': 'scratches', 'density': 8, 'length': 0.05, 'width': 0.0003, 'seed': 7, 'to': {'albedo': [0.7, 0.7, 0.71], 'rough': 0.2, 'metal': 1}}]}),
    'rubber': dict(
        title='Rubber (seals, grips, mats)',
        procedural={'preset': 'rubber'},
        imported={'source': 'acg_rubber004'},
        layered={'source': 'acg_rubber004', 'layers': [{'type': 'dust', 'facing': 0.5, 'scale': 0.15, 'seed': 8}, {'type': 'grime', 'scale': 0.2, 'seed': 9}]}),
    'fabric': dict(
        title='Woven fabric (seat upholstery, webbing)',
        procedural={'albedo': [0.050, 0.060, 0.075], 'rough': 0.92, 'metal': 0, 'variation': 0.08, 'scale': 0.05,
                    # a plain weave of 4 mm pitch (webbing, heavy canvas): 4 texels a thread at the hero 1,024 px/m;
                    # two crossed 2 mm groove layers were under what the texture can draw and read as nothing
                    'layers': [{'type': 'height', 'kind': 'weave', 'scale': 0.004, 'amp': 0.0004}]},
        imported={'source': 'ph_rough_linen', 'tint': [0.32, 0.40, 0.52]},
        layered={'source': 'ph_rough_linen', 'tint': [0.32, 0.40, 0.52], 'layers': [{'type': 'grime', 'scale': 0.15, 'seed': 10}, {'type': 'dust', 'facing': 0.6, 'scale': 0.1, 'seed': 11}]}),
    'insulation': dict(
        title='Insulation blanket (quilted)',
        procedural={'albedo': [0.62, 0.60, 0.53], 'rough': 0.88, 'metal': 0, 'variation': 0.06, 'scale': 0.08,
                    'layers': [{'type': 'height', 'kind': 'pillows', 'scale': 0.07, 'amp': 0.004}]},
        imported={'source': 'acg_fabric086', 'tint': [0.95, 0.92, 0.80]},
        layered={'source': 'acg_fabric086', 'tint': [0.95, 0.92, 0.80],
                 'layers': [{'type': 'height', 'kind': 'pillows', 'scale': 0.07, 'amp': 0.004},
                            {'type': 'grime', 'scale': 0.2, 'seed': 12}]}),
    'glazing': dict(
        title='Glazing (canopy acrylic)',
        glazing=True,
        procedural={'albedo': [0.02, 0.022, 0.024], 'rough': 0.04, 'metal': 0},
        imported={'albedo': [0.02, 0.022, 0.024], 'rough': 0.04, 'metal': 0, 'layers': [{'type': 'dust', 'facing': 0.3, 'scale': 0.1, 'seed': 13, 'to': 'dust'}]},
        layered={'albedo': [0.02, 0.022, 0.024], 'rough': 0.04, 'metal': 0,
                 'layers': [{'type': 'dust', 'facing': 0.3, 'scale': 0.1, 'seed': 13, 'to': 'dust'},
                            {'type': 'scratches', 'density': 14, 'length': 0.07, 'width': 0.0003, 'seed': 14, 'to': {'albedo': [0.3, 0.3, 0.3], 'rough': 0.3, 'metal': 0}}]}),
}
GLAZING_NOTE = {'procedural': 'clean', 'imported': 'dusty (procedural: no scanned clear glazing exists that means anything)', 'layered': 'dusty and scratched'}


def swatch(id, title, spec, glazing=False):
    """A 0.30 m upright panel with rounded edges and a 0.09 m cylinder in front of it: flat, edge and curved surface."""
    r = {'id': id, 'class': 'hero', 'description': 'Benchmark B swatch: ' + title,
         'provenance': {'source': 'tools/production_authoring/material_board.py', 'author': 'project', 'licence': 'project'},
         'materials': {'m': spec},
         'parts': [{'name': 'panel', 'shape': 'rounded_box', 'size': [0.30, 0.30, 0.03], 'radius': 0.008, 'seg': 4, 'at': [0, 0.17, 0], 'rot': [-8, 0, 0]},
                   {'name': 'roll', 'shape': 'cylinder', 'radius': 0.045, 'height': 0.24, 'seg': 40, 'at': [0, 0.045, -0.09], 'rot': [0, 0, 90]},
                   {'name': 'foot', 'shape': 'box', 'size': [0.30, 0.02, 0.12], 'at': [0, 0.01, 0.0]}],
         'pivot': 'base', 'collision': {'mode': 'box'}}
    if glazing:
        r['surface'] = {'kind': 'glazing', 'opacity': 0.12}
        r['parts'] = r['parts'][:1]
    return r


def write():
    os.makedirs(os.path.join(OUT, 'recipes'), exist_ok=True)
    ids, inst = [], []
    for col, (t, d) in enumerate(TYPES.items()):
        for row, v in enumerate(VARIANTS):
            id = 'matb_%s_%s' % (t, v)
            title = '%s, %s' % (d['title'], GLAZING_NOTE[v] if d.get('glazing') else v)
            with open(os.path.join(OUT, 'recipes', id + '.json'), 'w') as f: json.dump(swatch(id, title, d[v], d.get('glazing')), f, indent=1); f.write('\n')
            ids.append(id)
            # a row per type, the three variants side by side; rows 1.2 m apart so a close camera has nothing between
            inst.append({'name': id, 'component': id, 'at': [round((row - 1) * 0.36, 3), 0, round(col * ROW, 3)]})
    asm = {'id': 'material_board', 'kind': 'assembly', 'description': 'Benchmark B: six materials (columns) as procedural, imported and layered (rows, front to back).',
           'components': {i: 'recipes/%s.json' % i for i in ids}, 'instances': inst}
    with open(os.path.join(OUT, 'material_board.json'), 'w') as f: json.dump(asm, f, indent=1); f.write('\n')
    return ids, inst


def main():
    ap = argparse.ArgumentParser(); ap.add_argument('--engine', action='store_true'); ap.add_argument('--texture-max', type=int, default=1024)
    ap.add_argument('--no-build', action='store_true')
    a = ap.parse_args()
    ids, inst = write()
    ya = os.path.join(REPO, 'asset', 'yd-asset')
    os.makedirs(BUILD, exist_ok=True)
    if not a.no_build:
        for i in ids:
            r = subprocess.run([sys.executable, '-B', ya, 'build', os.path.join(OUT, 'recipes', i + '.json'), '-o', BUILD, '--texture-max', str(a.texture_max)],
                               capture_output=True, text=True)
            last = (r.stdout.strip().splitlines() or ['?'])[-1]
            print('%-28s %s' % (i, 'FAILED\n' + r.stdout[-2000:] + r.stderr[-2000:] if r.returncode not in (0, 1) else last.strip()))
    files = ['%s@%s,%s,%s' % (os.path.join(BUILD, x['name'] + '.yda'), *x['at']) for x in inst]
    for view in ('front', 'front34'):
        subprocess.run([sys.executable, '-B', ya, 'views', *files, '-o', os.path.join(BUILD, 'board_' + view + '.png'), '--views', view, '--size', '1600'], check=True)
    # close views of one column at a time, three variants side by side, same light and camera
    for t in TYPES:
        cl = ['%s@%s,0,0' % (os.path.join(BUILD, 'matb_%s_%s.yda' % (t, v)), round((k - 1) * 0.36, 3)) for k, v in enumerate(VARIANTS)]
        subprocess.run([sys.executable, '-B', ya, 'views', *cl, '-o', os.path.join(BUILD, 'close_' + t + '.png'), '--views', 'front34',
                        '--focus', '0,0.15,0@1.15', '--size', '1200'], check=True)
        # a 12 cm crop of each panel face, square on: texel-level surface detail
        for k, v in enumerate(VARIANTS):
            subprocess.run([sys.executable, '-B', ya, 'views', cl[k].split('@')[0] + '@0,0,0', '-o', os.path.join(BUILD, 'macro_%s_%s.png' % (t, v)),
                            '--views', 'front', '--focus', '0.06,0.20,0@0.12', '--size', '480'], check=True)
    if a.engine:
        yds = os.path.join(BUILD, 'material_board.yds')
        subprocess.run([sys.executable, '-B', ya, 'assemble', os.path.join(OUT, 'material_board.json'), '-o', BUILD, '--texture-max', str(a.texture_max)], check=True)
        exe = os.path.join(REPO, 'build', 'yd')
        shots = []
        for col, t in enumerate(TYPES):
            z = col * ROW
            shots += ['--assembly-shot', '%s:0,0.26,%.3f:0,0.16,%.3f' % (t, z - 0.78, z),                 # the three, 0.78 m away
                      '--assembly-shot', '%s_near:0.08,0.20,%.3f:0.0,0.17,%.3f' % (t, z - 0.24, z)]       # the imported one at 0.24 m
        subprocess.run([exe, '--assets', BUILD, '--asset-assembly', yds, os.path.join(BUILD, 'engine'), *shots], check=True)


if __name__ == '__main__':
    main()
