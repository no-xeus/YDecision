class_name PlayerInput
extends Node
## Turns keys, mouse and gamepad into an Intent. Keys go by place, so AZERTY and QWERTZ work too.

const KEYS := {
	forward = [KEY_W, KEY_UP], back = [KEY_S, KEY_DOWN], left = [KEY_A, KEY_LEFT], right = [KEY_D, KEY_RIGHT],
	jump = [KEY_SPACE], crouch = [KEY_CTRL, KEY_C], walk = [KEY_SHIFT], restart = [KEY_R], panel = [KEY_F1],
}
const PADS := { jump = JOY_BUTTON_A, crouch = JOY_BUTTON_B, restart = JOY_BUTTON_BACK }
const STICKS := {
	left = [JOY_AXIS_LEFT_X, -1.0], right = [JOY_AXIS_LEFT_X, 1.0], forward = [JOY_AXIS_LEFT_Y, -1.0], back = [JOY_AXIS_LEFT_Y, 1.0],
	look_left = [JOY_AXIS_RIGHT_X, -1.0], look_right = [JOY_AXIS_RIGHT_X, 1.0], look_up = [JOY_AXIS_RIGHT_Y, -1.0], look_down = [JOY_AXIS_RIGHT_Y, 1.0],
}

@export var motor: Motor
@export var camera: FollowCamera

var _start: Vector3


static func add_actions() -> void:
	for a: String in KEYS.keys() + STICKS.keys():
		if not InputMap.has_action(a):
			InputMap.add_action(a, 0.2)
	for a: String in KEYS:
		for k: Key in KEYS[a]:
			var e := InputEventKey.new()
			e.physical_keycode = k
			InputMap.action_add_event(a, e)
	for a: String in PADS:
		var e := InputEventJoypadButton.new()
		e.button_index = PADS[a]
		InputMap.action_add_event(a, e)
	for a: String in STICKS:
		var e := InputEventJoypadMotion.new()
		e.axis = STICKS[a][0]
		e.axis_value = STICKS[a][1]
		InputMap.action_add_event(a, e)


func _ready() -> void:
	process_physics_priority = -1   # before the motor, so a press counts on the same tick
	add_actions()
	_start = motor.global_position
	Input.mouse_mode = Input.MOUSE_MODE_CAPTURED


func _unhandled_input(e: InputEvent) -> void:
	if e is InputEventMouseMotion and Input.mouse_mode == Input.MOUSE_MODE_CAPTURED:
		camera.turn((e as InputEventMouseMotion).screen_relative * motor.tuning.mouse_speed)
	elif e is InputEventMouseButton and e.is_pressed():
		Input.mouse_mode = Input.MOUSE_MODE_CAPTURED
	elif e.is_action_pressed("ui_cancel"):
		Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
	elif e.is_action_pressed("jump", false, false):
		motor.intent.press_jump()
	elif e.is_action_pressed("restart"):
		restart()


func restart() -> void:
	motor.global_position = _start
	motor.velocity = Vector3.ZERO
	motor.state = Motor.State.AIR
	motor.reset_physics_interpolation()


func _process(dt: float) -> void:
	var look := Input.get_vector("look_left", "look_right", "look_up", "look_down")
	if look != Vector2.ZERO:
		camera.turn(look * motor.tuning.stick_speed * dt)


func _physics_process(_dt: float) -> void:
	var m := Input.get_vector("left", "right", "forward", "back")
	motor.intent.move = Vector3(m.x, 0.0, m.y).rotated(Vector3.UP, camera.yaw)
	motor.intent.jump_held = Input.is_action_pressed("jump")
	motor.intent.walk = Input.is_action_pressed("walk")
	motor.intent.crouch = Input.is_action_pressed("crouch")
	if motor.global_position.y < -20.0:
		restart()
