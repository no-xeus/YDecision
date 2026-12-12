extends Node3D
## Film strips of the avatar moving, seen from the side:
## godot --fixed-fps 60 --path . res://tests/run_look.tscn -- <folder> [name]

## name: seconds between pictures, then [seconds, way, walk, crouch, jump]...
const SCENES := {
	start = [0.1, [0.5, Vector3.ZERO], [1.1, Vector3.FORWARD]],
	sprint = [0.05, [2.2, Vector3.FORWARD], [0.8, Vector3.FORWARD]],
	stop = [0.08, [1.6, Vector3.FORWARD], [1.2, Vector3.ZERO]],
	back = [0.08, [1.6, Vector3.FORWARD], [1.2, Vector3.BACK]],
	corner = [0.08, [1.6, Vector3.FORWARD], [1.2, Vector3.RIGHT]],
	walk = [0.1, [1.6, Vector3.FORWARD, true], [1.6, Vector3.FORWARD, true]],
	crouch = [0.1, [1.6, Vector3.FORWARD, false, true], [1.6, Vector3.FORWARD, false, true]],
	idle = [0.3, [1.5, Vector3.ZERO], [4.0, Vector3.ZERO]],
}

var _m := Motor.new()
var _he := Avatar.new()
var _cam := Camera3D.new()


func _ready() -> void:
	var g := Greybox.new()
	g.set_script(load("res://scripts/greybox.gd"))
	g._shader.code = Greybox.GRID
	add_child(g)
	for c in g.get_children():
		if c is StaticBody3D:
			c.queue_free()
	g.box(Vector3(0, -0.5, 0), Vector3(200, 1, 200), Greybox.GREY)
	_m.position = Vector3(0, 0.02, 0)
	add_child(_m)
	_he.motor = _m
	_m.add_child(_he)
	_cam.fov = 30
	add_child(_cam)
	_cam.make_current()
	_cam.physics_interpolation_mode = Node.PHYSICS_INTERPOLATION_MODE_OFF
	var args := OS.get_cmdline_user_args()
	for name: String in SCENES:
		if args.size() < 2 or args[1] == name:
			await _film(args[0] if args else "", name, SCENES[name])
	get_tree().quit()


func _film(to: String, name: String, s: Array) -> void:
	_m.position = Vector3(0, 0.02, 0)
	_m.velocity = Vector3.ZERO
	_m.intent = Intent.new()
	_m.reset_physics_interpolation()
	await get_tree().create_timer(0.6).timeout
	var shot := 0
	for part in range(1, s.size()):
		var p: Array = s[part]
		_m.intent.move = p[1]
		_m.intent.walk = p.size() > 2 and p[2]
		_m.intent.crouch = p.size() > 3 and p[3]
		var t := 0.0
		var next := 0.0
		while t < p[0]:
			await get_tree().process_frame
			t += 1.0 / 60.0
			var at := _m.get_global_transform_interpolated().origin
			_cam.look_at_from_position(at + Vector3(4.6, 1.2, -0.6), at + Vector3(0, 0.9, 0))
			if part == s.size() - 1 and t >= next and shot < 16:
				next += s[0]
				await RenderingServer.frame_post_draw
				get_viewport().get_texture().get_image().save_png("%s/%s_%02d.png" % [to, name, shot])
				shot += 1
	print(name, " ", shot)
