class_name Traversal
extends RefCounted
## Getting over, onto and along things, read from the bare geometry: nothing has to be marked in a level.
## Looks for edges ahead, lists what could be done with each, takes the best whose way is free.
##
##   vault   over something thin and low, speed kept      wall run   along a wall, in the air
##   mount   onto something low, most of the speed kept   kick       off a wall, also up between two
##   climb   onto something high                          hang       from an edge; A / D along it

const REACH_STEP := 0.08      ## metres between the rays that look for edges
const LOW_EDGE := 1.25        ## edge above the feet up to which he goes over or onto it in stride
const HIGH_EDGE := 2.1        ## and up to which he climbs it from the ground
const HANG := 1.95            ## edge above the feet, hanging
const CATCH_FROM := 1.7       ## lower than this, in the air, he climbs on at once
const CATCH_TO := 2.15
const OFF := Motor.RADIUS + 0.03   ## middle of the body from a wall
const THICKEST := 1.2         ## metres, furthest to vault across
const FASTEST_CATCH := 16.0   ## m/s of falling that the hands can still stop
const AGAIN := 0.35           ## seconds before an edge let go of is caught again
const KICK_ROOM := 0.8        ## metres above the ground for a kick, so it doesn't eat an early jump press

var move := &""               ## last one made: vault, mount, climb, hang, drop, wall, kick
var normal := Vector3.ZERO    ## of the wall in use, flat
var edge := Vector3.ZERO      ## where the hands belong

var _m: Motor
var _rest := 0.0
var _points: Array[Vector3] = []
var _times: Array[float] = []
var _t := 0.0
var _leg := 0
var _way := Vector3.ZERO
var _leave := 0.0             ## m/s at the end of a path
var _to_hang := false
var _hung := 0.0
var _ran := 0.0
var _used := Vector3.ZERO     ## normal of the last wall run on or kicked, until the ground
var _late := 0.0              ## seconds left to kick off a wall just run past the end of


func _init(m: Motor) -> void:
	_m = m


func grounded() -> void:
	_used = Vector3.ZERO
	_late = 0.0


func rest(dt: float) -> void:
	_rest = maxf(_rest - dt, 0.0)
	_late = maxf(_late - dt, 0.0)


# ---------------------------------------------------------------- deciding

## Jump was pressed on the ground. False: nothing here, jump.
func from_ground() -> bool:
	var reach := 0.45 + _m.speed() * _m.tuning.vault_reach
	return _take(reach, Motor.STEP, HIGH_EDGE, true)


## Each tick in the air. Pushing towards an edge is enough; no press needed.
func in_air() -> bool:
	if _rest > 0.0 or _m.intent.crouch:
		return false
	if _m.velocity.y > -FASTEST_CATCH and _take(0.3 + _m.speed() * 0.03, 0.05, CATCH_TO, false):
		return true
	return _begin_wall()


func _take(reach: float, low: float, high: float, ground: bool) -> bool:
	var want := _m.intent.move
	if want.length() < 0.3:
		return false
	want = want.normalized()
	var ways: Array[Vector3] = [want]
	var v := _m.flat_velocity()
	if v.length() > 2.0 and v.normalized().dot(want) > 0.5:
		ways.append(v.normalized())
	var best := {}
	for way in ways:
		for e: Dictionary in _edges(way, reach, low, high):
			var plan := _plan(e, way, ground)
			if plan and (best.is_empty() or plan.score < best.score):
				best = plan
	if best.is_empty():
		return false
	_start(best)
	return true


## What to do with an edge: the first that fits and has a free way. Lower score is better.
func _plan(e: Dictionary, way: Vector3, ground: bool) -> Dictionary:
	var t := _m.tuning
	var up: float = e.at.y - _m.global_position.y
	var into: Vector3 = -e.normal
	var speed := _m.speed()
	var score: float = e.far + up * 0.5 + (1.0 - way.dot(into))
	if up <= LOW_EDGE:
		var go := way if way.dot(into) > 0.8 else into
		var lean := go.dot(into)
		var a: Vector3 = _level(e.at - go * ((OFF - 0.01) / lean), e.at.y + 0.03)
		var kept := maxf(speed, t.vault_least)
		if speed >= t.vault_from and e.thick <= THICKEST and e.beyond > 0.4:
			var b: Vector3 = a + go * ((e.thick + 2.0 * OFF) / lean)
			if _free([_m.global_position, a, b]):
				return _path(&"vault", e, go, [a, b], t.vault_rise, kept, score)
		var on: Vector3 = a + go * ((OFF + minf(e.thick * 0.5, 0.35)) / lean)
		if _free([_m.global_position, a, on]):
			return _path(&"mount", e, go, [a, on], t.vault_rise, maxf(speed * t.mount_keep, 3.0), score)
		return {}
	if not ground and up >= CATCH_FROM:
		var at := _hang_at(e.at, e.normal)
		if _fits(at, Motor.TALL):
			return { move = &"hang", edge = e.at, normal = e.normal, score = score, at = at }
	var a := _level(e.at + e.normal * OFF, e.at.y + 0.03)
	var on: Vector3 = a + into * (OFF + minf(e.thick * 0.5, 0.35))
	if _free([_m.global_position, a, on]):
		return _path(&"climb", e, into, [a, on], t.climb_rise, t.climb_leave, score)
	return {}


func _path(what: StringName, e: Dictionary, way: Vector3, points: Array, rise: float, leave: float, score: float) -> Dictionary:
	return { move = what, edge = e.at, normal = e.normal, way = way, points = points, rise = rise, leave = leave, score = score }


func _start(p: Dictionary) -> void:
	move = p.move
	edge = p.edge
	normal = p.normal
	_m.intent.use_jump()
	if move == &"hang":
		_begin_hang()
	else:
		_way = p.way
		_leave = p.leave
		_follow(p.points, p.rise, maxf(_m.speed(), p.leave))
	_m.moved.emit(move)


# ---------------------------------------------------------------- along a path that is known to be free

func _follow(points: Array, rise: float, pace: float) -> void:
	_points = [_m.global_position]
	_times = []
	for p: Vector3 in points:
		var by: Vector3 = p - _points[-1]
		_points.append(p)
		_times.append(maxf(maxf(Vector2(by.x, by.z).length() / pace, absf(by.y) / rise), 0.01))
	_leg = 0
	_t = 0.0
	_to_hang = false
	_m.state = Motor.State.PATH
	_m.set_low(true)


func tick_path(dt: float) -> void:
	var was := _m.global_position
	_t += dt
	while _t >= _times[_leg]:
		if _leg == _times.size() - 1:
			_m.global_position = _points[-1]
			_end_path()
			return
		_t -= _times[_leg]
		_leg += 1
	var u := _t / _times[_leg]
	var at := _points[_leg].lerp(_points[_leg + 1], u)
	at.y = lerpf(_points[_leg].y, _points[_leg + 1].y, sin(u * PI * 0.5))
	_m.global_position = at
	_m.velocity = (at - was) / dt
	_m.face(_way, dt)


func _end_path() -> void:
	if _to_hang:
		_begin_hang()
		return
	_m.velocity = _way * _leave
	if _m.intent.move.length() < 0.1 and move != &"vault":
		_m.velocity = Vector3.ZERO
	_m.state = Motor.State.AIR if move == &"vault" else Motor.State.GROUND
	if not _m.intent.crouch and _m.room_to_stand():
		_m.set_low(false)


# ---------------------------------------------------------------- hanging

func _hang_at(top: Vector3, n: Vector3) -> Vector3:
	return _level(top + n * OFF, top.y - HANG)


func _begin_hang() -> void:
	move = &"hang"
	_hung = 0.0
	_used = Vector3.ZERO
	_m.set_low(false)
	_m.velocity = Vector3.ZERO
	_m.state = Motor.State.HANG


func tick_hang(dt: float) -> void:
	_hung += dt
	var intent := _m.intent
	var at := _hang_at(edge, normal)
	var left := _m.global_position.distance_to(at)
	var was := _m.global_position
	if left > 0.01:
		_m.global_position = was.move_toward(at, maxf(left * 12.0, 1.5) * dt)
	_m.face(-normal, dt)

	if intent.crouch and intent.crouch_age < _hung:
		_let_go()
		return
	if intent.wants_jump(_m.tuning.jump_early) or (intent.jump_held and left < 0.15):
		if intent.move.dot(normal) > 0.4:
			intent.use_jump()
			_kick_from(normal)
			return
		if _pull_up():
			return
	if left < 0.1:
		var side := Vector3.UP.cross(normal)
		var by := intent.move.dot(side)
		if absf(by) > 0.3:
			_shimmy(side * signf(by), dt)
	_m.velocity = (_m.global_position - was) / dt


func _shimmy(along: Vector3, dt: float) -> void:
	var next := _edge_near(edge + along * _m.tuning.shimmy_speed * dt)
	# The leading hand needs something to hold as well.
	if next.is_empty() or _edge_near(edge + along * 0.25).is_empty():
		return
	var at := _hang_at(next.at, next.normal)
	if _fits(at, Motor.TALL):
		edge = next.at
		normal = next.normal
		_m.global_position = at


func _edge_near(p: Vector3) -> Dictionary:
	var wall := _ray(_level(p + normal * 0.4, p.y - 0.1), -normal * 0.7)
	if wall.is_empty() or absf(wall.normal.y) > 0.5:
		return {}
	var n := _flat(wall.normal)
	var top := _ray(_level(wall.position - n * 0.06, p.y + 0.15), Vector3.DOWN * 0.3)
	if top.is_empty() or top.normal.y < 0.8:
		return {}
	return { at = _level(wall.position, top.position.y), normal = n }


func _pull_up() -> bool:
	var a := _level(edge + normal * OFF, edge.y + 0.03)
	var on := a - normal * (OFF + 0.35)
	for p: Vector3 in [on, a - normal * (OFF + 0.05)]:
		if _free([_m.global_position, a, p]):
			_m.intent.use_jump()
			move = &"climb"
			_way = -normal
			_leave = _m.tuning.climb_leave
			_follow([a, p], _m.tuning.climb_rise, _leave)
			_m.moved.emit(move)
			return true
	return false


func _let_go() -> void:
	_rest = AGAIN
	_m.velocity = Vector3.ZERO
	_m.state = Motor.State.AIR


## Crouching off an edge: lets himself down to hang from it.
func lower() -> bool:
	var back := -_m.flat_velocity().normalized()
	if back == Vector3.ZERO or _rest > 0.0:
		return false
	for e: Dictionary in _edges(back, 0.4, -0.5, 0.1):
		var at := _hang_at(e.at, e.normal)
		var out := _level(at, _m.global_position.y)
		if _fits(at, Motor.TALL) and _free([_m.global_position, out, at]):
			move = &"drop"
			edge = e.at
			normal = e.normal
			_way = -normal
			_follow([out, at], _m.tuning.climb_rise * 1.5, 3.0)
			_to_hang = true
			_m.moved.emit(move)
			return true
	return false


# ---------------------------------------------------------------- walls

func _begin_wall() -> bool:
	var t := _m.tuning
	var v := _m.flat_velocity()
	if v.length() < t.wall_from or _m.velocity.y < -6.0:
		return false
	var way := v.normalized()
	for side: float in [-1.0, 1.0]:
		var out := way.cross(Vector3.UP) * side
		var n := _wall(out, Motor.RADIUS + 0.4)
		if n == Vector3.ZERO:
			n = _wall((out + way).normalized(), Motor.RADIUS + 0.4)
		if n == Vector3.ZERO or n.dot(_used) > 0.95:
			continue
		var along := (way - n * way.dot(n))
		if along.length() < 0.64:   # more than 50 degrees into the wall is a bump
			continue
		along = along.normalized()
		if _m.intent.move.dot(along) < 0.3 or not (_m.intent.jump_held or _m.intent.move.dot(n) < -0.1):
			continue
		normal = n
		_used = n
		_ran = 0.0
		_way = along
		move = &"wall"
		_m.set_flat(along * v.length())
		_m.velocity.y = maxf(_m.velocity.y, t.wall_lift)
		_m.state = Motor.State.WALL
		_m.moved.emit(move)
		return true
	return false


## Sets the velocity; the motor moves. False when the run is over.
func tick_wall(dt: float) -> bool:
	var t := _m.tuning
	_ran += dt
	if _m.intent.wants_jump(t.jump_early):
		_m.intent.use_jump()
		_kick_from(normal)
		return true
	var n := _wall(-normal, Motor.RADIUS + 0.5)
	var speed := _m.flat_velocity().dot(_way)
	if n == Vector3.ZERO or _ran > t.wall_time or speed < t.wall_from * 0.6 \
			or _m.intent.crouch or _m.intent.move.dot(_way) < 0.1 or n.dot(normal) < 0.8:
		_late = t.jump_late
		_m.state = Motor.State.AIR
		return false
	normal = n
	_used = n
	_way = (_way - n * _way.dot(n)).normalized()
	var off := _distance(-n) - OFF
	_m.set_flat(_way * maxf(speed - t.wall_drag * dt, 0.0) - n * clampf(off * 10.0, -2.0, 2.0))
	_m.velocity.y -= t.wall_gravity * dt
	return true


## Jump was pressed in the air.
func kick() -> bool:
	if _late > 0.0:
		_late = 0.0
		_kick_from(normal)
		return true
	if not _ray(_m.global_position + Vector3.UP * 0.1, Vector3.DOWN * (KICK_ROOM + 0.1)).is_empty():
		return false
	var nearest := INF
	var found := Vector3.ZERO
	for i in 8:
		var out := Vector3.FORWARD.rotated(Vector3.UP, i * TAU / 8.0)
		var n := _wall(out, Motor.RADIUS + 0.35)
		if n == Vector3.ZERO or n.dot(_used) > 0.95:
			continue
		var d := _distance(-n)
		if d < nearest:
			nearest = d
			found = n
	if found == Vector3.ZERO:
		return false
	_kick_from(found)
	return true


## Away from the wall, keeping what speed there is along it and leaning to where he wants to go.
func _kick_from(n: Vector3) -> void:
	var t := _m.tuning
	var v := _m.flat_velocity()
	var along := v - n * v.dot(n)
	var want := _m.intent.move
	want -= n * minf(want.dot(n), 0.0)
	var way := (along / t.top_speed + n * t.kick_out + want * 0.5).normalized()
	_m.set_flat(way * maxf(v.length(), t.jog_speed))
	_m.velocity.y = t.jump_speed()
	_m.state = Motor.State.AIR
	normal = n
	_used = n
	_rest = 0.12
	move = &"kick"
	_m.moved.emit(move)


## Normal of a wall that is there at hip and head height, or zero.
func _wall(out: Vector3, reach: float) -> Vector3:
	var low := _ray(_m.global_position + Vector3.UP * 0.7, out * reach)
	if low.is_empty() or absf(low.normal.y) > 0.3:
		return Vector3.ZERO
	var high := _ray(_m.global_position + Vector3.UP * 1.5, out * (reach + 0.1))
	return Vector3.ZERO if high.is_empty() else _flat(low.normal)


func _distance(out: Vector3) -> float:
	var hit := _ray(_m.global_position + Vector3.UP * 0.7, out * 2.0)
	return INF if hit.is_empty() else _m.global_position.distance_to(_level(hit.position, _m.global_position.y))


# ---------------------------------------------------------------- narrow things

## On a beam: { axis, off } with off the way to its middle line. Otherwise empty.
func beam() -> Dictionary:
	const COUNT := 32
	const RING := 0.45
	var feet := _m.global_position
	var sum := Vector2.ZERO
	var hits: Array[Vector3] = []
	for i in COUNT:
		var out := Vector3.FORWARD.rotated(Vector3.UP, i * TAU / COUNT)
		if _ray(feet + out * RING + Vector3.UP * 0.3, Vector3.DOWN * 0.8).is_empty():
			continue
		hits.append(out * RING)
		sum += Vector2.from_angle(2.0 * atan2(out.z, out.x))   # doubled, so both ends of a line agree
	if hits.size() < 2 or hits.size() > COUNT / 2 or sum.length() / hits.size() < 0.8:
		return {}
	var a := sum.angle() * 0.5
	var axis := Vector3(cos(a), 0.0, sin(a))
	var off := Vector3.ZERO
	for h in hits:
		off += h - axis * h.dot(axis)
	return { axis = axis, off = off / hits.size() }


# ---------------------------------------------------------------- looking

## Edges ahead, lowest first: { at, normal, far, thick, beyond }.
## A ray that hits with a free one above it means an edge in between.
func _edges(way: Vector3, reach: float, low: float, high: float) -> Array[Dictionary]:
	var out: Array[Dictionary] = []
	var feet := _m.global_position
	var length := Motor.RADIUS + reach
	var under := {}
	var y := low - REACH_STEP
	while y <= high + REACH_STEP:
		var hit := _ray(feet + Vector3.UP * y, way * length)
		if under and (hit.is_empty() or _run_up(hit.position, feet) > _run_up(under.position, feet) + 0.2):
			var e := _edge_over(under, feet.y + y)
			if e and e.at.y - feet.y >= low and e.at.y - feet.y <= high and e.normal.dot(way) < -0.5:
				e.far = _run_up(e.at, feet)
				out.append(e)
		under = hit
		y += REACH_STEP
	return out


func _edge_over(wall: Dictionary, from: float) -> Dictionary:
	if absf(wall.normal.y) > 0.5:
		return {}
	var n := _flat(wall.normal)
	var top := _ray(_level(wall.position - n * 0.04, from + 0.02), Vector3.DOWN * (REACH_STEP + 0.06))
	if top.is_empty() or top.normal.y < 0.8:
		return {}
	var at := _level(wall.position, top.position.y)
	var thick := INF
	var beyond := 0.0
	var d := 0.05
	while d <= THICKEST + 0.1:
		var p := _level(wall.position - n * d, at.y + 0.3)
		if _ray(p, Vector3.DOWN * 0.55).is_empty():
			thick = d
			var ground := _ray(_level(p - n * Motor.RADIUS, at.y + 0.1), Vector3.DOWN * 4.0)
			beyond = 4.0 if ground.is_empty() else at.y - ground.position.y
			break
		d += 0.05
	return { at = at, normal = n, thick = thick, beyond = beyond, far = 0.0 }


## Whether a crouched body gets along these points.
func _free(points: Array) -> bool:
	var q := _query(Motor.LOW)
	var space := _m.get_world_3d().direct_space_state
	for i in points.size() - 1:
		q.transform.origin = points[i] + Vector3.UP * (Motor.LOW * 0.5 + 0.02)
		q.motion = points[i + 1] - points[i]
		if space.cast_motion(q)[0] < 1.0:
			return false
	return _fits(points[-1], Motor.LOW)


func _fits(at: Vector3, tall: float) -> bool:
	var q := _query(tall)
	q.transform.origin = at + Vector3.UP * (tall * 0.5 + 0.02)
	return _m.get_world_3d().direct_space_state.intersect_shape(q, 1).is_empty()


func _query(tall: float) -> PhysicsShapeQueryParameters3D:
	var q := PhysicsShapeQueryParameters3D.new()
	var s := CylinderShape3D.new()
	s.radius = Motor.RADIUS - 0.02
	s.height = tall - 0.02
	q.shape = s
	q.margin = 0.0
	q.collision_mask = _m.collision_mask
	q.exclude = [_m.get_rid()]
	return q


func _ray(from: Vector3, by: Vector3) -> Dictionary:
	var q := PhysicsRayQueryParameters3D.create(from, from + by, _m.collision_mask, [_m.get_rid()])
	return _m.get_world_3d().direct_space_state.intersect_ray(q)


func _run_up(p: Vector3, feet: Vector3) -> float:
	return Vector2(p.x - feet.x, p.z - feet.z).length()


func _flat(v: Vector3) -> Vector3:
	return Vector3(v.x, 0.0, v.z).normalized()


func _level(p: Vector3, y: float) -> Vector3:
	return Vector3(p.x, y, p.z)
