extends Camera2D
class_name CameraRig

const WORLD_PX := 2048.0
const MIN_ZOOM := 0.35
const MAX_ZOOM := 3.5

var _dragging := false
var _follow_active := false
var _follow_target := Vector2.ZERO

func _ready() -> void:
	position = Vector2(WORLD_PX * 0.5, WORLD_PX * 0.5)
	zoom = Vector2(0.85, 0.85)

func set_follow_target(world_px: Vector2) -> void:
	_follow_active = true
	_follow_target = world_px

func clear_follow() -> void:
	_follow_active = false

func focus_tile(tile_x: float, tile_y: float) -> void:
	_follow_active = false
	var target := Vector2(tile_x * 16.0, tile_y * 16.0)
	var tw := create_tween()
	tw.tween_property(self, "position", target.clamp(Vector2.ZERO, Vector2(WORLD_PX, WORLD_PX)), 0.35).set_trans(Tween.TRANS_SINE)

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		if mb.button_index == MOUSE_BUTTON_MIDDLE:
			_dragging = mb.pressed
			if mb.pressed:
				_follow_active = false
		elif mb.pressed and mb.button_index == MOUSE_BUTTON_WHEEL_UP:
			_zoom_at(1.12, mb.position)
		elif mb.pressed and mb.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			_zoom_at(0.89, mb.position)
	elif event is InputEventMouseMotion and _dragging:
		var mm := event as InputEventMouseMotion
		position -= mm.relative / zoom
		position = position.clamp(Vector2.ZERO, Vector2(WORLD_PX, WORLD_PX))

func _zoom_at(factor: float, screen_pos: Vector2) -> void:
	var old_zoom := zoom.x
	var new_zoom := clampf(old_zoom * factor, MIN_ZOOM, MAX_ZOOM)
	if is_equal_approx(old_zoom, new_zoom):
		return
	var vp_center := get_viewport_rect().size * 0.5
	var offset_from_center := (screen_pos - vp_center) / old_zoom
	zoom = Vector2(new_zoom, new_zoom)
	var new_offset := (screen_pos - vp_center) / new_zoom
	position += (offset_from_center - new_offset)
	position = position.clamp(Vector2.ZERO, Vector2(WORLD_PX, WORLD_PX))

func _process(delta: float) -> void:
	var pan := Vector2.ZERO
	if Input.is_key_pressed(KEY_A) or Input.is_key_pressed(KEY_LEFT):
		pan.x -= 1.0
	if Input.is_key_pressed(KEY_D) or Input.is_key_pressed(KEY_RIGHT):
		pan.x += 1.0
	if Input.is_key_pressed(KEY_W) or Input.is_key_pressed(KEY_UP):
		pan.y -= 1.0
	if Input.is_key_pressed(KEY_S) or Input.is_key_pressed(KEY_DOWN):
		pan.y += 1.0

	if pan.length_squared() > 0.0:
		_follow_active = false
		position += pan.normalized() * (550.0 / zoom.x) * delta
		position = position.clamp(Vector2.ZERO, Vector2(WORLD_PX, WORLD_PX))
	elif _follow_active:
		position = position.lerp(_follow_target, minf(1.0, delta * 10.0))
