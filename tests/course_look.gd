extends Node
## The course through the game's own camera: godot --path . res://tests/course_look.tscn -- <folder>

func _ready() -> void:
	PlayerInput.add_actions()
	var l: Node = load("res://scenes/greybox.tscn").instantiate()
	l.get_node("Player/Input").free()
	l.get_node("Player").position = Vector3(20, 0.02, -53)
	add_child(l)
	var b: Motor = l.get_node("Player")
	await get_tree().create_timer(0.5).timeout
	var presses := [[-58.6, 0.1], [-65.0, 0.1], [-72.6, 1.0], [-81.5, 1.6]]
	var held := 0.0
	var n := 0
	var shots := 0
	while b.position.z > -113.0 and n < 2400:
		await get_tree().physics_frame
		n += 1
		held -= 1.0 / 120
		b.intent.jump_held = held > 0.0
		if presses and b.position.z < presses[0][0]:
			held = presses.pop_front()[1]
			b.intent.press_jump()
		var aim := 22.6 if b.position.z < -75.0 and b.position.z > -90.0 else 20.0
		b.intent.move = Vector3(clampf((aim - b.position.x) * 0.5, -0.6, 0.6), 0, -1).normalized()
		b.intent.crouch = b.position.z < -108.0 and b.state == Motor.State.AIR and b.velocity.y < -6.0
		if n % (12 if b.state != Motor.State.GROUND else 60) == 0:
			await RenderingServer.frame_post_draw
			get_viewport().get_texture().get_image().save_png("%s/%03d.png" % [OS.get_cmdline_user_args()[0], shots])
			shots += 1
	print("%d pictures" % shots)
	get_tree().quit()
