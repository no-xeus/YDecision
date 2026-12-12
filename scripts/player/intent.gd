class_name Intent
extends RefCounted
## What somebody wants a body to do. Filled by a player, an enemy or a test; read by the Motor.

var move := Vector3.ZERO   ## flat, world space, length 0..1
var walk := false
var jump_held := false
var crouch := false:
	set(to):
		if to and not crouch:
			crouch_age = 0.0
		crouch = to
var crouch_age := INF      ## seconds since crouch was last pressed

var _jump_age := INF       ## seconds since jump was pressed and not yet used


func press_jump() -> void:
	_jump_age = 0.0


func wants_jump(early: float) -> bool:
	return _jump_age <= early


func use_jump() -> void:
	_jump_age = INF


func tick(dt: float) -> void:
	_jump_age += dt
	crouch_age += dt
