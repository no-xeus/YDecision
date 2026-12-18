# The two hosts of the one door core (010_core.py). Each gives the opening its jambs, head, sill and the stop the seal
# bears on (z 0.037..0.08 in the core frame), and offers a `door` socket at the core origin facing -z.
#   portal: between workshop wall modules (asset/recipes/wall_module.json: 4 m, y 0..3.03, z +-0.16, mounts at x +-2):
#           1.5 m wide on their 0.5 m grid, the same height and depth, mounts `left`/`right` at x -+0.75.
#   bulkhead: closes a hull_section (ring r 1.68, `fore` at z -1.5): a 40 mm plate, a coaming round the opening, the
#           core origin at y -1.2 over a deck at y -1.45 (inferred: hull_section has no deck), so a 0.25 m sill.
STOP = (0.037, 0.08)


def stops(coll, dy=0.0):
    out = [box('%s.stop_l' % coll.name, [-W / 2, dy, STOP[0]], [-W / 2 + 0.03, H + dy, STOP[1]], coll),
           box('%s.stop_r' % coll.name, [W / 2 - 0.03, dy, STOP[0]], [W / 2, H + dy, STOP[1]], coll),
           box('%s.stop_t' % coll.name, [-W / 2 + 0.03, H - 0.03 + dy, STOP[0]], [W / 2 - 0.03, H + dy, STOP[1]], coll),
           box('%s.stop_b' % coll.name, [-W / 2 + 0.03, dy, STOP[0]], [W / 2 - 0.03, 0.012 + dy, STOP[1]], coll)]
    return out


# Portal
pc = piece('portal')
WALL_H, WALL_D, UNIT = 3.03, 0.16, 0.75
parts = [box('portal.jamb_l', [-UNIT, 0, -WALL_D], [-W / 2, WALL_H, WALL_D], pc),
         box('portal.jamb_r', [W / 2, 0, -WALL_D], [UNIT, WALL_H, WALL_D], pc),
         box('portal.head', [-W / 2, H, -WALL_D], [W / 2, WALL_H, WALL_D], pc)]
parts += stops(pc)
for o in parts: o.data.materials.append(material('frame_paint'))
sill = box('portal.sill', [-UNIT, -0.008, -WALL_D], [UNIT, 0.0, WALL_D], pc)               # flush tread plate, under the jambs
sill.data.materials.append(material('bare_steel'))
portal = T.union(parts + [sill], 'portal')

# Bulkhead
bc = piece('bulkhead')
DY, DECK, R = -1.2, -1.45, 1.68
CX, CTOP = W / 2 + 0.10, H + DY + 0.10                     # coaming outer edge
ang = np.linspace(0, 2 * np.pi, 96, endpoint=False)
outer = [ship(R * np.cos(a), R * np.sin(a), 0) for a in ang]
inner = []
for a in ang:                                              # the coaming's outer rectangle, by the same angles
    c, s_ = np.cos(a), np.sin(a)
    t = min([v for v in ((CX / abs(c)) if abs(c) > 1e-9 else 1e9, ((CTOP / s_) if s_ > 1e-9 else ((DECK / s_) if s_ < -1e-9 else 1e9)))])
    inner.append(ship(c * t, s_ * t, 0))
plate = S.grid_mesh('bulkhead.plate', np.array([outer, inner]), closed=True, collection=bc)
T.shell(plate, 0.04, offset=0.0)
plate.data.materials.append(material('hull_paint'))
co = [box('bulkhead.coaming_l', [-CX, DECK, -0.06], [-W / 2, CTOP, STOP[1]], bc),
      box('bulkhead.coaming_r', [W / 2, DECK, -0.06], [CX, CTOP, STOP[1]], bc),
      box('bulkhead.coaming_t', [-W / 2, H + DY, -0.06], [W / 2, CTOP, STOP[1]], bc),
      box('bulkhead.coaming_b', [-W / 2, DECK, -0.06], [W / 2, DY, STOP[1]], bc)]
co += stops(bc, DY)
for o in co: o.data.materials.append(material('frame_paint'))
bulkhead = T.union([plate] + co, 'bulkhead')
landmark('bulkhead_deck', ship(0, DECK, -0.06)); landmark('bulkhead_sill', ship(0, DY, -0.06))
