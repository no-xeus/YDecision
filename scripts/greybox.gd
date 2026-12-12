class_name Greybox
extends Node3D
## A block of plain boxes to try moving in. One square of the grid is a metre. You start looking to -Z.
##   middle: street with kerbs, things to slide under, a narrow passage
##   left:   stairs up to roofs 3 m high, gaps of 2, 3, 4 and 5 m
##   right:  long ramp up to 6 m, steep ramp down to slide on, drops of 2, 4 and 6 m
##   behind the right ramps (x 20, from z -54): the course, orange: rail, block, wall to climb, wall run over a gap,
##           beam, drop to roll out of. Beside it at x 10: two walls to kick up between.

const GREY := Color(0.52, 0.54, 0.57)
const PALE := Color(0.74, 0.75, 0.76)
const DARK := Color(0.3, 0.32, 0.36)
const BLUE := Color(0.25, 0.45, 0.65)    ## slide
const ORANGE := Color(0.8, 0.45, 0.2)    ## parkour
const GREEN := Color(0.3, 0.55, 0.4)     ## jump

const GRID := "
shader_type spatial;
uniform vec3 tint : source_color;
varying vec3 at;
varying vec3 way;
void vertex() {
	at = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	way = abs(MODEL_NORMAL_MATRIX * NORMAL);
}
float lines(vec2 p) {
	vec2 w = fwidth(p) + 0.0001;
	vec2 d = abs(fract(p - 0.5) - 0.5);
	vec2 l = (1.0 - smoothstep(vec2(0.01), vec2(0.01) + w * 1.5, d)) * clamp(0.5 / w, 0.0, 1.0) ;
	return clamp(max(l.x, l.y), 0.0, 1.0);
}
void fragment() {
	vec2 p = way.y > 0.5 ? at.xz : (way.x > way.z ? at.zy : at.xy);
	ALBEDO = tint * (1.0 - 0.35 * lines(p));
	ROUGHNESS = 0.85;
}
"

var _shader := Shader.new()
var _skins := {}


func _ready() -> void:
	_shader.code = GRID
	_light()
	box(Vector3(0, -0.5, -50), Vector3(120, 1, 180), GREY)
	_street()
	_roofs()
	_ramps()
	_course()
	_towers()


func box(middle: Vector3, size: Vector3, tint: Color, turned := Vector3.ZERO) -> StaticBody3D:
	var body := StaticBody3D.new()
	var col := CollisionShape3D.new()
	var shape := BoxShape3D.new()
	shape.size = size
	col.shape = shape
	body.add_child(col)
	var mesh := MeshInstance3D.new()
	var cube := BoxMesh.new()
	cube.size = size
	cube.material = _skin(tint)
	mesh.mesh = cube
	body.add_child(mesh)
	body.position = middle
	body.rotation_degrees = turned
	add_child(body)
	return body


## A box standing on `foot`.
func block(foot: Vector3, size: Vector3, tint: Color) -> void:
	box(foot + Vector3.UP * size.y * 0.5, size, tint)


## Walkable surface from `low` to `high`, both the middle of an end.
func ramp(low: Vector3, high: Vector3, width: float, tint: Color) -> void:
	var way := high - low
	var turned := Basis.looking_at(way)
	var b := box(Vector3.ZERO, Vector3(width, 0.4, way.length()), tint)
	b.transform = Transform3D(turned, (low + high) * 0.5 - turned.y * 0.2)


func stairs(foot: Vector3, height: float, width: float) -> void:
	var count := ceili(height / 0.18)
	for i in count:
		var h := height * (i + 1) / count
		block(foot + Vector3(0, 0, -0.3 * i - 0.15), Vector3(width, h, 0.3), PALE)


func _street() -> void:
	for side: float in [-1.0, 1.0]:
		block(Vector3(side * 5.5, 0, -50), Vector3(3, 0.15, 110), PALE)
	for z: float in [-18.0, -30.0]:
		box(Vector3(0, 1.5, z), Vector3(8, 1.0, 0.6), BLUE)           # 1 m of room below
		for side: float in [-1.0, 1.0]:
			block(Vector3(side * 3.8, 0, z), Vector3(0.4, 1.0, 0.6), DARK)
	for i in 5:
		block(Vector3(-2.0 if i % 2 else 2.0, 0, -42.0 - i * 4.0), Vector3(1.2, 1.1, 1.2), DARK)
	block(Vector3(-2.35, 0, -72), Vector3(3.3, 4, 10), DARK)              # passage 1.4 m wide
	block(Vector3(2.35, 0, -72), Vector3(3.3, 4, 10), DARK)
	for h in 5:                                                              # heights for step 3
		block(Vector3(-3.2 + h * 1.6, 0, -88), Vector3(1.4, 0.5 + h * 0.4, 1.0), GREEN)


func _roofs() -> void:
	stairs(Vector3(-14, 0, 2), 3.0, 4.0)
	var z := 2.0 - 0.3 * ceili(3.0 / 0.18)
	for gap: float in [2.0, 3.0, 4.0, 5.0, 0.0]:
		block(Vector3(-14, 0, z - 7), Vector3(6, 3, 14), GREEN)
		z -= 14.0 + gap


func _ramps() -> void:
	ramp(Vector3(14, 0, 2), Vector3(14, 6, -22), 5.0, PALE)
	block(Vector3(14, 0, -29), Vector3(6, 6, 14), DARK)
	ramp(Vector3(14, 0, -50), Vector3(14, 6, -36), 5.0, BLUE)
	block(Vector3(20, 0, -29), Vector3(6, 4, 14), DARK)
	block(Vector3(26, 0, -29), Vector3(6, 2, 14), DARK)


func _course() -> void:
	box(Vector3(20, 0.95, -60), Vector3(6, 0.1, 0.1), ORANGE)               # rail
	for x: float in [17.0, 23.0]:
		block(Vector3(x, 0, -60), Vector3(0.1, 1.0, 0.1), DARK)
	block(Vector3(20, 0, -67), Vector3(6, 1.1, 0.8), ORANGE)
	block(Vector3(20, 0, -78), Vector3(6, 2.6, 8), PALE)                    # -74 to -82
	block(Vector3(23.5, 0, -86.5), Vector3(1, 8, 12), ORANGE)              # over a gap of 9 m
	block(Vector3(20, 0, -94), Vector3(6, 2.6, 6), PALE)                    # -91 to -97
	box(Vector3(20, 2.5, -101), Vector3(0.2, 0.2, 8), ORANGE)               # beam, -97 to -105
	block(Vector3(20, 0, -107), Vector3(6, 2.6, 4), PALE)                   # -105 to -109
	block(Vector3(8, 0, -62), Vector3(1, 6, 6), ORANGE)
	block(Vector3(12.7, 0, -62), Vector3(3, 4.6, 6), ORANGE)                # 2.7 m between them


func _towers() -> void:
	var dice := RandomNumberGenerator.new()
	dice.seed = 7
	for i in 9:
		for x: float in [-30.0, 40.0]:
			block(Vector3(x, 0, 12.0 - i * 15.0), Vector3(14, dice.randf_range(14, 38), 13), GREY)
	for x: float in [-20.0, -5.0, 10.0, 25.0]:
		block(Vector3(x, 0, -125), Vector3(13, dice.randf_range(18, 34), 13), GREY)


func _skin(tint: Color) -> ShaderMaterial:
	if not _skins.has(tint):
		var m := ShaderMaterial.new()
		m.shader = _shader
		m.set_shader_parameter("tint", tint)
		_skins[tint] = m
	return _skins[tint]


func _light() -> void:
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-48, -35, 0)
	sun.light_energy = 1.2
	sun.shadow_enabled = true
	sun.directional_shadow_max_distance = 90.0
	add_child(sun)
	var env := Environment.new()
	var sky := Sky.new()
	sky.sky_material = ProceduralSkyMaterial.new()
	env.sky = sky
	env.background_mode = Environment.BG_SKY
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_energy = 1.3
	env.tonemap_mode = Environment.TONE_MAPPER_AGX
	env.ssao_enabled = true
	var world := WorldEnvironment.new()
	world.environment = env
	add_child(world)
