class_name Avatar
extends Node3D
## The man himself. Follows the motor: recorded motion on the ground, poses of his own for everything else.
## Garments are nodes of the model; what is below one shows when it is taken off.

const MOVES := "res://assets/motion/moves.bin"
const BONES: Array[String] = ["pelvis", "spine_01", "spine_02", "spine_03", "neck_01", "head",
	"clavicle_l", "upperarm_l", "lowerarm_l", "hand_l", "clavicle_r", "upperarm_r", "lowerarm_r", "hand_r",
	"thigh_l", "calf_l", "foot_l", "ball_l", "thigh_r", "calf_r", "foot_r", "ball_r"]   # order of moves.bin
const AHEAD: Array[float] = [0.2, 0.4, 0.7]      # as in fit_motion.py
const WALK := 1
const CROUCH := 2
const QUICKEST := 1.3         ## steps at most this much faster than recorded
const LONGEST := 1.45         ## and this much longer
const LEAN := 0.011           ## radians for each m/s² of push
const FORWARD := 0.013        ## and for each m/s, into the way he runs
const LIFT := 0.45            ## how much higher the feet come up at top speed
const NEAR := 0.7             ## metres from the eye at which he is nearly gone
const FULL := 1.4

## Until the parkour moves have motion of their own. Degrees about his own axes: x forward (+) / back, y, z.
const POSES := {
	rise = { thigh_l = Vector3(-70, 0, 0), calf_l = Vector3(75, 0, 0), thigh_r = Vector3(15, 0, 0), calf_r = Vector3(30, 0, 0), foot_r = Vector3(30, 0, 0),
		upperarm_l = Vector3(25, 0, -25), lowerarm_l = Vector3(-50, 0, 0), upperarm_r = Vector3(-50, 0, 25), lowerarm_r = Vector3(-50, 0, 0), spine_01 = Vector3(8, 0, 0) },
	fall = { thigh_l = Vector3(-40, 0, 0), calf_l = Vector3(45, 0, 0), thigh_r = Vector3(-15, 0, 0), calf_r = Vector3(40, 0, 0),
		upperarm_l = Vector3(-20, 0, 15), lowerarm_l = Vector3(-30, 0, 0), upperarm_r = Vector3(-20, 0, -15), lowerarm_r = Vector3(-30, 0, 0), spine_01 = Vector3(8, 0, 0) },
	slide = { pelvis = Vector3(-50, 0, 0), thigh_l = Vector3(-35, 0, 0), calf_l = Vector3(15, 0, 0), thigh_r = Vector3(-75, 0, 0), calf_r = Vector3(95, 0, 0),
		spine_01 = Vector3(15, 0, 0), spine_02 = Vector3(15, 0, 0), neck_01 = Vector3(20, 0, 0), upperarm_l = Vector3(35, 0, 0), upperarm_r = Vector3(-20, 0, 0), lowerarm_r = Vector3(-40, 0, 0) },
	tuck = { thigh_l = Vector3(-115, 0, 0), calf_l = Vector3(125, 0, 0), thigh_r = Vector3(-115, 0, 0), calf_r = Vector3(125, 0, 0), spine_01 = Vector3(30, 0, 0), spine_02 = Vector3(25, 0, 0),
		neck_01 = Vector3(35, 0, 0), upperarm_l = Vector3(-50, 0, -25), lowerarm_l = Vector3(-70, 0, 0), upperarm_r = Vector3(-50, 0, 25), lowerarm_r = Vector3(-70, 0, 0) },
	over = { pelvis = Vector3(35, 0, 0), thigh_l = Vector3(-105, 0, 15), calf_l = Vector3(80, 0, 0), thigh_r = Vector3(-80, 0, 10), calf_r = Vector3(75, 0, 0),
		upperarm_l = Vector3(-30, 0, -35), upperarm_r = Vector3(15, 0, -20), lowerarm_r = Vector3(-30, 0, 0), neck_01 = Vector3(-25, 0, 0) },
	climb = { pelvis = Vector3(20, 0, 0), thigh_l = Vector3(-100, 0, 0), calf_l = Vector3(100, 0, 0), thigh_r = Vector3(-20, 0, 0), calf_r = Vector3(40, 0, 0),
		upperarm_l = Vector3(-35, 0, -30), upperarm_r = Vector3(-35, 0, 30), lowerarm_l = Vector3(-35, 0, 0), lowerarm_r = Vector3(-35, 0, 0), neck_01 = Vector3(-20, 0, 0) },
	hang = { clavicle_l = Vector3(0, 0, 20), clavicle_r = Vector3(0, 0, -20), upperarm_l = Vector3(0, 0, 118), upperarm_r = Vector3(0, 0, -118),
		thigh_l = Vector3(-35, 0, 0), calf_l = Vector3(50, 0, 0), thigh_r = Vector3(-10, 0, 0), calf_r = Vector3(30, 0, 0), neck_01 = Vector3(-15, 0, 0) },
}
const HIPS := { slide = 0.28, tuck = 0.5, over = 0.62, climb = 0.8, hang = 0.95, rise = 0.95, fall = 0.93 }   # metres above the motor

@export var motor: Motor

var player: RefCounted        ## MotionPlayer, in native/

var stretch := 1.0            ## how much longer than recorded the steps are

var _skel: Skeleton3D
var _meshes: Array[GeometryInstance3D] = []
var _at: PackedInt32Array = []
var _root_rest: Transform3D
var _poses := {}
var _other: Array[Quaternion] = []
var _other_hips := 0.95
var _mix := 0.0               ## how much of that shows instead of the recordings
var _yaw := 0.0
var _height := 0.0
var _push := Vector3.ZERO
var _was := Vector3.ZERO
var _ground := [0.0, 0.0]
var _rolled := 0.0
var _last_want := Vector3.ZERO
var _last_state := -1


func _ready() -> void:
	top_level = true
	physics_interpolation_mode = Node.PHYSICS_INTERPOLATION_MODE_OFF
	var model: Node3D = load("res://assets/avatar/avatar.glb").instantiate()
	add_child(model)
	_skel = model.find_children("*", "Skeleton3D")[0]
	for m: GeometryInstance3D in model.find_children("*", "MeshInstance3D"):
		_meshes.append(m)
		m.visible = not String(m.name).begins_with("Skin_")
	for b in BONES:
		_at.append(_skel.find_bone(b))
		_other.append(Quaternion.IDENTITY)
	_root_rest = _skel.transform * _skel.get_bone_global_rest(_skel.get_bone_parent(_at[0]))
	for name: String in POSES:
		_poses[name] = _pose(POSES[name])
	_relax_hands()
	player = ClassDB.instantiate("MotionPlayer")
	if not player.load(MOVES):
		push_error("No recorded motion: run tools/fit_motion.py")
	_height = motor.global_position.y
	_other.assign(_poses.fall)


## Takes a garment off or puts it on: Shirt, Trousers, Shoes.
func wear(garment: String, on: bool) -> void:
	for m in _meshes:
		if m.name == garment:
			m.visible = on
		elif m.name == "Skin_" + garment:
			m.visible = not on


func _process(dt: float) -> void:
	follow(motor.get_global_transform_interpolated().origin, minf(dt, 0.05))


func follow(feet: Vector3, dt: float) -> void:
	_yaw = lerp_angle(_yaw, motor.facing + PI, 1.0 - exp(-25.0 * dt))
	# Stairs lift the motor in jumps; he rises evenly.
	var on_feet := motor.on_feet()
	_height = lerpf(_height, feet.y, 1.0 - exp(-(18.0 if on_feet else 60.0) * dt))
	_height = clampf(_height, feet.y - 0.35, feet.y + 0.35)
	var root := Transform3D(Basis(Vector3.UP, _yaw), Vector3(feet.x, _height, feet.z))

	var v := motor.flat_velocity()
	_push = _push.lerp(((v - _was) / maxf(dt, 0.001)).limit_length(30.0), 1.0 - exp(-7.0 * dt))
	_was = v
	var lean := Vector3.UP.cross(_push * LEAN + v * FORWARD * smoothstep(2.0, 6.0, v.length()))
	if motor.state == Motor.State.WALL:
		lean = Vector3.UP.cross(motor.traversal.normal) * 0.3
	elif not on_feet:
		lean = Vector3.ZERO
	player.set_lean(root.basis.inverse() * lean)

	var speed := v.length()
	var recorded: float = player.get_root_speed().length()
	var rate := 1.0
	stretch = 1.0
	if speed > 0.3 and recorded > 0.3:
		var need := speed / recorded
		rate = clampf(sqrt(need), 0.75, QUICKEST)
		stretch = clampf(need / rate, 0.5, LONGEST)
	var want := motor.intent.move
	var turned := want.distance_to(_last_want) > 0.5 or motor.state != _last_state
	_last_want = want
	_last_state = motor.state
	var kind := CROUCH if motor.low and motor.state == Motor.State.GROUND else WALK
	player.tick(_path(root.basis), kind, dt, rate, turned)

	var steps := motor.state == Motor.State.GROUND or motor.state == Motor.State.WALL
	var own: PackedVector4Array = player.step(root, root.basis.inverse() * v, stretch, LIFT * smoothstep(3.0, 8.0, speed), _ground[0], _ground[1], motor.state == Motor.State.GROUND, dt)
	_mix = lerpf(_mix, 0.0 if steps else 1.0, 1.0 - exp(-(14.0 if steps else 18.0) * dt))
	var hips: Vector3 = player.get_pelvis()
	var name := _which()
	var like: Array[Quaternion] = _poses[name]
	var quick := 1.0 - exp(-13.0 * dt)
	for i in BONES.size():
		_other[i] = like[i] if _mix < 0.02 else _other[i].slerp(like[i], quick)
	_other_hips = lerpf(_other_hips, HIPS[name], quick)
	hips = hips.lerp(Vector3(0.0, _other_hips, 0.0), _mix)

	_rolled = _rolled + dt / motor.tuning.roll_time if motor.state == Motor.State.ROLL else 0.0
	var tumble := Basis(Vector3.RIGHT, TAU * minf(_rolled, 1.0))
	var body := root * Transform3D(tumble, Vector3.UP * 0.45 - tumble * Vector3.UP * 0.45)
	global_transform = body
	var up := _root_rest.affine_inverse()
	for i in BONES.size():
		var q := Quaternion(own[i].x, own[i].y, own[i].z, own[i].w).normalized().slerp(_other[i], _mix)
		if i == 0:
			var t := up * Transform3D(Basis(q), hips)
			_skel.set_bone_pose_position(_at[0], t.origin)
			q = t.basis.get_rotation_quaternion()
		_skel.set_bone_pose_rotation(_at[i], q)
	_feel_ground(root)
	_fade()


## The way ahead, as the recordings are described: places, then facings, relative to him.
func _path(turned: Basis) -> PackedFloat32Array:
	var ahead := motor.predict(AHEAD)
	var out := PackedFloat32Array()
	var back := turned.inverse()
	for i in AHEAD.size():
		var p := back * ahead[i * 2]
		out.append_array([p.x, p.z])
	for i in AHEAD.size():
		var v := ahead[i * 2 + 1]
		var way := (back * v.normalized()) if v.length() > 0.6 else Vector3.BACK
		out.append_array([way.x, way.z])
	return out


func _which() -> String:
	match motor.state:
		Motor.State.SLIDE:
			return "slide"
		Motor.State.ROLL:
			return "tuck"
		Motor.State.HANG:
			return "hang"
		Motor.State.PATH:
			match motor.traversal.move:
				&"vault", &"mount":
					return "over"
				&"drop":
					return "hang"
			return "climb"
	return "rise" if motor.velocity.y > 1.0 else "fall"


## How high the ground is below each foot.
func _feel_ground(root: Transform3D) -> void:
	var space := motor.get_world_3d().direct_space_state
	for s in 2:
		var high := 0.0
		if motor.state == Motor.State.GROUND:
			var foot := (_skel.global_transform * _skel.get_bone_global_pose(_at[17 + s * 4])).origin
			var q := PhysicsRayQueryParameters3D.create(Vector3(foot.x, root.origin.y + 0.5, foot.z), Vector3(foot.x, root.origin.y - 0.45, foot.z), motor.collision_mask, [motor.get_rid()])
			var hit := space.intersect_ray(q)
			if hit:
				high = hit.position.y - root.origin.y
		_ground[s] = lerpf(_ground[s], high, 0.35)


func _fade() -> void:
	var eye := get_viewport().get_camera_3d()
	if eye == null:
		return
	var off := eye.global_position - global_position
	var gone := 0.85 * (1.0 - smoothstep(NEAR, FULL, Vector2(off.x, off.z).length()))
	for m in _meshes:
		m.transparency = gone


## Fingers are not recorded: half closed, the little one most.
func _relax_hands() -> void:
	for side: String in ["l", "r"]:
		var at := func(b: String) -> Vector3: return _skel.get_bone_global_rest(_skel.find_bone(b + "_" + side)).origin
		var along: Vector3 = at.call("middle_01") - at.call("hand")
		var across: Vector3 = (at.call("index_01") - at.call("pinky_01")).normalized()
		var palm := along.cross(across) * (1.0 if side == "l" else -1.0)
		var axis := along.cross(palm).normalized()
		var much := 14.0
		for finger: String in ["index", "middle", "ring", "pinky"]:
			much += 5.0
			for n in 3:
				_bend("%s_0%d_%s" % [finger, n + 1, side], axis, much * (1.0 if n < 2 else 0.6))
		_bend("thumb_02_" + side, axis, 14.0)
		_bend("thumb_03_" + side, axis, 14.0)


func _bend(bone: String, axis: Vector3, degrees: float) -> void:
	var b := _skel.find_bone(bone)
	var rest := _skel.get_bone_global_rest(b).basis.orthonormalized()
	_skel.set_bone_pose_rotation(b, (_skel.get_bone_rest(b).basis * Basis((rest.inverse() * axis).normalized(), deg_to_rad(degrees))).get_rotation_quaternion())


## A pose in the order of BONES from turns in degrees.
func _pose(turns: Dictionary) -> Array[Quaternion]:
	var out: Array[Quaternion] = []
	for i in BONES.size():
		var rest := (_skel.transform * _skel.get_bone_global_rest(_at[i])).basis.orthonormalized()
		var local := rest if i == 0 else _skel.get_bone_rest(_at[i]).basis
		var d: Vector3 = turns.get(BONES[i], Vector3.ZERO) * PI / 180.0
		out.append((local * (rest.inverse() * Basis.from_euler(d) * rest)).get_rotation_quaternion())
	return out
