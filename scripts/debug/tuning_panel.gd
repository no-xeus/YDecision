class_name TuningPanel
extends CanvasLayer
## F1: every number of MotorTuning as a slider, live. Save makes them the defaults.

const FILE := "res://tuning/motor.tres"

@export var motor: Motor

var _panel := PanelContainer.new()
var _rows := VBoxContainer.new()
var _read := Label.new()
var _fastest := 0.0


func _ready() -> void:
	_read.position = Vector2(16, 12)
	add_child(_read)
	_panel.set_anchors_and_offsets_preset(Control.PRESET_RIGHT_WIDE)
	_panel.offset_left = -440.0
	_panel.visible = false
	add_child(_panel)
	var all := VBoxContainer.new()
	_panel.add_child(all)
	var buttons := HBoxContainer.new()
	all.add_child(buttons)
	_button(buttons, "Save as defaults", save)
	_button(buttons, "Back to built-in", _reset)
	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	all.add_child(scroll)
	_rows.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.add_child(_rows)
	_fill()


func save() -> void:
	var err := ResourceSaver.save(motor.tuning, FILE)
	if err != OK:
		push_error("Tuning not saved: " + error_string(err))


func _reset() -> void:
	var fresh := MotorTuning.new()
	for p in _numbers():
		if p.type == TYPE_FLOAT:
			motor.tuning.set(p.name, fresh.get(p.name))
	_fill()


func _numbers() -> Array:
	return motor.tuning.get_property_list().filter(func(p: Dictionary) -> bool:
		return (p.type == TYPE_FLOAT and p.usage & PROPERTY_USAGE_SCRIPT_VARIABLE) \
			or (p.usage & PROPERTY_USAGE_GROUP and p.name in ["Running", "Turning", "Jumping", "Landing", "Sliding", "Parkour", "Camera"]))


func _fill() -> void:
	for c in _rows.get_children():
		c.queue_free()
	for p: Dictionary in _numbers():
		if p.usage & PROPERTY_USAGE_GROUP:
			var head := Label.new()
			head.text = p.name
			head.add_theme_font_size_override("font_size", 20)
			_rows.add_child(head)
			continue
		var row := HBoxContainer.new()
		_rows.add_child(row)
		var title := Label.new()
		title.text = String(p.name).replace("_", " ")
		title.custom_minimum_size.x = 130
		row.add_child(title)
		var limits := String(p.hint_string).split(",")
		var bar := HSlider.new()
		bar.min_value = limits[0].to_float()
		bar.max_value = limits[1].to_float()
		bar.step = limits[2].to_float()
		bar.value = motor.tuning.get(p.name)
		bar.focus_mode = Control.FOCUS_NONE
		bar.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		bar.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		row.add_child(bar)
		var number := Label.new()
		number.text = str(bar.value)
		number.custom_minimum_size.x = 60
		row.add_child(number)
		bar.value_changed.connect(func(v: float) -> void:
			motor.tuning.set(p.name, v)
			number.text = str(v))


func _button(to: Control, text: String, what: Callable) -> void:
	var b := Button.new()
	b.text = text
	b.focus_mode = Control.FOCUS_NONE
	b.pressed.connect(what)
	to.add_child(b)


func _unhandled_input(e: InputEvent) -> void:
	if e.is_action_pressed("panel"):
		_panel.visible = not _panel.visible
		Input.mouse_mode = Input.MOUSE_MODE_VISIBLE if _panel.visible else Input.MOUSE_MODE_CAPTURED


func _process(_dt: float) -> void:
	_fastest = maxf(_fastest, motor.speed())
	_read.text = "%.1f m/s   fastest %.1f   %s%s   last move: %s   %d fps\nWASD run   Space jump/vault/climb (hold: wall run)   Ctrl slide/crouch/let go/roll   Shift walk   R restart   F1 tuning   Esc mouse" % [
		motor.speed(), _fastest, Motor.State.keys()[motor.state].to_lower(), " balancing" if motor.balancing else (" low" if motor.low else ""), motor.traversal.move, Engine.get_frames_per_second()]
