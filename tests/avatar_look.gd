extends Node3D
## Pictures of the avatar in a few hard poses: godot --path . res://tests/avatar_look.tscn -- <folder>

## name, pose, way the camera looks from (degrees), height it looks at, distance, hidden, shown
const SHOTS := [
	["front", {}, 0, 0.92, 3.4, [], []],
	["side", {}, 90, 0.92, 3.4, [], []],
	["back", {}, 180, 0.92, 3.4, [], []],
	["face", {}, 25, 1.64, 0.85, [], []],
	["run", "run", 60, 0.92, 3.4, [], []],
	["reach", "reach", 200, 1.2, 3.8, [], []],
	["crouch", "crouch", 50, 1.0, 3.6, [], []],
	["shirt_off", {}, 20, 0.92, 3.4, ["Shirt"], ["Skin_Shirt"]],
	["hands", {}, 35, 1.0, 1.6, [], []],
]
## bone: turned about the body's own axes, degrees: right (+X of the picture), up, back
const POSES := {
	"run": { thigh_l = Vector3(-60, 0, 0), calf_l = Vector3(80, 0, 0), thigh_r = Vector3(25, 0, 0), calf_r = Vector3(60, 0, 0),
		upperarm_l = Vector3(50, 0, -35), lowerarm_l = Vector3(-70, 0, 0), upperarm_r = Vector3(-35, 0, 35), lowerarm_r = Vector3(-70, 0, 0), spine_01 = Vector3(10, 0, 0) },
	"reach": { upperarm_l = Vector3(0, 0, 115), upperarm_r = Vector3(0, 0, -115), clavicle_l = Vector3(0, 0, 18), clavicle_r = Vector3(0, 0, -18), thigh_l = Vector3(-30, 0, 0), calf_l = Vector3(50, 0, 0) },
	"crouch": { thigh_l = Vector3(-95, 0, 0), calf_l = Vector3(120, 0, 0), foot_l = Vector3(-25, 0, 0), thigh_r = Vector3(-95, 0, 0), calf_r = Vector3(120, 0, 0), foot_r = Vector3(-25, 0, 0), spine_01 = Vector3(25, 0, 0) },
}

var _skel: Skeleton3D


func _ready() -> void:
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-40, 30, 0)
	sun.shadow_enabled = true
	add_child(sun)
	var world := WorldEnvironment.new()
	world.environment = Environment.new()
	world.environment.background_mode = Environment.BG_COLOR
	world.environment.background_color = Color(0.45, 0.48, 0.52)
	world.environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	world.environment.ambient_light_color = Color(0.75, 0.8, 0.9)
	world.environment.ambient_light_energy = 0.6
	world.environment.tonemap_mode = Environment.TONE_MAPPER_AGX
	add_child(world)
	var ground := MeshInstance3D.new()
	ground.mesh = PlaneMesh.new()
	(ground.mesh as PlaneMesh).size = Vector2(12, 12)
	add_child(ground)
	var he: Node3D = load("res://assets/avatar/avatar.glb").instantiate()
	add_child(he)
	_skel = he.find_children("*", "Skeleton3D")[0]
	var box := AABB()
	for m: MeshInstance3D in he.find_children("*", "MeshInstance3D"):
		box = box.merge(m.get_aabb())
	print("bones %d, size %s, meshes %s" % [_skel.get_bone_count(), box.size, he.find_children("*", "MeshInstance3D").map(func(m: Node) -> String: return m.name)])
	var cam := Camera3D.new()
	cam.fov = 35
	add_child(cam)
	for i in SHOTS.size():
		var s: Array = SHOTS[i]
		_skel.reset_bone_poses()
		if s[1] is String:
			_pose(POSES[s[1]])
		for m: Node3D in he.find_children("*", "MeshInstance3D"):
			m.visible = (not String(m.name).begins_with("Skin_") or m.name in s[6]) and m.name not in s[5]
		var from := Vector3.BACK.rotated(Vector3.UP, deg_to_rad(s[2]))
		cam.look_at_from_position(Vector3.UP * (s[3] + 0.1) + from * s[4], Vector3.UP * s[3])
		for j in 3:
			await RenderingServer.frame_post_draw
		get_viewport().get_texture().get_image().save_png(OS.get_cmdline_user_args()[0].path_join("a%d_%s.png" % [i, s[0]]))
	get_tree().quit()


func _pose(turns: Dictionary) -> void:
	for b in _skel.get_bone_count():   # parents come first
		var want: Variant = turns.get(_skel.get_bone_name(b))
		if want == null:
			continue
		var d: Vector3 = want * PI / 180.0
		var turn := Basis.from_euler(d)
		var rest := _skel.get_bone_global_rest(b).basis
		_skel.set_bone_pose_rotation(b, (_skel.get_bone_rest(b).basis * (rest.inverse() * turn * rest)).get_rotation_quaternion())
