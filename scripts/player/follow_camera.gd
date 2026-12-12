class_name FollowCamera
extends Camera3D
## Third person. The way to the eye is always swept from inside the body, so it can't end up in a wall.

const THICK := 0.2            ## metres of room kept around the eye
const CHEST := 0.6            ## metres above the feet; inside the body even when low
const HEAD := 1.55
const HEAD_LOW := 0.85
const PITCH := deg_to_rad(80.0)
const OUT := 5.0              ## how fast it goes back out after being pushed in, 1/s
const FOLLOW_UP := 14.0       ## how fast it follows up and down, 1/s; hides single stairs
const FAR_BEHIND := 0.6       ## metres it may lag behind in height

@export var motor: Motor

var yaw := 0.0
var pitch := -0.15

var _height := HEAD
var _feet := 0.0
var _quick := 0.0             ## speed as a share of the top speed, smoothed
var _ahead := Vector3.ZERO
var _out := 3.0
var _side := 0.35
var _tilt := 0.0
var _dip := 0.0
var _dip_v := 0.0
var _ball := SphereShape3D.new()


func _ready() -> void:
	top_level = true
	physics_interpolation_mode = Node.PHYSICS_INTERPOLATION_MODE_OFF
	process_priority = 10
	_ball.radius = THICK
	_feet = motor.global_position.y
	motor.landed.connect(func(v: float) -> void: _dip_v -= v * motor.tuning.cam_dip * 14.0)


## Degrees: right, down.
func turn(by: Vector2) -> void:
	yaw = wrapf(yaw - deg_to_rad(by.x), -PI, PI)
	pitch = clampf(pitch - deg_to_rad(by.y), -PITCH, PITCH)


func _process(dt: float) -> void:
	follow(motor.get_global_transform_interpolated().origin, dt)


func follow(feet: Vector3, dt: float) -> void:
	var t := motor.tuning
	_height = lerpf(_height, HEAD_LOW if motor.low else HEAD, 1.0 - exp(-9.0 * dt))
	_feet = lerpf(_feet, feet.y, 1.0 - exp(-FOLLOW_UP * dt))
	_feet = clampf(_feet, feet.y - FAR_BEHIND, feet.y + FAR_BEHIND)
	_quick = lerpf(_quick, clampf(motor.speed() / t.top_speed, 0.0, 1.2), 1.0 - exp(-4.0 * dt))
	_ahead = _ahead.lerp(motor.flat_velocity() * t.cam_ahead, 1.0 - exp(-5.0 * dt))
	_dip_v += (-190.0 * _dip - 22.0 * _dip_v) * dt
	_dip += _dip_v * dt

	var lean := 0.0
	var side := t.cam_side
	if motor.state == Motor.State.WALL:   # away from the wall
		lean = deg_to_rad(-t.cam_tilt) * motor.traversal.normal.dot(Basis(Vector3.UP, yaw).x)
		side = signf(motor.traversal.normal.dot(Basis(Vector3.UP, yaw).x)) * maxf(t.cam_side * 2.0, 0.6)
	_side = lerpf(_side, side, 1.0 - exp(-6.0 * dt))
	_tilt = lerpf(_tilt, lean, 1.0 - exp(-7.0 * dt))

	var chest := feet + Vector3.UP * CHEST
	var turned := Basis.from_euler(Vector3(pitch, yaw, _tilt))
	var head := Vector3(feet.x, _feet + _height + _dip, feet.z) + _ahead + turned.x * _side
	var from := chest + (head - chest) * _clear(chest, head)
	var want := t.cam_distance + t.cam_pull * _quick
	var free := want * _clear(from, from + turned.z * want)
	_out = free if free < _out else lerpf(_out, free, 1.0 - exp(-OUT * dt))
	global_transform = Transform3D(turned, from + turned.z * _out)
	fov = t.cam_fov + t.cam_fov_speed * _quick


## Share of the way that is free.
func _clear(from: Vector3, to: Vector3) -> float:
	var q := PhysicsShapeQueryParameters3D.new()
	q.shape = _ball
	q.transform = Transform3D(Basis.IDENTITY, from)
	q.motion = to - from
	q.exclude = [motor.get_rid()]
	return motor.get_world_3d().direct_space_state.cast_motion(q)[0]
