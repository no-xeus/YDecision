extends Node3D
## godot --headless --fixed-fps 120 --path . res://tests/run.tscn
## Runs every method called test_*. Each gets an empty world and the built-in numbers.

const DT := 1.0 / 120.0

var world: Node3D
var body: Motor
var bad := 0
var checks := 0


func _ready() -> void:
	for m in get_method_list():
		if not String(m.name).begins_with("test_"):
			continue
		world = Node3D.new()
		add_child(world)
		print(String(m.name).trim_prefix("test_").replace("_", " "))
		var before := checks
		await call(m.name)
		if checks == before:
			check(false, "ran to the end")
		world.queue_free()
		await ticks(2)
	print("%d checks, %d failed" % [checks, bad])
	get_tree().quit(1 if bad or checks == 0 else 0)


func check(ok: bool, what: String) -> void:
	checks += 1
	if not ok:
		bad += 1
	print("  %s  %s" % ["ok  " if ok else "FAIL", what])


func ticks(n: int) -> void:
	for i in n:
		await get_tree().physics_frame


func seconds(s: float) -> void:
	await ticks(roundi(s / DT))


func box(middle: Vector3, size: Vector3, turned := Vector3.ZERO) -> void:
	var b := StaticBody3D.new()
	var c := CollisionShape3D.new()
	var s := BoxShape3D.new()
	s.size = size
	c.shape = s
	b.add_child(c)
	b.position = middle
	b.rotation_degrees = turned
	world.add_child(b)


func floor_() -> void:
	box(Vector3(0, -0.5, 0), Vector3(400, 1, 400))


func spawn(at := Vector3(0, 0.02, 0)) -> void:
	body = Motor.new()
	body.tuning = MotorTuning.new()
	body.position = at
	world.add_child(body)
	await ticks(12)


func run(way := Vector3.FORWARD, at_speed := 8.5) -> void:
	body.intent.move = way
	body.velocity = way * at_speed
	await ticks(3)


func test_native_extension() -> void:
	var ok := ClassDB.class_exists("MotionPlayer")
	check(ok and ClassDB.instantiate("MotionPlayer").get_version() == 3, "loads and answers")


func test_saved_numbers() -> void:
	check(load("res://tuning/motor.tres") is MotorTuning, "tuning/motor.tres opens")


func test_answers_on_the_next_tick() -> void:
	floor_()
	await spawn()
	body.intent.move = Vector3.FORWARD
	await ticks(2)   # the signal comes before the bodies move
	check(body.velocity.z < -0.2, "run: %.2f m/s" % -body.velocity.z)
	body.intent.press_jump()
	await ticks(2)
	check(body.velocity.y > 5.0, "jump: %.2f m/s up" % body.velocity.y)


func test_builds_up_and_stops() -> void:
	floor_()
	await spawn()
	body.intent.move = Vector3.FORWARD
	await seconds(0.25)
	check(body.speed() >= 5.0, "jog after 0.25 s: %.2f" % body.speed())
	await seconds(1.5)
	check(is_equal_approx(body.speed(), 8.5), "top speed after 1.75 s: %.2f" % body.speed())
	var from := body.position
	body.intent.move = Vector3.ZERO
	await seconds(0.6)
	var far := from.distance_to(body.position)
	check(body.speed() < 0.01 and far < 2.2, "stops in %.2f m" % far)


func test_turns_back() -> void:
	floor_()
	await spawn()
	await run()
	body.intent.move = Vector3.BACK
	await seconds(0.4)
	check(body.velocity.z > 3.0, "0.4 s after turning back: %.2f m/s the other way" % body.velocity.z)


func test_jump_height() -> void:
	floor_()
	await spawn()
	body.intent.press_jump()
	var top := 0.0
	for i in 100:
		await ticks(1)
		top = maxf(top, body.position.y)
	check(absf(top - 1.1) < 0.06, "%.2f m" % top)


func test_press_before_landing() -> void:
	for lead: float in [0.12, 0.25]:
		floor_()
		await spawn()
		body.position.y = 2.0
		body.velocity = Vector3.ZERO
		body.state = Motor.State.AIR
		var left := sqrt(2.0 * 2.0 / 24.0) - lead
		await seconds(left)
		body.intent.press_jump()
		var up := [0]
		body.jumped.connect(func() -> void: up[0] += 1)
		await seconds(0.5)
		check(up[0] == (1 if lead < 0.15 else 0), "%.2f s early: %s" % [lead, "jumps" if up[0] else "no jump"])
		body.queue_free()


func test_press_after_the_edge() -> void:
	box(Vector3(0, -0.5, 0), Vector3(10, 1, 10))
	for late: float in [0.07, 0.16]:
		await spawn(Vector3(0, 0.02, -3.5))
		await run()
		while body.state != Motor.State.AIR:
			await ticks(1)
		await seconds(late)
		body.intent.press_jump()
		await ticks(2)
		check((body.velocity.y > 0.0) == (late < 0.1), "%.2f s late: %s" % [late, "jumps" if body.velocity.y > 0.0 else "falls"])
		body.queue_free()


func test_keeps_its_speed() -> void:
	floor_()
	await spawn()
	await run()
	var before := body.speed()
	body.intent.press_jump()
	await seconds(0.2)
	while body.state == Motor.State.AIR:
		await ticks(1)
	check(body.speed() > before * 0.98, "jump and landing: %.2f of %.2f" % [body.speed(), before])
	body.intent.crouch = true
	await seconds(0.5)
	check(body.state == Motor.State.SLIDE and body.speed() > before * 0.88, "half a second of sliding: %.2f" % body.speed())
	body.intent.press_jump()
	await ticks(3)
	check(body.state == Motor.State.AIR and body.speed() > before * 0.85, "jump out of it: %.2f" % body.speed())


func test_hard_landing_costs() -> void:
	floor_()
	await spawn(Vector3(0, 6, 0))
	body.velocity = Vector3(0, 0, -8.5)
	body.intent.move = Vector3.FORWARD
	while body.state == Motor.State.AIR:
		await ticks(1)
	check(body.speed() < 5.0, "after 6 m down: %.2f" % body.speed())


func test_slides_under() -> void:
	floor_()
	box(Vector3(0, 2.0, -8), Vector3(6, 2, 3))
	await spawn()
	await run()
	body.intent.crouch = true
	while body.position.z > -7.5 and body.speed() > 0.5:
		await ticks(1)
	body.intent.crouch = false
	await ticks(3)
	check(body.low, "stays low under it, at %.1f" % body.position.z)
	await seconds(1.0)
	check(body.position.z < -10.0 and not body.low, "out the other side and up again, at %.1f" % body.position.z)


func test_slides_downhill() -> void:
	box(Vector3(0, 0, 0), Vector3(10, 1, 60), Vector3(-25, 0, 0))
	await spawn(Vector3(0, 10.5, 20.0))
	while body.state == Motor.State.AIR and body.position.y > -30.0:
		await ticks(1)
	var way := body.get_floor_normal()
	way = Vector3(way.x, 0, way.z).normalized()
	await run(way, 5.0)
	body.intent.crouch = true
	await seconds(1.0)
	check(body.state == Motor.State.SLIDE and body.speed() > 8.0, "gains speed: %.2f" % body.speed())


func test_stairs_and_kerbs() -> void:
	floor_()
	for i in 16:
		box(Vector3(0, 0.09 * (i + 1), -3.0 - 0.3 * i), Vector3(4, 0.18 * (i + 1), 0.3))
	box(Vector3(0, 1.44, -17.65), Vector3(4, 2.88, 20))
	await spawn()
	await run()
	var slowest := INF
	var flying := 0
	for i in 100:
		await ticks(1)
		slowest = minf(slowest, body.speed())
		flying += 1 if body.state == Motor.State.AIR else 0
	check(absf(body.position.y - 2.88) < 0.05, "up at %.2f m" % body.position.y)
	check(slowest > 7.5, "slowest %.2f m/s" % slowest)
	check(flying == 0, "%d ticks in the air" % flying)
	await run(Vector3.BACK)
	body.position = Vector3(0, 2.9, -9)
	flying = 0
	for i in 130:
		await ticks(1)
		flying += 1 if body.state == Motor.State.AIR else 0
	check(absf(body.position.y) < 0.05 and flying < 20, "down again, %d ticks in the air" % flying)


func test_high_steps_stop() -> void:
	floor_()
	box(Vector3(0, 0.3, -5), Vector3(6, 0.6, 2))
	await spawn()
	await run()
	await seconds(1.0)
	check(body.position.y < 0.05 and body.position.z > -3.8, "0.6 m is not walked up, at %.2f" % body.position.z)


func test_no_passing_through_walls() -> void:
	floor_()
	box(Vector3(0, 2, -6), Vector3(390, 4, 0.1))
	var worst := INF
	for angle: float in [0.0, 30.0, 60.0, 80.0]:
		for sliding: bool in [false, true]:
			await spawn()
			await run(Vector3.FORWARD.rotated(Vector3.UP, deg_to_rad(angle)), 14.0)
			body.intent.crouch = sliding
			for i in 150:
				body.velocity += body.intent.move * 0.5
				await ticks(1)
				worst = minf(worst, body.position.z)
			body.queue_free()
	check(worst > -5.95 + Motor.RADIUS - 0.02, "nearest %.3f, wall at -5.95" % worst)


func test_camera_stays_out_of_walls() -> void:
	floor_()
	box(Vector3(0, 3, -6), Vector3(12, 6, 0.4))
	box(Vector3(-1.2, 3, 0), Vector3(0.4, 6, 12))
	box(Vector3(1.2, 3, 0), Vector3(0.4, 6, 12))
	box(Vector3(0, 2.1, -3), Vector3(3, 0.2, 3))
	await spawn(Vector3(0, 0.02, 4))
	var cam := FollowCamera.new()
	cam.motor = body
	body.add_child(cam)
	cam.set_process(false)
	var q := PhysicsShapeQueryParameters3D.new()
	var ball := SphereShape3D.new()
	ball.radius = 0.1
	q.shape = ball
	q.exclude = [body.get_rid()]
	var inside := 0
	var dice := RandomNumberGenerator.new()
	dice.seed = 3
	var spin := Vector2.ZERO
	for i in 3000:
		if i % 60 == 0:
			spin = Vector2(dice.randf_range(-6, 6), dice.randf_range(-3, 3))
			body.intent.move = Vector3(dice.randf_range(-1, 1), 0, dice.randf_range(-1, 1)).normalized()
			body.intent.crouch = dice.randf() < 0.3
			if dice.randf() < 0.5:
				body.intent.press_jump()
		await ticks(1)
		cam.turn(spin)
		cam.follow(body.global_position, DT)
		q.transform = Transform3D(Basis.IDENTITY, cam.global_position)
		if not get_world_3d().direct_space_state.intersect_shape(q, 1).is_empty():
			inside += 1
	check(inside == 0, "%d of 3000 views inside something" % inside)


# ---------------------------------------------------------------- parkour

func hold_jump() -> void:
	body.intent.press_jump()
	body.intent.jump_held = true


## Ticks until the state is reached; -1 if it never is.
func until(s: Motor.State, most := 3.0) -> int:
	for i in roundi(most / DT):
		if body.state == s:
			return i
		await ticks(1)
	return -1


func test_vault_keeps_speed() -> void:
	for thick: float in [0.1, 0.8]:
		for angle: float in [0.0, 30.0]:
			floor_()
			box(Vector3(0, 0.5, -6), Vector3(60, 1.0, thick))
			await spawn()
			await run(Vector3.FORWARD.rotated(Vector3.UP, deg_to_rad(angle)))
			while body.position.z > -4.2:
				await ticks(1)
			body.intent.press_jump()
			var slowest := INF
			for i in 90:
				await ticks(1)
				if body.state != Motor.State.PATH:
					slowest = minf(slowest, body.speed())
			check(body.traversal.move == &"vault" and body.position.z < -7.0 and slowest > 8.3,
				"%.1f m thick, %d degrees: %s, slowest %.2f" % [thick, angle, body.traversal.move, slowest])
			body.queue_free()
			for c in world.get_children():
				c.queue_free()
			await ticks(2)


func test_heights_from_the_ground() -> void:
	var want := { 0.5: &"mount", 0.9: &"mount", 1.2: &"mount", 1.5: &"climb", 2.0: &"climb" }
	for h: float in want:
		floor_()
		box(Vector3(0, h * 0.5, -6), Vector3(6, h, 6))
		await spawn()
		await run(Vector3.FORWARD, 5.0)
		while body.position.z > -2.0:
			await ticks(1)
		body.intent.press_jump()
		await seconds(0.9)
		check(body.traversal.move == want[h] and absf(body.position.y - h) < 0.03,
			"%.1f m: %s, feet at %.2f" % [h, body.traversal.move, body.position.y])
		body.queue_free()
		for c in world.get_children():
			c.queue_free()
		await ticks(2)


func wall_to_hang_from() -> void:
	floor_()
	box(Vector3(0, 1.4, -6), Vector3(6, 2.8, 6))
	await spawn()
	body.intent.move = Vector3.FORWARD
	await seconds(0.8)


func test_hang_shimmy_and_up() -> void:
	await wall_to_hang_from()
	body.intent.press_jump()
	check(await until(Motor.State.HANG) >= 0, "a tap catches the edge at 2.8 m")
	body.intent.move = Vector3.RIGHT
	await seconds(1.0)
	var x := body.position.x
	check(x > 1.0 and absf(body.position.y - 0.85) < 0.02, "along it: %.2f m" % x)
	await seconds(4.0)
	check(body.state == Motor.State.HANG and body.position.x < 3.0, "stops at its end: %.2f" % body.position.x)
	body.intent.move = Vector3.ZERO
	body.intent.press_jump()
	await seconds(1.0)
	check(body.state == Motor.State.GROUND and absf(body.position.y - 2.8) < 0.03, "up at %.2f" % body.position.y)


func test_hold_climbs_without_stopping() -> void:
	await wall_to_hang_from()
	hold_jump()
	await seconds(1.3)
	check(absf(body.position.y - 2.8) < 0.03 and body.position.z < -3.0, "on top of 2.8 m after 1.3 s: %.2f" % body.position.y)


func test_let_go_and_kick_off() -> void:
	await wall_to_hang_from()
	body.intent.press_jump()
	await until(Motor.State.HANG)
	await seconds(0.2)
	body.intent.crouch = true
	await seconds(0.1)
	check(body.state == Motor.State.AIR, "crouch lets go")
	body.intent.crouch = false
	await seconds(1.0)
	body.intent.press_jump()
	await until(Motor.State.HANG)
	await seconds(0.2)
	body.intent.move = Vector3.BACK
	body.intent.press_jump()
	await ticks(4)
	check(body.state == Motor.State.AIR and body.velocity.z > 4.0, "jumps away: %.2f m/s" % body.velocity.z)


func test_lowers_himself() -> void:
	floor_()
	box(Vector3(0, 2, 3), Vector3(6, 4, 6))
	await spawn(Vector3(0, 4.02, 1.5))
	body.intent.crouch = true
	body.intent.move = Vector3.FORWARD
	check(await until(Motor.State.HANG) >= 0 and absf(body.position.y - 2.05) < 0.05, "crouching off an edge ends hanging, at %.2f" % body.position.y)


func test_wall_run() -> void:
	box(Vector3(0, -0.5, 0), Vector3(10, 1, 10))
	box(Vector3(0, -0.5, -18.5), Vector3(10, 1, 9))      # 9 m of nothing
	box(Vector3(1.0, 3, -8), Vector3(1, 8, 14))
	for held: bool in [false, true]:
		await spawn()
		await run()
		while body.position.z > -4.6:
			await ticks(1)
		body.intent.press_jump()
		body.intent.jump_held = held
		var slowest := INF
		var on_wall := 0
		for i in 150:
			await ticks(1)
			if body.position.y > -1.0:
				slowest = minf(slowest, body.speed())
			on_wall += 1 if body.state == Motor.State.WALL else 0
		if held:
			check(on_wall > 60 and body.position.y > -0.05 and slowest > 7.0, "over a 9 m gap: %.2f s on the wall, slowest %.2f" % [on_wall * DT, slowest])
		else:
			check(on_wall == 0 and body.position.y < -1.0, "a plain jump falls short")
		body.queue_free()


func test_kick_off_a_wall_run() -> void:
	floor_()
	box(Vector3(1.0, 3, -20), Vector3(1, 6, 50))
	await spawn()
	await run()
	hold_jump()
	await until(Motor.State.WALL)
	await seconds(0.3)
	var before := body.speed()
	body.intent.press_jump()
	await ticks(3)
	check(body.velocity.x < -3.0 and body.velocity.y > 5.0 and body.speed() > before * 0.97, "%.2f sideways, %.2f of %.2f kept" % [body.velocity.x, body.speed(), before])
	body.intent.move = Vector3.FORWARD
	await seconds(0.25)
	check(body.state != Motor.State.WALL, "does not stick to the same wall again")


func test_kicks_up_between_walls() -> void:
	floor_()
	box(Vector3(-1.85, 4, 0), Vector3(1, 8, 6))
	box(Vector3(2.85, 2.3, 0), Vector3(3, 4.6, 6))
	await spawn(Vector3(-0.9, 0.02, 0))
	body.intent.move = Vector3.LEFT
	body.intent.press_jump()
	var kicks := [0]
	body.moved.connect(func(w: StringName) -> void: kicks[0] += 1 if w == &"kick" else 0)
	await seconds(0.2)
	var side := 1.0
	for i in 200:
		await ticks(1)
		# pressed on reaching a wall, as a player would
		if body.state == Motor.State.AIR and body.position.x * side < -0.85:
			body.intent.move = Vector3.RIGHT * side
			body.intent.press_jump()
			side = -side
		if body.position.y > 4.55:
			body.intent.move = Vector3.ZERO
	check(kicks[0] >= 2 and absf(body.position.y - 4.6) < 0.05, "%d kicks, feet at %.2f" % [kicks[0], body.position.y])


func test_beam() -> void:
	box(Vector3(0, -0.1, -8), Vector3(0.2, 0.2, 20))
	await spawn(Vector3(0.1, 0.02, 1))
	body.intent.move = Vector3(0.35, 0, -1).normalized()   # badly aimed
	var worst := 0.0
	for i in 400:
		await ticks(1)
		worst = maxf(worst, absf(body.position.x))
	check(body.position.y > -0.05 and worst < 0.25, "kept on it, at most %.2f m off the middle" % worst)
	check(body.balancing and body.speed() < 4.6, "carefully: %.2f m/s" % body.speed())
	body.intent.move = Vector3.RIGHT
	await seconds(0.8)
	check(body.position.y < -0.5, "stepping off on purpose works")


func test_corner_is_no_beam() -> void:
	box(Vector3(-5, -0.5, 5), Vector3(10, 1, 10))
	for at: Vector3 in [Vector3(-0.1, 0.02, 0.1), Vector3(-0.1, 0.02, 3), Vector3(-3, 0.02, 3)]:
		await spawn(at)
		check(body.traversal.beam().is_empty(), "%s" % at)
		body.queue_free()


func test_roll() -> void:
	floor_()
	for timed: bool in [false, true]:
		await spawn(Vector3(0, 4.5, 0))
		body.velocity = Vector3(0, 0, -8)
		body.intent.move = Vector3.FORWARD
		while body.position.y > 2.0:
			await ticks(1)
		body.intent.crouch = timed
		while body.state == Motor.State.AIR:
			await ticks(1)
		body.intent.crouch = false
		await ticks(1)
		var kept := body.speed()
		check((body.state == Motor.State.ROLL) == timed and (kept > 7.0) == timed, "%s: %.2f m/s kept" % ["roll" if timed else "flat landing", kept])
		await seconds(0.7)
		check(body.state == Motor.State.GROUND and not body.low, "on his feet again")
		body.queue_free()


func test_never_inside_anything() -> void:
	floor_()
	var dice := RandomNumberGenerator.new()
	dice.seed = 11
	for i in 70:
		var s := Vector3(dice.randf_range(0.2, 4), dice.randf_range(0.4, 5), dice.randf_range(0.2, 4))
		box(Vector3(dice.randf_range(-14, 14), s.y * 0.5 + (dice.randf_range(0, 2) if i % 4 == 0 else 0.0), dice.randf_range(-14, 14)), s, Vector3(0, dice.randf_range(0, 90), 0))
	for side: float in [-1.0, 1.0]:
		box(Vector3(side * 16, 10, 0), Vector3(1, 20, 34))
		box(Vector3(0, 10, side * 16), Vector3(34, 20, 1))
	await spawn(Vector3(0, 7, 0))
	var made := {}
	body.moved.connect(func(w: StringName) -> void: made[w] = made.get(w, 0) + 1)
	var inside := 0
	var out := 0
	for i in 24000:
		if i % 50 == 0:
			body.intent.move = Vector3.FORWARD.rotated(Vector3.UP, dice.randf() * TAU) if dice.randf() < 0.5 else body.intent.move
			body.intent.crouch = dice.randf() < 0.15
			body.intent.jump_held = dice.randf() < 0.6
			if dice.randf() < 0.6:
				body.intent.press_jump()
		await ticks(1)
		# 3 cm of the body may touch
		var q := PhysicsShapeQueryParameters3D.new()
		var c := CylinderShape3D.new()
		c.radius = Motor.RADIUS - 0.03
		c.height = (Motor.LOW if body.low else Motor.TALL) - 0.06
		q.shape = c
		q.transform.origin = body.global_position + Vector3.UP * (c.height * 0.5 + 0.03)
		q.exclude = [body.get_rid()]
		if not get_world_3d().direct_space_state.intersect_shape(q, 1).is_empty():
			inside += 1
		out += 1 if absf(body.position.x) > 15.6 or absf(body.position.z) > 15.6 or body.position.y < -0.1 else 0
	check(inside == 0 and out == 0, "200 s of random play: %d ticks inside, %d outside, moves %s" % [inside, out, made])


func test_the_course() -> void:
	var level := Greybox.new()
	world.add_child(level)
	await spawn(Vector3(20, 0.02, -53))
	var made: Array[StringName] = []
	body.moved.connect(func(w: StringName) -> void: made.append(w))
	body.rolled.connect(func() -> void: made.append(&"roll"))
	body.intent.move = Vector3.FORWARD
	# z at which the jump key goes down, and how long it is held
	var presses := [[-58.6, 0.1], [-65.0, 0.1], [-72.6, 1.0], [-81.5, 1.6]]
	var held := 0.0
	var time := 0.0
	var balanced := false
	while body.position.z > -113.0 and time < 25.0:
		await ticks(1)
		time += DT
		held -= DT
		body.intent.jump_held = held > 0.0
		if presses and body.position.z < presses[0][0]:
			held = presses.pop_front()[1]
			body.intent.press_jump()
		# towards the wall that is run on, then back to the middle for the beam
		var aim := 22.6 if body.position.z < -75.0 and body.position.z > -90.0 else 20.0
		body.intent.move = Vector3(clampf((aim - body.position.x) * 0.5, -0.6, 0.6), 0, -1).normalized()
		body.intent.crouch = body.position.z < -108.0 and body.state == Motor.State.AIR and body.velocity.y < -6.0
		balanced = balanced or body.balancing
	check(made.has(&"vault") and made.has(&"climb") and made.has(&"wall") and made.has(&"roll") and balanced, "moves: %s, beam %s" % [made, balanced])
	check(time < 13.0, "60 m in %.1f s, at %s" % [time, body.position.snappedf(0.1)])


# ---------------------------------------------------------------- the body

## Runs him through a list of [seconds, way] and measures the planted feet and the hips.
func watch(parts: Array) -> Dictionary:
	floor_()
	await spawn()
	var he := Avatar.new()
	he.motor = body
	body.add_child(he)
	he.set_process(false)
	var slid := 0.0
	var down := 0.0
	var low := INF
	var high := -INF
	var below := 0.0
	var was := [Vector3.ZERO, Vector3.ZERO]
	var held := [false, false]
	for part: Array in parts:
		body.intent.move = part[1]
		for i in roundi(part[0] / DT):
			await ticks(1)
			he.follow(body.global_position, DT)
			var hips := (he._skel.global_transform * he._skel.get_bone_global_pose(he._at[0])).origin.y
			low = minf(low, hips)
			high = maxf(high, hips)
			for s in 2:
				var ball := (he._skel.global_transform * he._skel.get_bone_global_pose(he._at[17 + s * 4])).origin
				below = minf(below, ball.y)
				if held[s] and he.player.is_foot_held(s):
					slid += Vector2(ball.x - was[s].x, ball.z - was[s].z).length()
					down += DT
				held[s] = he.player.is_foot_held(s)
				was[s] = ball
	return { slide = slid / maxf(down, 0.001), down = down, low = low, high = high, below = below }


func test_body_runs_on_the_ground() -> void:
	var r: Dictionary = await watch([[0.3, Vector3.ZERO], [2.5, Vector3.FORWARD], [1.5, Vector3.RIGHT], [1.5, Vector3.LEFT], [1.0, Vector3.ZERO]])
	check(r.down > 1.0 and r.slide < 0.3, "planted feet slide %.2f m/s" % r.slide)
	check(r.low > 0.7 and r.high < 1.1, "hips between %.2f and %.2f m" % [r.low, r.high])
	check(r.below > -0.06, "deepest a foot goes: %.3f m" % r.below)


func test_prediction_is_what_happens() -> void:
	floor_()
	await spawn()
	await run(Vector3.FORWARD, 5.0)
	body.intent.move = Vector3.RIGHT
	var times: Array[float] = [0.4]
	var said := body.predict(times)[0]
	var from := body.position
	await seconds(0.4)
	var off := (body.position - from - said).length()
	check(off < 0.35, "%.2f m off after 0.4 s of turning" % off)


func test_search_is_quick() -> void:
	var p: RefCounted = ClassDB.instantiate("MotionPlayer")
	check(p.load("res://assets/motion/moves.bin"), "%d moments" % p.get_frames())
	var ahead := PackedFloat32Array([0, 1, 0, 2, 0, 3.5, 0, 1, 0, 1, 0, 1])
	var t := Time.get_ticks_usec()
	for i in 200:
		p.tick(ahead, 1, DT, 1.0, true)
	var each := (Time.get_ticks_usec() - t) / 200.0
	check(each < 2000.0, "%.0f microseconds a search" % each)
