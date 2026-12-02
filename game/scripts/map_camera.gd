extends Camera2D
## P4.2 大地图相机：WASD / 方向键平移、滚轮缩放、边界夹取。
##
## 约定：
##   * 世界坐标 = 格坐标 × 8px（TILE_PX），地图 (0,0)~(1536,1536)；
##   * focus_on(tile_x, tile_y) 接收的是**格坐标**（与 snapshot 的 center_x/center_y 同口径），
##     内部换算成像素；供 UI / 世界壳调用；
##   * 缩放范围 0.25×~2.0×，默认 0.5×（= 地图 1536px 在屏幕上缩到 768px）；
##   * 缩放或平移后都会把相机中心夹在地图纹理范围内（缩小到地图比视口还小时居中整图）。

const TILE_PX := 8.0
const PAN_SPEED := 600.0
const ZOOM_MIN := 0.25
const ZOOM_MAX := 2.0
const ZOOM_STEP := 1.12
const DEFAULT_ZOOM := 0.5

## 地图像素尺寸（由 MapRenderer.setup 注入）。
var map_size_px := Vector2(1536.0, 1536.0)

var _started := false
var _dragging := false
var _drag_button := 0
var _drag_press_pos := Vector2.ZERO
var _drag_last_pos := Vector2.ZERO
var _tutorial_notified := false


func _ready() -> void:
	enabled = true
	position_smoothing_enabled = false
	zoom = Vector2(DEFAULT_ZOOM, DEFAULT_ZOOM)
	_started = true


func _process(delta: float) -> void:
	if not _started:
		return
	var axis := Vector2.ZERO
	if Input.is_key_pressed(KEY_A) or Input.is_key_pressed(KEY_LEFT):
		axis.x -= 1.0
	if Input.is_key_pressed(KEY_D) or Input.is_key_pressed(KEY_RIGHT):
		axis.x += 1.0
	if Input.is_key_pressed(KEY_W) or Input.is_key_pressed(KEY_UP):
		axis.y -= 1.0
	if Input.is_key_pressed(KEY_S) or Input.is_key_pressed(KEY_DOWN):
		axis.y += 1.0
	if axis != Vector2.ZERO:
		set_center_px(position + axis.normalized() * PAN_SPEED * delta)
		_notify_camera_used()
	else:
		# 每帧保持边界夹取：SubViewport 尺寸变化 / 缩放后不会露出地图外。
		set_center_px(position)


func _unhandled_input(event: InputEvent) -> void:
	if not _started:
		return
	if event is InputEventMouseButton:
		var button := event as InputEventMouseButton
		if button.button_index == MOUSE_BUTTON_RIGHT or button.button_index == MOUSE_BUTTON_MIDDLE or button.button_index == MOUSE_BUTTON_LEFT:
			if button.pressed:
				_dragging = true
				_drag_button = button.button_index
				_drag_press_pos = button.position
				_drag_last_pos = button.position
			else:
				_dragging = false
				_drag_button = 0
		elif button.pressed and button.button_index == MOUSE_BUTTON_WHEEL_UP:
			_zoom_at_screen(zoom.x * ZOOM_STEP, button.position)
			_notify_camera_used()
			get_viewport().set_input_as_handled()
		elif button.pressed and button.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			_zoom_at_screen(zoom.x / ZOOM_STEP, button.position)
			_notify_camera_used()
			get_viewport().set_input_as_handled()
	elif event is InputEventMouseMotion and _dragging:
		var motion := event as InputEventMouseMotion
		if _drag_button == MOUSE_BUTTON_LEFT and motion.position.distance_to(_drag_press_pos) < 6.0:
			_drag_last_pos = motion.position
			return
		var delta_px := (motion.position - _drag_last_pos) / maxf(zoom.x, 0.1)
		_drag_last_pos = motion.position
		if delta_px.length_squared() > 0.25:
			set_center_px(position - delta_px)
			_notify_camera_used()
			get_viewport().set_input_as_handled()


func _zoom_at_screen(target_zoom: float, screen_pos: Vector2) -> void:
	var old_zoom := zoom.x
	var new_zoom := clampf(target_zoom, ZOOM_MIN, ZOOM_MAX)
	if is_equal_approx(old_zoom, new_zoom):
		return
	var viewport_size := get_viewport_rect().size
	if viewport_size.x > 0.0 and viewport_size.y > 0.0:
		var offset_from_center := screen_pos - viewport_size * 0.5
		var world_before := position + offset_from_center / maxf(old_zoom, 0.05)
		zoom = Vector2(new_zoom, new_zoom)
		var world_after := position + offset_from_center / maxf(new_zoom, 0.05)
		set_center_px(position + (world_before - world_after))
	else:
		set_zoom_level(new_zoom)


func screen_to_tile(screen_pos: Vector2, viewport_size: Vector2) -> Vector2:
	if viewport_size.x <= 0.0 or viewport_size.y <= 0.0:
		return Vector2.ZERO
	var world_px := position + (screen_pos - viewport_size * 0.5) / maxf(zoom.x, 0.05)
	return world_px / TILE_PX


func _notify_camera_used() -> void:
	if _tutorial_notified:
		return
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null:
		_tutorial_notified = true
		mgr.notify_camera_used()


## 注入地图像素尺寸（MapRenderer.setup 调用），并立即夹取一次。
func set_map_size(size_px: Vector2) -> void:
	if size_px.x > 0.0 and size_px.y > 0.0:
		map_size_px = size_px
	set_center_px(position)


## 聚焦到格坐标（tile_x/tile_y 可为小数；中心和 snapshot 的 center 同口径）。
func focus_on(tile_x: float, tile_y: float, tile_px: float = TILE_PX) -> void:
	set_center_px(Vector2(tile_x * tile_px, tile_y * tile_px))


## 直接按像素坐标设置相机中心（会做边界夹取）。
func set_center_px(center_px: Vector2) -> void:
	position = clamp_to_bounds(center_px)


## 当前缩放倍率（1.0 = 原始像素）。
func set_zoom_level(value: float) -> void:
	var level := clampf(value, ZOOM_MIN, ZOOM_MAX)
	zoom = Vector2(level, level)
	set_center_px(position)


func get_zoom_level() -> float:
	return zoom.x


## 把相机中心夹到地图内：视口世界尺寸 = 视口像素尺寸 / zoom。
func clamp_to_bounds(target: Vector2) -> Vector2:
	var result := target
	if not is_inside_tree():
		return result
	var viewport_size := get_viewport_rect().size
	if viewport_size.x <= 0.0 or viewport_size.y <= 0.0:
		return result
	var visible := viewport_size / zoom.x
	var half := visible * 0.5
	if half.x * 2.0 >= map_size_px.x:
		result.x = map_size_px.x * 0.5
	else:
		result.x = clampf(target.x, half.x, map_size_px.x - half.x)
	if half.y * 2.0 >= map_size_px.y:
		result.y = map_size_px.y * 0.5
	else:
		result.y = clampf(target.y, half.y, map_size_px.y - half.y)
	return result
