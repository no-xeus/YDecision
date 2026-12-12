extends "res://tests/run_look.gd"
## What the search picks, without pictures: godot --headless --fixed-fps 120 --path . res://tests/motion_report.tscn

func _film(_to: String, name: String, s: Array) -> void:
	var clips: Array = JSON.parse_string(FileAccess.get_file_as_string("res://assets/motion/moves.json")).clips
	_m.position = Vector3(0, 0.02, 0)
	_m.velocity = Vector3.ZERO
	_m.intent = Intent.new()
	_m.reset_physics_interpolation()
	for i in 60:
		await get_tree().process_frame
	for part in range(1, s.size()):
		var p: Array = s[part]
		_m.intent.move = p[1]
		_m.intent.walk = p.size() > 2 and p[2]
		_m.intent.crouch = p.size() > 3 and p[3]
		var used := {}
		var changes := 0
		var frame: float = _he.player.get_frame()
		var n := 0
		var sums := [0.0, 0.0, 0.0, 0.0]
		var slid := 0.0
		var down := 0.0
		var was := [Vector3.ZERO, Vector3.ZERO]
		var held := [false, false]
		for i in roundi(p[0] * 120.0):
			await get_tree().process_frame
			n += 1
			var f: float = _he.player.get_frame()
			changes += 1 if absf(f - frame) > 2.0 else 0
			frame = f
			for c: Dictionary in clips:
				if f >= c.first and f < c.first + c.frames:
					used[c.name] = used.get(c.name, 0) + 1
			sums[0] += _m.speed()
			sums[1] += _he.player.get_root_speed().length()
			sums[2] += _he.stretch
			sums[3] += _he.player.get_cost()
			for k in 2:
				var at: Vector3 = (_he._skel.global_transform * _he._skel.get_bone_global_pose(_he._at[17 + k * 4])).origin
				var h: bool = _he.player.is_foot_held(k)
				if h and held[k]:
					slid += Vector2(at.x - was[k].x, at.z - was[k].z).length()
					down += 1.0 / 120.0
				was[k] = at
				held[k] = h
		var top := used.keys()
		top.sort_custom(func(a: String, b: String) -> bool: return used[a] > used[b])
		print("%-7s %d  going %.1f, recorded %.1f, stretch %.2f, cost %.1f, changes %.1f/s, planted feet slide %.2f m/s  %s" % [name, part, sums[0] / n, sums[1] / n, sums[2] / n, sums[3] / n, changes / p[0], slid / maxf(down, 0.01), top.slice(0, 4).map(func(c: String) -> String: return "%s %d%%" % [c, 100 * used[c] / n])])
