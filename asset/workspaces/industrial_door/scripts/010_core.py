# The door core, shared by every host: leaf, seal, hinge. Core frame (ship axes): origin at the middle of the sill top,
# the clear opening x -0.55..0.55, y 0..2.30; the leaf's front face at z -0.025, opening outward (to -z) about a hinge
# on the left (-x) jamb whose axis is (x -0.55, z -0.05). Hosts provide the jambs, head, stop and sill (020_hosts.py).
S, T = ydb.surface, ydb.topo
W, H = 1.10, 2.30                   # clear opening (player capsule 0.60 x 1.80, src/sim.h)
GAP = 0.006                         # leaf to frame, all round
HX, HZ = -0.55, -0.05               # hinge axis in the core frame
LEAF_T = 0.05


def box(name, lo, hi, coll):
    import bmesh
    lo, hi = np.asarray(lo, float), np.asarray(hi, float)
    bm = bmesh.new()
    v = [bm.verts.new(ship(*[(lo, hi)[(k >> i) & 1][i] for i in range(3)])) for k in range(8)]
    for f in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
        bm.faces.new([v[i] for i in f])
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    ob = bpy.data.objects.new(name, me); coll.objects.link(ob)
    return ob


# Leaf, in its own frame: the origin on the hinge axis at sill height (core x -0.55, z -0.05), so the engine joint turns
# it about +y there. It spans x GAP..W-GAP, its front face at z +0.025 (core -0.025), its back at +0.075 (core +0.025).
leaf_c = piece('leaf')
xs = [GAP, 0.06, 0.11, 0.33, 0.55, 0.77, 0.99, 1.04, W - GAP]
ys = [GAP, 0.06, 0.10, 0.70, 0.75, 0.80, 1.40, 1.45, 1.50, 2.20, 2.24, H - GAP]
zf = -0.025 - HZ
rows = np.array([[ship(x, y, zf) for x in xs] for y in ys])
leaf = S.grid_mesh('leaf.plate', rows, collection=leaf_c)
for y0, y1 in ((0.10, 0.70), (0.80, 1.40), (1.50, 2.20)):                  # three pressed panels, grooved round
    T.panel_gap(leaf, [[xs[1], y0], [xs[-2], y0], [xs[-2], y1], [xs[1], y1]], view='front', gap=0.006, depth=0.004)
T.shell(leaf, LEAF_T, offset=1.0)                                         # back from the front face, to +z
leaf.data.materials.append(material('leaf_paint'))
# Lever handle on the latch side: a rose, a boss and a grip turning toward the hinge
hx, hy = W - 0.10, 1.05
rose = box('leaf.rose', [hx - 0.03, hy - 0.07, zf - 0.008], [hx + 0.03, hy + 0.07, zf], leaf_c)
grip = T.seal('leaf.grip', [ship(hx, hy, zf - 0.004), ship(hx, hy, zf - 0.05), ship(hx - 0.03, hy, zf - 0.065), ship(hx - 0.16, hy, zf - 0.065)], 0.011, collection=leaf_c)
parts = [rose, grip]
for y0, y1 in ((0.25, 0.45), (1.05, 1.25), (1.85, 2.05)):                  # moving hinge straps, from the knuckles
    parts.append(box('leaf.strap.%d' % len(parts), [0.0, y0 + 0.02, zf - 0.006], [0.16, y1 - 0.02, zf], leaf_c))
for o in parts: o.data.materials.append(material('bare_steel'))
leaf = T.union([leaf] + parts, 'leaf')                                      # rose and straps sit on the face: one solid
leaf['yd_joint'] = 'door_hinge'
landmark('leaf_latch', ship(HX + hx, hy, -0.075))

# Seal: a rubber bulb on the host's stop, round the opening, compressed by the leaf's back face (z 0.025)
r, zc, xi, yb, yt = 0.03, 0.031, 0.535, 0.016, H - 0.016
loop = []
for (cx, cy, a0) in ((xi - r, yt - r, 0), (-xi + r, yt - r, 90), (-xi + r, yb + r, 180), (xi - r, yb + r, 270)):
    for a in np.radians(np.linspace(a0, a0 + 90, 5)):
        loop.append(ship(cx + r * np.cos(a), cy + r * np.sin(a), zc))
loop.append(loop[0])
seal = T.seal('seal.bulb', loop, 0.006, collection=piece('seal'), seg=10)
seal.data.materials.append(material('seal_rubber'))

# Hinge: three knuckles on the axis; the fixed leaf plate on the jamb face
hc = piece('hinge')
for k, (y0, y1) in enumerate(((0.25, 0.45), (1.05, 1.25), (1.85, 2.05))):
    kn = T.hinge('hinge.%d' % k, ship(HX, y0, HZ), ship(HX, y1, HZ), 0.018, knuckles=3, gap=0.003, collection=hc)
    pl = box('hinge.plate.%d' % k, [HX, y0, HZ - 0.018], [HX + 0.005, y1, HZ + 0.018], hc)    # on the jamb's reveal
    for o in (kn, pl): o.data.materials.append(material('bare_steel'))
landmark('hinge_axis_low', ship(HX, 0.0, HZ)); landmark('hinge_axis_high', ship(HX, H, HZ))
landmark('opening_sill', ship(0, 0, 0)); landmark('opening_head', ship(0, H, 0))
