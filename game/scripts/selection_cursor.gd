extends Node2D
class_name SelectionCursor

const TILE_PX := 16.0

var active_power: int = -1
var hover_world_px: Vector2 = Vector2.ZERO
var selected_world_px: Vector2 = Vector2.ZERO
var has_selection: bool = false

func _process(_delta: float) -> void:
	queue_redraw()

func _draw() -> void:
	if has_selection:
		draw_arc(selected_world_px, 12.0, 0.0, TAU, 28, Color(1.0, 0.92, 0.35, 0.95), 2.0, true)

	if active_power == 0:
		# 聚灵 R=6.0
		draw_circle(hover_world_px, 6.0 * TILE_PX, Color(0.25, 0.92, 0.78, 0.14))
		draw_arc(hover_world_px, 6.0 * TILE_PX, 0.0, TAU, 48, Color(0.25, 0.95, 0.80, 0.85), 2.0, true)
	elif active_power == 1:
		# 天雷 外圈R=5.0 + 内圈毁伤r=1.8
		draw_circle(hover_world_px, 5.0 * TILE_PX, Color(0.95, 0.82, 0.25, 0.12))
		draw_arc(hover_world_px, 5.0 * TILE_PX, 0.0, TAU, 48, Color(1.0, 0.88, 0.30, 0.90), 2.0, true)
		draw_circle(hover_world_px, 1.8 * TILE_PX, Color(0.95, 0.20, 0.20, 0.22))
		draw_arc(hover_world_px, 1.8 * TILE_PX, 0.0, TAU, 32, Color(1.0, 0.25, 0.25, 0.95), 2.2, true)
	elif active_power == 2:
		# 启迪 R=8.0
		draw_circle(hover_world_px, 8.0 * TILE_PX, Color(0.72, 0.55, 1.0, 0.12))
		draw_arc(hover_world_px, 8.0 * TILE_PX, 0.0, TAU, 56, Color(0.82, 0.65, 1.0, 0.85), 2.0, true)
