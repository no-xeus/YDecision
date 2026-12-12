class_name StandIn
extends Node3D
## A plain capsule with a nose, until there is a body (step 4). Leans into what the motor does.

const NEAR := 0.9             ## metres from the eye at which the body is nearly gone
const FULL := 1.8             ## and at which it is solid
const LEAN := 0.022           ## radians for each m/s² of push

@export var motor: Motor

var _was := Vector3.ZERO
var _push := Vector3.ZERO
var _squash := 1.0
var _roll := 0.0


func _ready() -> void:
	var skin := StandardMaterial3D.new()
	skin.albedo_color = Color(0.9, 0.35, 0.15)
	_part(CapsuleMesh.new(), Vector3(0.0, 0.9, 0.0), skin)
	var nose := BoxMesh.new()
	nose.size = Vector3(0.34, 0.12, 0.2)
	var dark := StandardMaterial3D.new()
	dark.albedo_color = Color(0.08, 0.08, 0.1)
	_part(nose, Vector3(0.0, 1.55, -0.24), dark)


func _part(mesh: PrimitiveMesh, at: Vector3, mat: Material) -> void:
	if mesh is CapsuleMesh:
		(mesh as CapsuleMesh).radius = 0.3
		(mesh as CapsuleMesh).height = 1.8
	mesh.material = mat
	var m := MeshInstance3D.new()
	m.mesh = mesh
	m.position = at
	add_child(m)


func _process(_dt: float) -> void:
	var eye := get_viewport().get_camera_3d()
	if eye == null:
		return
	var off := eye.global_position - motor.get_global_transform_interpolated().origin
	var far := Vector2(off.x, off.z).length()
	for m: GeometryInstance3D in get_children():
		m.transparency = 0.85 * (1.0 - smoothstep(NEAR, FULL, far))


func _physics_process(dt: float) -> void:
	var v := motor.flat_velocity()
	_push = _push.lerp((v - _was) / dt, 1.0 - exp(-9.0 * dt)).limit_length(22.0)
	_was = v
	_squash = lerpf(_squash, 0.5 if motor.low else 1.0, 1.0 - exp(-16.0 * dt))
	var turn := Basis(Vector3.UP, motor.facing)
	var axis := Vector3.UP.cross(_push)
	var lean := Basis(axis.normalized(), axis.length() * LEAN) if axis.length() > 0.01 else Basis.IDENTITY
	var tuck := Basis.IDENTITY
	position = Vector3.ZERO
	if motor.state == Motor.State.ROLL:
		_roll += dt / motor.tuning.roll_time
		tuck = Basis(Vector3.RIGHT, -TAU * _roll)
		position = Vector3.UP * 0.45 - lean * turn * tuck * Vector3.UP * 0.45
	else:
		_roll = 0.0
	if motor.state == Motor.State.WALL:
		lean = Basis(Vector3.UP.cross(motor.traversal.normal).normalized(), 0.3)
	basis = lean * turn * tuck * Basis.from_scale(Vector3(1.0, _squash, 1.0))
