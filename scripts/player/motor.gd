class_name Motor
extends CharacterBody3D
## Owns where the body is and how fast it goes. Animation follows it, never the other way round.
## The origin is between the feet. Standing on a cylinder: its flat bottom stays on kerbs and stairs.

signal jumped
signal landed(speed: float)   ## m/s downwards
signal slid
signal rolled
signal moved(what: StringName)   ## vault, climb, wall... see Traversal.move

enum State { GROUND, AIR, SLIDE, ROLL, WALL, PATH, HANG }

const TALL := 1.8
const LOW := 0.9
const RADIUS := 0.3
const STEP := 0.36            ## metres, the highest kerb or stair taken without a jump
const ONTO := 0.04            ## metres of foot on a step; with less the edge counts as a slope
const TURN_BODY := 14.0       ## how fast the body faces the way it goes, 1/s

@export var tuning: MotorTuning

var intent := Intent.new()
var state := State.AIR
var low := false              ## crouched or sliding
var traversal: Traversal
var balancing := false        ## on something narrow
var facing := 0.0             ## yaw in radians, 0 looks to -Z

var _late := 0.0              ## seconds left in which a jump still works off the ground
var _since_slide := INF
var _could_slide := true      ## crouch was let go of since the last slide
var _rolled := 0.0
var _shape := CylinderShape3D.new()
var _col := CollisionShape3D.new()


func _ready() -> void:
	if tuning == null:
		tuning = MotorTuning.new()
	traversal = Traversal.new(self)
	_shape.radius = RADIUS
	_col.shape = _shape
	add_child(_col)
	set_low(false)
	floor_snap_length = STEP
	floor_max_angle = deg_to_rad(46.0)
	floor_constant_speed = true


func flat_velocity() -> Vector3:
	return Vector3(velocity.x, 0.0, velocity.z)


func speed() -> float:
	return flat_velocity().length()


func _physics_process(dt: float) -> void:
	_late = maxf(_late - dt, 0.0)
	_since_slide += dt
	if not intent.crouch:
		_could_slide = true

	traversal.rest(dt)
	balancing = false
	if state != State.PATH and state != State.HANG and state != State.WALL:
		_try_jump()
	if state == State.AIR:
		traversal.in_air()
	match state:
		State.GROUND: _run(dt)
		State.SLIDE: _slide(dt)
		State.ROLL: _roll(dt)
		State.WALL: traversal.tick_wall(dt)
		State.AIR: _fly(dt)
		State.PATH, State.HANG:   # these put the body where it goes themselves
			if state == State.PATH:
				traversal.tick_path(dt)
			else:
				traversal.tick_hang(dt)
			intent.tick(dt)
			return
	_turn_body(dt)

	if on_feet():
		_step_up(dt)
	var falling := -velocity.y
	move_and_slide()
	_find_state(falling)
	intent.tick(dt)


func on_feet() -> bool:
	return state in [State.GROUND, State.SLIDE, State.ROLL]


func _try_jump() -> void:
	if not intent.wants_jump(tuning.jump_early):
		return
	if state == State.ROLL:
		return   # remembered until he is up
	if state == State.AIR and _late <= 0.0:
		if traversal.kick():
			intent.use_jump()
		return
	if low and not room_to_stand():
		return
	if traversal.from_ground():
		return
	intent.use_jump()
	set_low(false)
	_late = 0.0
	velocity.y = tuning.jump_speed()
	state = State.AIR
	jumped.emit()


func _run(dt: float) -> void:
	if intent.crouch and _could_slide and speed() >= tuning.slide_from:
		_begin_slide()
		_slide(dt)
		return
	if intent.crouch:
		set_low(true)
	elif low and room_to_stand():
		set_low(false)

	var v := flat_velocity()
	var want := intent.move.limit_length(1.0)
	var asked := want.length()
	if asked < 0.05:
		set_flat(v.move_toward(Vector3.ZERO, tuning.brake * dt))
		return
	var to := want / asked
	var most := tuning.top_speed
	if low:
		most = tuning.crouch_speed
	elif intent.walk:
		most = tuning.walk_speed
	var beam := traversal.beam() if not low else {}
	if beam and absf(to.dot(beam.axis)) > 0.5:   # asking to go well sideways still steps off
		balancing = true
		most = minf(most, tuning.balance_speed)
		to = (beam.axis * signf(to.dot(beam.axis)) + beam.off * tuning.balance_help).normalized()
	most *= asked

	set_flat(_steer(v, to, most, asked, dt))


## Running for a moment: where the speed v goes when asked to move towards `to`.
func _steer(v: Vector3, to: Vector3, most: float, asked: float, dt: float) -> Vector3:
	var now := v.length()
	var dir := to
	if now > 0.5:
		dir = v / now
		var off := dir.signed_angle_to(to, Vector3.UP)
		if absf(off) > deg_to_rad(tuning.reverse_angle):
			return v.move_toward(Vector3.ZERO, tuning.plant * dt)
		var quick := clampf(now / tuning.top_speed, 0.0, 1.0)
		var rate := deg_to_rad(lerpf(tuning.turn_slow, tuning.turn_fast, quick))
		var turned := clampf(off, -rate * dt, rate * dt)
		dir = dir.rotated(Vector3.UP, turned)
		if now > tuning.jog_speed:
			now = maxf(now - absf(turned) * tuning.turn_cost * quick, tuning.jog_speed)
	if now > most:
		# Coming out of a slide he keeps what he has; slowing to a walk or crouch is meant.
		var by := tuning.ease_off if most >= tuning.jog_speed * asked and not balancing else tuning.brake
		now = move_toward(now, most, by * dt)
	else:
		now = move_toward(now, most, (tuning.push_off if now < tuning.jog_speed else tuning.build_up) * dt)
	return dir * now


## Where he will be, if nothing changes: places relative to now and speeds, by the rules he runs by.
func predict(times: Array[float]) -> Array[Vector3]:
	const STEP_TIME := 0.05
	var out: Array[Vector3] = []
	var v := flat_velocity()
	var at := Vector3.ZERO
	var want := intent.move.limit_length(1.0)
	var asked := want.length()
	var most := (tuning.crouch_speed if low else (tuning.walk_speed if intent.walk else tuning.top_speed)) * asked
	if balancing:
		most = minf(most, tuning.balance_speed)
	var t := 0.0
	for until in times:
		while t < until - 0.001:
			if state == State.GROUND:
				v = _steer(v, want / asked, most, asked, STEP_TIME) if asked >= 0.05 else v.move_toward(Vector3.ZERO, tuning.brake * STEP_TIME)
			at += v * STEP_TIME
			t += STEP_TIME
		out.append(at)
		out.append(v)
	return out


func _begin_slide() -> void:
	state = State.SLIDE
	_could_slide = false
	set_low(true)
	var v := flat_velocity()
	if _since_slide > tuning.slide_rest:
		set_flat(v.normalized() * maxf(v.length(), minf(v.length() + tuning.slide_kick, tuning.slide_most)))
	slid.emit()


func _slide(dt: float) -> void:
	_since_slide = 0.0
	var v := flat_velocity()
	var n := get_floor_normal() if is_on_floor() else Vector3.UP
	v += Vector3(n.x, 0.0, n.z) * n.y * tuning.gravity_down * tuning.slide_slope * dt
	var now := maxf(v.length() - tuning.slide_grip * dt, 0.0)
	var dir := v.normalized()
	if intent.move.length() > 0.05 and now > 0.5:
		var most := deg_to_rad(tuning.slide_turn) * dt
		var off := dir.signed_angle_to(intent.move.normalized(), Vector3.UP)
		if absf(off) < deg_to_rad(tuning.reverse_angle):
			dir = dir.rotated(Vector3.UP, clampf(off, -most, most))
	set_flat(dir * minf(now, tuning.slide_most))
	if now < tuning.slide_end:
		state = State.GROUND
	elif not intent.crouch and room_to_stand():
		set_low(false)
		state = State.GROUND


func _begin_roll(with: Vector3) -> void:
	state = State.ROLL
	_rolled = 0.0
	_could_slide = false
	set_low(true)
	set_flat(with)
	rolled.emit()


func _roll(dt: float) -> void:
	_rolled += dt
	if _rolled >= tuning.roll_time:
		state = State.GROUND
		if not intent.crouch and room_to_stand():
			set_low(false)


func _fly(dt: float) -> void:
	if low and not intent.crouch and room_to_stand():
		set_low(false)
	var v := flat_velocity()
	var keep := maxf(v.length(), tuning.jog_speed)   # steering never adds to a fast jump
	set_flat((v + intent.move.limit_length(1.0) * tuning.air_steer * dt).limit_length(keep))
	var g := tuning.gravity_up if velocity.y > 0.0 else tuning.gravity_down
	velocity.y = maxf(velocity.y - g * dt, -tuning.fall_most)


func _find_state(falling: float) -> void:
	if is_on_floor() or (on_feet() and _stay_down()):
		traversal.grounded()
		if state == State.AIR or state == State.WALL:
			state = State.GROUND
			if falling > tuning.land_soft and intent.crouch and intent.crouch_age <= tuning.roll_early and speed() > 1.5:
				_begin_roll(flat_velocity() * tuning.roll_keep)
				landed.emit(falling * 0.5)
				return
			var hard := clampf(inverse_lerp(tuning.land_soft, tuning.land_hard, falling), 0.0, 1.0)
			set_flat(flat_velocity() * (1.0 - hard * tuning.land_loss))
			landed.emit(falling)
	elif on_feet():
		var careful := state == State.GROUND and low and intent.crouch
		state = State.AIR
		_late = tuning.jump_late
		if careful:
			traversal.lower()


## Puts the body on top of a low edge it is about to run into, so the speed stays.
func _step_up(dt: float) -> void:
	var ahead := flat_velocity() * dt
	if ahead.length() < 0.001:
		return
	var hit := KinematicCollision3D.new()
	if not test_move(global_transform, ahead, hit) or hit.get_normal().angle_to(Vector3.UP) <= floor_max_angle:
		return
	if test_move(global_transform, Vector3.UP * STEP):
		return
	var way := ahead.normalized()
	var nudge := maxf(hit.get_travel().length() + ONTO - ahead.length(), 0.0)
	ahead += way * nudge
	var raised := global_transform.translated(Vector3.UP * STEP)
	if test_move(raised, ahead):
		return
	var down := KinematicCollision3D.new()
	if not test_move(raised.translated(ahead), Vector3.DOWN * STEP, down):
		return
	if down.get_normal().angle_to(Vector3.UP) > floor_max_angle:
		return
	global_position += Vector3.UP * (STEP + down.get_travel().y + 0.002) + way * nudge


## Going down stairs the heel hangs on the last edge for a moment. That is no reason to fall:
## moves clear of the edge and down, if there is a floor within a step.
func _stay_down() -> bool:
	for nudge: float in [0.0, ONTO]:
		var at := global_transform
		if nudge > 0.0:
			var off := flat_velocity().normalized() * nudge
			if test_move(at, off):
				return false
			at = at.translated(off)
		var down := KinematicCollision3D.new()
		if test_move(at, Vector3.DOWN * STEP, down) and down.get_normal().angle_to(Vector3.UP) <= floor_max_angle:
			global_position = at.origin + down.get_travel()
			velocity.y = 0.0
			return true
	return false


func room_to_stand() -> bool:
	var q := PhysicsShapeQueryParameters3D.new()
	var head := CylinderShape3D.new()
	head.radius = RADIUS - 0.02
	head.height = TALL - LOW
	q.shape = head
	q.transform = Transform3D(Basis.IDENTITY, global_position + Vector3.UP * (LOW + head.height * 0.5))
	q.exclude = [get_rid()]
	q.collision_mask = collision_mask
	return get_world_3d().direct_space_state.intersect_shape(q, 1).is_empty()


func set_low(to: bool) -> void:
	low = to
	_shape.height = LOW if to else TALL
	_col.position.y = _shape.height * 0.5


func set_flat(v: Vector3) -> void:
	velocity.x = v.x
	velocity.z = v.z


func _turn_body(dt: float) -> void:
	if speed() > 0.3:
		face(flat_velocity(), dt)


func face(v: Vector3, dt: float) -> void:
	if v.length_squared() > 0.0001:
		facing = lerp_angle(facing, atan2(-v.x, -v.z), 1.0 - exp(-TURN_BODY * dt))
