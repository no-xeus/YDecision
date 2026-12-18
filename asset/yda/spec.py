"""yda.spec: the recipe format, its defaults and the budgets each asset class is held to.

A recipe is JSON. Required: id (snake_case), class, materials, parts. Everything else has a default.
{
  "id": "drum_fuel", "class": "prop", "description": "...",
  "provenance": {"author": "...", "licence": "...", "source": "procedural"},
  "materials": {"paint": {"preset": "painted_steel_blue", "layers": [...]}, "steel": "bare_steel"},   # yda.material
  "texture": {"mode": "atlas", "density": 512, "max_size": 2048, "padding": 8},
             # or {"mode": "trim", "size": 2048, "density": 512, "strips": {"concrete": [0, 0.45], ...}}
  "parts": [{"name": "shell", "shape": "lathe", "profile": [[0, 0], [0.29, 0], ...], "seg": 48, "material": "paint",
             "at": [0, 0, 0], "rot": [0, 0, 0], "scale": 1, "mirror": "x", "array": {"count": 4, "step": [0.1, 0, 0]},
             "radial": {"count": 8, "axis": "y"}, "ops": [{"op": "dent", "center": [...], "radius": 0.1, "depth": 0.01}],
             "uv": "auto", "smooth": 35, "collide": "box", "detail": "high", "high": {"seg": 96}}],
  "lod": {"ratios": [1, 0.5, 0.25, 0.1], "screen_px": 1.0},
  "collision": {"mode": "hull", "max_hulls": 8, "max_points": 32},   # parts | box | proxies | hull | decompose | mesh | none
  "bake": {"ao": true, "highpoly": "auto"},                           # highpoly: auto (Blender if found) | blender | off
  "pivot": "bottom_center",                                           # bottom_center | origin
  "sockets": [{"name": "top", "at": [0, 0.9, 0], "dir": [0, 1, 0]}], "grid": 0.5,
  "surface": {"kind": "glazing", "opacity": 0.08}                     # opaque (default) | glazing: drawn see-through
}
Part keys: shape + its parameters (see `yd-asset ops`), and the reserved keys above. "detail": "high" parts exist only in
the high-poly source and reach the game through the baked normal map. "high" overrides parameters for the high-poly source.
"""
import re

CLASSES = {
    # Targets in the spirit of a current close-up AAA environment: dense texels, real geometric silhouettes,
    # high-poly detail baked into normal maps, LOD switches under a pixel of error.
    'hero': dict(density=1024, max_size=4096, lod0_faces=60000, faces_per_m2=40000),
    'prop': dict(density=512, max_size=2048, lod0_faces=20000, faces_per_m2=12000),
    'kit': dict(density=512, max_size=2048, lod0_faces=15000, faces_per_m2=3000),
    'scatter': dict(density=256, max_size=1024, lod0_faces=6000, faces_per_m2=6000),
    # Spacecraft hulls (yda.hull): large trim-textured shells whose detail is in shared trim sheets and decals.
    'hull': dict(density=256, max_size=2048, lod0_faces=200000, faces_per_m2=800),
}
RESERVED = {'name', 'shape', 'material', 'at', 'rot', 'scale', 'mirror', 'array', 'radial', 'ops', 'uv', 'smooth', 'collide',
            'detail', 'high', 'blender', 'file', 'select', 'units', 'up', 'materials'}
ID = re.compile(r'^[a-z][a-z0-9_]{2,47}$')


def defaults(r):
    """A copy of the recipe with every default filled in. Raises ValueError naming the first problem."""
    r = dict(r)
    if isinstance(r.get('parts'), list): r['parts'] = [dict(p) for p in r['parts']]
    for k in ('id', 'class', 'materials', 'parts'):
        if k not in r: raise ValueError('recipe needs %r' % k)
    if not ID.match(r['id']): raise ValueError('id %r: lowercase letters, digits and _, 3-48 long, starting with a letter' % r['id'])
    if r['class'] not in CLASSES: raise ValueError('class %r: one of %s' % (r['class'], ', '.join(CLASSES)))
    c = CLASSES[r['class']]
    t = dict(mode='atlas', density=c['density'], max_size=c['max_size'], padding=8)
    t.update(r.get('texture', {})); r['texture'] = t
    l = dict(ratios=[1, 0.5, 0.25, 0.1], screen_px=1.0); l.update(r.get('lod', {})); r['lod'] = l
    col = dict(mode='hull', max_hulls=8, max_points=32); col.update(r.get('collision', {})); r['collision'] = col
    b = dict(ao=True, highpoly='auto'); b.update(r.get('bake', {})); r['bake'] = b
    r.setdefault('pivot', 'origin' if r['class'] == 'kit' else 'bottom_center')
    r.setdefault('provenance', dict(source='procedural', author='yd-asset', licence='project'))
    r.setdefault('sockets', []); r.setdefault('description', '')
    if r.get('detail') is not None:
        from .detail import check
        if not isinstance(r['materials'], dict): raise ValueError('materials must be an object')
        check(r['detail'], list(r['materials']))
    surf = dict(kind='opaque'); surf.update(r.get('surface', {})); r['surface'] = surf
    if surf['kind'] not in ('opaque', 'glazing'): raise ValueError('surface.kind %r: opaque or glazing' % surf['kind'])
    if surf['kind'] == 'glazing':
        op = surf.setdefault('opacity', 0.08)
        if not isinstance(op, (int, float)) or not 0 <= op <= 1: raise ValueError('surface.opacity %r: a number 0..1' % op)

    hulls = r.get('hulls', {})
    for i, p in enumerate(r['parts']):
        if p.get('shape') == 'hull' and 'of' in p:   # a part of a hull named once in "hulls"
            if p['of'] not in hulls: raise ValueError('part %s: hull %r is not in hulls (%s)' % (p.get('name', i), p['of'], ', '.join(hulls) or 'none'))
            q = dict(hulls[p['of']]); q.update({k: v for k, v in p.items() if k != 'of'}); r['parts'][i] = p = q
    for i, p in enumerate(r['parts']):
        if 'shape' not in p: raise ValueError('part %d needs a shape' % i)
        if p.get('material', next(iter(r['materials']))) not in r['materials']:
            raise ValueError('part %s: material %r is not in materials' % (p.get('name', i), p.get('material')))
    if t['mode'] == 'trim':
        for m in r['materials']:
            if m not in t.get('strips', {}): raise ValueError('trim mode: material %r needs a strip [v0, v1]' % m)
    return r
