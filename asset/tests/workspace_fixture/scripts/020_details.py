T = ydb.topo
pod = bpy.data.objects['pod.shell']
# a groove round a top access panel (polygon in the top view: Blender x, y), only on upward faces
T.panel_gap(pod, [[-0.06, -0.25], [0.06, -0.25], [0.06, 0.05], [-0.06, 0.05]], view='top', gap=0.006, depth=0.004, facing=(0, 0, 1))
door = T.hatch(pod, [[0.08, -0.15], [0.19, -0.15], [0.19, 0.15], [0.08, 0.15]], view='top', gap=0.004, facing=(1, 0, 0.3), thickness=0.006, name='pod.hatch')
for c in list(door.users_collection): c.objects.unlink(door)
piece('hatch').objects.link(door)
door['yd_joint'] = 'hatch_hinge'
