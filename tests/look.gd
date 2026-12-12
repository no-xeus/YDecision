extends Node
## Pictures of the greybox and its frame rate:
## godot --path . --disable-vsync res://tests/look.tscn -- <folder>

## name, feet, yaw in degrees, seconds of running, jump at, slide at
const SHOTS := [
	["start", Vector3(0, 0.1, 6), 0.0, 0.0, -1.0, -1.0],
	["run", Vector3(0, 0.1, 6), 0.0, 1.9, -1.0, -1.0],
	["slide", Vector3(0, 0.1, -8), 0.0, 1.25, -1.0, 0.9],
	["passage", Vector3(0, 0.1, -64), 0.0, 1.2, -1.0, -1.0],
	["stairs", Vector3(-14, 0.1, 5), 0.0, 1.0, -1.0, -1.0],
	["roof_jump", Vector3(-14, 3.1, -8), 0.0, 1.45, 1.2, -1.0],
	["turn", Vector3(0, 0.1, 6), 0.0, 1.5, -1.0, -1.0],
	["wall_behind", Vector3(-22.5, 0.1, -3), -90.0, 0.0, -1.0, -1.0],
	["ramp_down", Vector3(14, 6.1, -30), 0.0, 1.5, -1.0, 1.1],
]


func _ready() -> void:
	PlayerInput.add_actions()   # the panel listens for its key
	var args := OS.get_cmdline_user_args()
	var to := args[0] if args else "user://"
	var level: Node = load("res://scenes/greybox.tscn").instantiate()
	level.get_node("Player/Input").free()
	add_child(level)
	var m: Motor = level.get_node("Player")
	var cam: FollowCamera = m.get_node("Camera")
	var frames := 0
	var began := 0
	var longest := 0
	for i in SHOTS.size():
		var s: Array = SHOTS[i]
		m.global_position = s[1]
		m.velocity = Vector3.ZERO
		m.intent = Intent.new()
		m.reset_physics_interpolation()
		cam.yaw = deg_to_rad(s[2])
		await get_tree().create_timer(0.5).timeout
		var way := Vector3.FORWARD.rotated(Vector3.UP, cam.yaw)
		var t0 := Time.get_ticks_usec()
		var last := t0
		var pressed := false
		while (Time.get_ticks_usec() - t0) / 1e6 < s[3]:
			var t := (Time.get_ticks_usec() - t0) / 1e6
			m.intent.move = way
			if s[0] == "turn" and t > 1.35:
				m.intent.move = Vector3.RIGHT
			if s[4] >= 0.0 and t >= s[4] and not pressed:
				pressed = true
				m.intent.press_jump()
			m.intent.crouch = s[5] >= 0.0 and t >= s[5]
			await get_tree().process_frame
			var now := Time.get_ticks_usec()
			longest = maxi(longest, now - last)
			began += now - last
			last = now
			frames += 1
		await RenderingServer.frame_post_draw
		get_viewport().get_texture().get_image().save_png(to.path_join("%d_%s.png" % [i, s[0]]))
		print("%s: %.1f m/s at %s" % [s[0], m.speed(), m.global_position.snappedf(0.1)])
	print("%.0f fps on average, longest frame %.1f ms" % [frames / (began / 1e6), longest / 1000.0])
	get_tree().quit()
