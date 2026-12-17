# Reach, drawn for the body resting on the seat: a bar from the nearer shoulder (hip for pedals) to every control target,
# green when the seated body reaches it harnessed, red when it does not. Context, not exported.
PL = R['placements']['on_seat']
ok_m, miss_m = material('reach_ok'), material('reach_miss')
for group, origin in (('hands', 'shoulder'), ('feet', 'hip')):
    for cid, r in PL[group].items():
        a, b = np.asarray(r[origin], float), np.asarray(r['at'], float)
        path = [ship(*(a + (b - a) * t)) for t in np.linspace(0, 1, 6)]
        o = ydb.surface.sweep('reach.' + cid, [[-0.003, -0.003], [0.003, -0.003], [0.003, 0.003], [-0.003, 0.003]], path, collection=ctx, cap=True)
        o.data.materials.append(ok_m if r['reachable'] else miss_m)
