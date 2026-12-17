# The toggle lever, all 23 toggles and the guarded switches' levers (msf33_piece_lever, joints sw_<control>): a bat
# handle on the study lever's own axis and length, so its pivot (the recipe origin), touch point and travel are the
# study's. Frame: the recipe's (ship axes before the dressing's rot [-90, 0, 0]): base 2 mm off the bushing, tip at
# (0, -0.0099, 0.022). The bushing and nut are the panel's and do not move with the lever, so they are not part of it.
import bmesh
BASE = np.array([0.0, 0.0, 0.002]); TIP = np.array([0.0, -0.0099, 0.022])
AX = TIP - BASE; L = float(np.linalg.norm(AX)); AX /= L
U = np.cross(AX, [1.0, 0, 0]); U /= np.linalg.norm(U); V = np.cross(AX, U)
# (fraction of the length, radius m): a 3.2 mm shank, a flare to the 5 mm bat, a rounded end
PROFILE = [(0.0, 0.0016), (0.42, 0.0016), (0.50, 0.00175), (0.84, 0.00245), (0.90, 0.0025), (0.95, 0.0022), (0.985, 0.0013)]
AROUND = 16
lever_m = material('metal')
bm = bmesh.new()
rings = []
for f, r in PROFILE:
    c = BASE + AX * L * f
    rings.append([bm.verts.new(ship(*(c + r * (np.cos(a) * U + np.sin(a) * V)))) for a in np.linspace(0, 2 * np.pi, AROUND, endpoint=False)])
for a, b in zip(rings, rings[1:]):
    for k in range(AROUND):
        bm.faces.new((a[k], a[(k + 1) % AROUND], b[(k + 1) % AROUND], b[k]))
for ring, end in ((rings[0], BASE), (rings[-1], TIP)):
    t = bm.verts.new(ship(*end))
    for k in range(AROUND): bm.faces.new((ring[k], ring[(k + 1) % AROUND], t) if end is TIP else (ring[(k + 1) % AROUND], ring[k], t))
bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
me = bpy.data.meshes.new('toggle_lever'); bm.to_mesh(me); bm.free()
for p in me.polygons: p.use_smooth = True
lever = bpy.data.objects.new('toggle_lever', me); me.materials.append(lever_m)
piece('toggle_lever').objects.link(lever)
lever['yd_joint'] = 'sw_*'          # every toggle's own joint; the lever turns about the recipe origin
landmark('lever_pivot', ship(0, 0, 0)); landmark('lever_tip', ship(*TIP))
