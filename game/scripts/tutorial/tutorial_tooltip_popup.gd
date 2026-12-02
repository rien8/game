extends PanelContainer
## 全局水墨悬浮提示框：固定显示在鼠标指针左上角，不拦截鼠标事件。

const InkTheme := preload("res://scripts/ui_theme.gd")

const MARGIN_FROM_CURSOR := 12.0
const VIEWPORT_PADDING := 8.0
const MAX_WIDTH := 320.0

var _has_explicit_mouse := false
var _explicit_mouse_pos := Vector2.ZERO

@onready var _label: Label = $Label


func _ready() -> void:
	visible = false
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_theme_stylebox_override("panel", InkTheme.make_toast_style())
	resized.connect(_reposition_if_visible)
	if _label != null:
		_label.mouse_filter = Control.MOUSE_FILTER_IGNORE
		_label.add_theme_color_override("font_color", InkTheme.XUAN_PAPER)
		_label.add_theme_font_size_override("font_size", 13)
		_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		_label.custom_minimum_size = Vector2(0.0, 0.0)


func _process(_delta: float) -> void:
	if not visible:
		return
	var mouse_pos := _explicit_mouse_pos if _has_explicit_mouse else get_viewport().get_mouse_position()
	_update_position(mouse_pos)


func show_tooltip(text: String, mouse_pos: Vector2 = Vector2(-1.0, -1.0)) -> void:
	var trimmed := text.strip_edges()
	if trimmed.is_empty():
		hide_tooltip()
		return
	if _label != null:
		# 先设定宽度再赋文本，避免 Label 在 0 宽状态下按单字换行导致高度虚高。
		var is_long := trimmed.length() > 22
		_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART if is_long else TextServer.AUTOWRAP_OFF
		_label.custom_minimum_size = Vector2(MAX_WIDTH, 0.0) if is_long else Vector2.ZERO
		_label.size = Vector2(MAX_WIDTH, 0.0) if is_long else Vector2.ZERO
		_label.text = trimmed
	size = Vector2(MAX_WIDTH + 36.0, 0.0) if trimmed.length() > 22 else Vector2.ZERO
	reset_size()
	visible = true
	if mouse_pos.x >= 0.0 and mouse_pos.y >= 0.0:
		_has_explicit_mouse = true
		_explicit_mouse_pos = mouse_pos
	else:
		_has_explicit_mouse = false
		mouse_pos = get_viewport().get_mouse_position() if get_viewport() != null else Vector2.ZERO
	_update_position(mouse_pos)
	call_deferred("_reposition_if_visible")


func _reposition_if_visible() -> void:
	if not visible:
		return
	var mouse_pos := _explicit_mouse_pos if _has_explicit_mouse else (
		get_viewport().get_mouse_position() if get_viewport() != null else Vector2.ZERO
	)
	_update_position(mouse_pos)


func hide_tooltip() -> void:
	visible = false
	_has_explicit_mouse = false


func get_popup_rect() -> Rect2:
	return Rect2(position, size)


func _update_position(mouse_pos: Vector2) -> void:
	var min_sz := get_combined_minimum_size()
	var popup_size := Vector2(maxf(size.x, min_sz.x), maxf(size.y, min_sz.y))

	# 默认置于鼠标指针左上角
	var target := Vector2(
		mouse_pos.x - popup_size.x - MARGIN_FROM_CURSOR,
		mouse_pos.y - popup_size.y - MARGIN_FROM_CURSOR
	)

	var vp := get_viewport()
	if vp != null:
		var vp_size := vp.get_visible_rect().size
		if vp_size.x > 0.0 and vp_size.y > 0.0:
			target.x = clampf(target.x, VIEWPORT_PADDING, maxf(VIEWPORT_PADDING, vp_size.x - popup_size.x - VIEWPORT_PADDING))
			target.y = clampf(target.y, VIEWPORT_PADDING, maxf(VIEWPORT_PADDING, vp_size.y - popup_size.y - VIEWPORT_PADDING))

	position = target
