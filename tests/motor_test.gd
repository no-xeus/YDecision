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
	var ok := ClassDB.class_exists("BodyNative")
	check(ok and ClassDB.instantiate("BodyNative").get_version() == 1, "loads and answers")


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
