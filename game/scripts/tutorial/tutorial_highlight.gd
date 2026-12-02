extends Control
## 非阻塞鎏金呼吸高亮框：追踪 TutorialManager 注册目标的全局矩形，绝不拦截鼠标事件。

const GOLD := Color("#D4B475")
const BORDER_WIDTH := 2.0

var _manager = null
var _pulse_time := 0.0
var _target_rect := Rect2()
var _has_target := false


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_manager = get_node_or_null("/root/TutorialManager")


func _process(delta: float) -> void:
	_pulse_time += delta
	var prev_has := _has_target
	var prev_rect := _target_rect
	_has_target = false

	if _manager != null and _manager.is_active():
		var ctrl: Control = _manager.get_active_highlight_control()
		if ctrl != null and is_instance_valid(ctrl) and ctrl.is_visible_in_tree():
			var rect := ctrl.get_global_rect()
			if rect.size.x > 0.0 and rect.size.y > 0.0:
				_target_rect = rect
				_has_target = true

	if _has_target or prev_has != _has_target or prev_rect != _target_rect:
		queue_redraw()


func _draw() -> void:
	if not _has_target:
		return
	var wave := 0.5 + 0.5 * sin(_pulse_time * 4.0)
	var pad := 3.0 + wave * 3.0
	var alpha := 0.62 + wave * 0.38
	var rect := _target_rect.grow(pad)

	var col := Color(GOLD.r, GOLD.g, GOLD.b, alpha)
	draw_rect(rect, col, false, BORDER_WIDTH, true)

	# 轻柔外晕描边
	var outer := rect.grow(2.5)
	draw_rect(outer, Color(GOLD.r, GOLD.g, GOLD.b, alpha * 0.28), false, 1.5, true)

	# 轻量指示箭头（目标上方居中，若靠近顶边则放到下方）
	var arrow_up := rect.position.y > 28.0
	var tip_x := rect.position.x + rect.size.x * 0.5
	var tip_y := (rect.position.y - 4.0) if arrow_up else (rect.position.y + rect.size.y + 4.0)
	var dir := -1.0 if arrow_up else 1.0
	var bob := wave * 4.0 * dir
	var tri := PackedVector2Array([
		Vector2(tip_x, tip_y + bob),
		Vector2(tip_x - 7.0, tip_y + 10.0 * dir + bob),
		Vector2(tip_x + 7.0, tip_y + 10.0 * dir + bob),
	])
	draw_colored_polygon(tri, col)
