# Windscreen, canopy, frame. The canopy's z extent and heights come from the side reference landmarks, its width from
# the top reference (canopy_port/starboard); the bow between windscreen (fixed) and canopy (opens about the study's
# canopy_hinge at its aft end) is the side view's frame bow.
S, T = ydb.surface, ydb.topo
BOW_Z = float(LM[('side', 'canopy_bow')][0])
HALF = float((LM[('top', 'canopy_starboard')][0] - LM[('top', 'canopy_port')][0]) / 2)
def half_c(z): return float(np.interp(z, [WS_Z, BOW_Z, -3.7, AFT_Z], [0.55 * HALF, 0.95 * HALF, HALF, 0.70 * HALF]))
def crown(z):
    # the glazing crown: the side silhouette, smoothed between the landmarks
    zs = [WS_Z, BOW_Z, LM[('side', 'canopy_peak')][0], AFT_Z]
    ys = [WS_Y + 0.02, LM[('side', 'canopy_bow')][1], LM[('side', 'canopy_peak')][1], AFT_Y]
    return float(np.interp(z, zs, ys))

def glass_section(z, inset=0.0):
    h, ys, yt = half_c(z) - inset, sill_y(z), crown(z) - inset
    return S.Section([[h, ys], [0.92 * h, ys + 0.45 * (yt - ys)], [0.62 * h, ys + 0.85 * (yt - ys)], [0, yt]], station=-z)

def glazing(name, z0, z1):
    zs = list(np.linspace(z0, z1, 9))
    g = S.loft(name, [glass_section(z) for z in zs], span_samples=8, between=2, mirror_x=True, collection=piece(name.split('.')[0]))
    T.shell(g, 0.010)
    g.data.materials.append(material('glass'))
    return g

GAP = 0.004
wind = glazing('windscreen.glass', WS_Z + 0.03, BOW_Z - GAP)
hood = glazing('canopy.glass', BOW_Z + 0.04, AFT_Z - 0.03)
hood['yd_joint'] = 'canopy_hinge'

def arch(z, name, coll, w=0.05, d=0.035):
    sec = glass_section(z)
    keys = np.vstack([sec.p * [-1, 1, 1], sec.p[::-1][1:]])           # port sill -> crown -> starboard sill
    pts = S.curve(keys, np.zeros(len(keys)), 8)
    path = [ship(p[0], p[1], -p[2]) for p in pts]
    o = S.sweep(name, [[-w / 2, 0], [w / 2, 0], [w / 2, d], [-w / 2, d]], path, collection=piece(coll), cap=True)
    o.data.materials.append(material('frame'))
    return o

arch(WS_Z + 0.02, 'frame.windscreen_base', 'frame')
arch(BOW_Z, 'frame.bow', 'frame')
aft = arch(AFT_Z - 0.01, 'canopy.aft_bow', 'canopy'); aft['yd_joint'] = 'canopy_hinge'
for s, side in ((1, 'starboard'), (-1, 'port')):
    rail = [ship(s * half_c(z), sill_y(z), z) for z in np.linspace(WS_Z, AFT_Z, 14)]
    o = S.sweep('frame.sill_' + side, [[-0.025, 0], [0.025, 0], [0.025, 0.03], [-0.025, 0.03]], rail, collection=piece('frame'), cap=True)
    o.data.materials.append(material('frame'))

landmark('windscreen_base', (0, crown(WS_Z), WS_Z))
landmark('canopy_bow', (0, crown(BOW_Z), BOW_Z))
landmark('canopy_peak', (0, crown(float(LM[('side', 'canopy_peak')][0])), float(LM[('side', 'canopy_peak')][0])))
landmark('canopy_aft', (0, crown(AFT_Z), AFT_Z))
landmark('canopy_port', (-HALF, crown(-4.56), -4.56)); landmark('canopy_starboard', (HALF, crown(-4.56), -4.56))
DZ = float(LM[('side', 'dorsal_start')][0]); landmark('dorsal_start', (0, at('top', DZ), DZ))
landmark('design_eye', (0, 0.93, -3.98))
