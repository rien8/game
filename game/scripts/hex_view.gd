extends Node2D
## P4.5 战棋六边形棋盘渲染（Node2D，只在动作后 refresh() 重建数据，不逐帧重算）。
##
## 坐标口径（与核心 / DahuangBattle 一致）：
##   * 对外一律 odd-r offset：(x, y) = (col, row)，棋盘为尖顶（pointy-top）六边形；
##   * axial 换算：q = col - (row >> 1)，r = row（row >> 1 == floor(row/2)，对负数同样成立，
##     与 core/base/hex.h 的 hex_from_offset 完全同口径）；
##   * 像素换算（hex_size = 顶点半径 R = 36）：
##       px.x = sqrt(3) * R * (col + 0.5 * (row & 1))
##       px.y = 1.5 * R * row
##     反算先得到浮点 axial，再 cube-round 回整数 axial，最后转回 odd-r offset。
##   * hex_distance 用 axial 三轴差绝对值和的一半（dq/dr/ds）。
##
## 绘制层：地块（地形底色 / 高度压暗+小数字 / blocks 斜纹 / 元素色点 / 撤离格金菱）
##         → 高亮层（可达翠玉 / 射程朱砂 / 技能范围紫 / 当前单位金边 / 悬停白描）
##         → 单位层（我方鎏金圆 / 敌方朱砂菱 / 眩晕星号 / 防御盾形 / 撤离半透明 / HP 条）。
##
## 输入：左键点格 → tile_clicked；悬停 → tile_hovered；左键拖拽 = 平移；滚轮 = 缩放（0.6~1.6）。
## 视图由本节点自己持有 position/scale，tactics_scene 只负责在布局变化时调用 fit_to_view()。

signal tile_clicked(x: int, y: int)
signal tile_hovered(x: int, y: int)

## 六边形顶点半径（px）。棋盘格中心间距：横向 sqrt(3)*R，纵向 1.5*R（尖顶）。
const HEX_RADIUS := 36.0
const SQRT3 := 1.7320508075688772935
const ZOOM_MIN := 0.6
const ZOOM_MAX := 1.6
const ZOOM_STEP := 1.12
const DRAG_THRESHOLD := 4.0
const BOARD_MARGIN := 12.0
const FONT_HINT_SIZE := 10
const FONT_UNIT_SIZE := 13
const FONT_STATUS_SIZE := 15

## 地形底色（0 Plain / 1 Forest / 2 Hill / 3 Water / 4 Swamp / 5 Lava / 6 Rock）。
const TERRAIN_COLORS: Array = [
	Color(0.843, 0.807, 0.718), # 宣纸浅：平原
	Color(0.196, 0.302, 0.231), # 墨绿：林地
	Color(0.545, 0.486, 0.365), # 土黄：丘陵
	Color(0.153, 0.243, 0.302), # 深墨：水域
	Color(0.345, 0.388, 0.310), # 灰绿：沼泽
	Color(0.400, 0.216, 0.157), # 焦褐：熔岩
	Color(0.271, 0.278, 0.263), # 岩灰：山岩（不可通行）
]
const TERRAIN_NAMES: Array = ["平原", "林地", "丘陵", "水域", "沼泽", "熔岩", "岩壁"]

## 元素状态（0 None / 1 Soaked 积水 / 2 Burning 燃烧 / 3 Poisoned 毒雾）。
const ELEMENT_COLORS: Array = [
	Color(0.0, 0.0, 0.0, 0.0),
	Color(0.286, 0.565, 0.784), # 积水：青蓝
	Color(0.878, 0.392, 0.180), # 燃烧：丹橙
	Color(0.498, 0.749, 0.498), # 毒雾：瘴绿
]
const ELEMENT_NAMES: Array = ["无", "积水", "燃烧", "毒雾"]

const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const CINNABAR := Color("#C84B31")
const JADE := Color("#4EA88F")
const PURPLE := Color("#A88ED8")
const INK := Color("#121417")
const OUTLINE := Color(0.055, 0.063, 0.071, 0.62)
const PLAYER_FILL := Color(0.831, 0.706, 0.459)
const ENEMY_FILL := Color(0.784, 0.294, 0.192)

var hex_size := HEX_RADIUS

var _battle = null
var _font: Font = null
var _tiles: Array = [] # Array[Dictionary]，行主序 index = y * width + x
var _units: Array = [] # Array[Dictionary]，来自 unit_info + 派生 tile 字段
var _unit_by_id := {}
var _w := 0
var _h := 0
var _reachable := {} # Vector2i -> true
var _attack_range := {} # Vector2i -> true
var _skill_range := {} # Vector2i -> true
var _hover := Vector2i(-1, -1)
var _highlight_unit_id := -1
var _frame_size := Vector2(800.0, 600.0)
var _zoom := 1.0
var _dragging := false
var _drag_moved := false
var _drag_accum := 0.0


# ---------------------------------------------------------------------------
# 对外接口
# ---------------------------------------------------------------------------

func set_battle(battle) -> void:
	_battle = battle
	_highlight_unit_id = -1
	refresh()


func set_font(font: Font) -> void:
	_font = font
	queue_redraw()


## 只在动作 / 指令后调用：重建地块与单位快照（不是每帧）。
func refresh() -> void:
	_tiles.clear()
	_units.clear()
	_unit_by_id.clear()
	_w = 0
	_h = 0
	if _battle != null:
		_w = int(_battle.width())
		_h = int(_battle.height())
		for y in range(_h):
			for x in range(_w):
				var tile = _battle.tile_info(x, y)
				_tiles.append(tile if tile is Dictionary else {})
		var count := int(_battle.unit_count())
		for index in range(count):
			var info = _battle.unit_info(index)
			if not (info is Dictionary) or info.is_empty():
				continue
			info["tile"] = Vector2i(int(info.get("x", 0)), int(info.get("y", 0)))
			_units.append(info)
			_unit_by_id[int(info.get("id", -1))] = info
	_rebuild_ranges()
	queue_redraw()


## 高亮某个单位（可达 / 射程按该单位算；默认当前单位）。
func set_highlight(unit_id: int) -> void:
	_highlight_unit_id = unit_id
	_rebuild_ranges()
	queue_redraw()


## 技能预览范围（紫色），cells = 交错 [x, y, ...]；传空清空。
func set_skill_highlight(cells: PackedInt32Array) -> void:
	_skill_range.clear()
	var index := 0
	while index + 1 < cells.size():
		_skill_range[Vector2i(cells[index], cells[index + 1])] = true
		index += 2
	queue_redraw()


func clear_skill_highlight() -> void:
	if _skill_range.is_empty():
		queue_redraw()
		return
	_skill_range.clear()
	queue_redraw()


func tile_count() -> int:
	return _tiles.size()


func unit_marker_count() -> int:
	return _units.size()


func current_unit_id() -> int:
	return int(_battle.current_unit_id()) if _battle != null else -1


func hover_tile() -> Vector2i:
	return _hover


func get_zoom() -> float:
	return _zoom


func view_size() -> Vector2:
	return _frame_size


func tile_center(x: int, y: int) -> Vector2:
	return tile_to_px(x, y)


## odd-r offset -> 像素（返回该格中心点）。
func tile_to_px(tile_x: int, tile_y: int) -> Vector2:
	return Vector2(
		SQRT3 * hex_size * (float(tile_x) + 0.5 * float(tile_y & 1)),
		1.5 * hex_size * float(tile_y)
	)


## 像素 -> odd-r offset；越界返回 (-1, -1)。
func px_to_tile(px: Vector2) -> Vector2i:
	var q := (SQRT3 / 3.0 * px.x - px.y / 3.0) / hex_size
	var r := (2.0 * px.y / 3.0) / hex_size
	var s := -q - r
	var rq := roundi(q)
	var rr := roundi(r)
	var rs := roundi(s)
	var dq := absf(q - float(rq))
	var dr := absf(r - float(rr))
	var ds := absf(s - float(rs))
	if dq > dr and dq > ds:
		rq = -rr - rs
	elif dr > ds:
		rr = -rq - rs
	var row := rr
	var col := rq + (rr >> 1)
	if col < 0 or col >= _w or row < 0 or row >= _h:
		return Vector2i(-1, -1)
	return Vector2i(col, row)


## odd-r offset 六角距离（q = col - (row >> 1)，三轴差绝对值和的一半）。
static func odd_r_distance(ax: int, ay: int, bx: int, by: int) -> int:
	var aq := ax - (ay >> 1)
	var bq := bx - (by >> 1)
	var dq := aq - bq
	var dr := ay - by
	var ds := (-aq - ay) - (-bq - by)
	return (absi(dq) + absi(dr) + absi(ds)) >> 1


func hex_distance(ax: int, ay: int, bx: int, by: int) -> int:
	return odd_r_distance(ax, ay, bx, by)


## 全部地块（含六边形外接矩形）的像素包围盒，用于初始适配 / 平移夹取。
func board_pixel_rect() -> Rect2:
	if _w <= 0 or _h <= 0:
		return Rect2()
	var min_center := Vector2(INF, INF)
	var max_center := Vector2(-INF, -INF)
	for y in range(_h):
		for x in range(_w):
			var center := tile_to_px(x, y)
			min_center = Vector2(minf(min_center.x, center.x), minf(min_center.y, center.y))
			max_center = Vector2(maxf(max_center.x, center.x), maxf(max_center.y, center.y))
	var half_w := SQRT3 * hex_size * 0.5
	var min_corner := min_center - Vector2(half_w, hex_size)
	var max_corner := max_center + Vector2(half_w, hex_size)
	var rect := Rect2(min_corner, max_corner - min_corner)
	return rect.grow(BOARD_MARGIN)


func set_view_size(size: Vector2) -> void:
	_frame_size = Vector2(maxf(size.x, 1.0), maxf(size.y, 1.0))
	_clamp_view()


## 把整张棋盘按比例缩放到视口内并居中（0.6~1.6 夹取）。
func fit_to_view(size: Vector2, padding_ratio: float = 0.94) -> void:
	set_view_size(size)
	var rect := board_pixel_rect()
	if rect.size.x <= 0.0 or rect.size.y <= 0.0:
		return
	var fit := minf(
		_frame_size.x * padding_ratio / rect.size.x,
		_frame_size.y * padding_ratio / rect.size.y
	)
	_zoom = clampf(fit, ZOOM_MIN, ZOOM_MAX)
	scale = Vector2(_zoom, _zoom)
	position = -rect.position * _zoom + (_frame_size - rect.size * _zoom) * 0.5
	_clamp_view()
	queue_redraw()


func zoom_by(factor: float) -> void:
	var target := clampf(_zoom * factor, ZOOM_MIN, ZOOM_MAX)
	if is_equal_approx(target, _zoom):
		return
	# 以视口中心为锚点缩放，避免棋盘跑飞。
	var center := _frame_size * 0.5
	var anchor_local := (center - position) / _zoom
	_zoom = target
	scale = Vector2(_zoom, _zoom)
	position = center - anchor_local * _zoom
	_clamp_view()
	queue_redraw()


func set_zoom(target_zoom: float) -> void:
	target_zoom = clampf(target_zoom, ZOOM_MIN, ZOOM_MAX)
	if is_equal_approx(target_zoom, _zoom):
		return
	var center := _frame_size * 0.5
	var anchor_local := (center - position) / _zoom
	_zoom = target_zoom
	scale = Vector2(_zoom, _zoom)
	position = center - anchor_local * _zoom
	_clamp_view()
	queue_redraw()


## 把某格移到视口中心（可选同时设定缩放）。
func center_on_tile(tile_x: int, tile_y: int, target_zoom: float = -1.0) -> void:
	if target_zoom > 0.0:
		_zoom = clampf(target_zoom, ZOOM_MIN, ZOOM_MAX)
		scale = Vector2(_zoom, _zoom)
	position = _frame_size * 0.5 - tile_to_px(tile_x, tile_y) * _zoom
	_clamp_view()
	queue_redraw()


# ---------------------------------------------------------------------------
# 高亮数据
# ---------------------------------------------------------------------------

func _rebuild_ranges() -> void:
	_reachable.clear()
	_attack_range.clear()
	if _battle == null:
		return
	var unit_id := _highlight_unit_id
	if unit_id < 0:
		unit_id = int(_battle.current_unit_id())
	if unit_id < 0:
		return
	var reachable: PackedInt32Array = _battle.reachable(unit_id)
	var index := 0
	while index + 1 < reachable.size():
		_reachable[Vector2i(reachable[index], reachable[index + 1])] = true
		index += 2
	var attack_range: PackedInt32Array = _battle.attack_range(unit_id)
	index = 0
	while index + 1 < attack_range.size():
		_attack_range[Vector2i(attack_range[index], attack_range[index + 1])] = true
		index += 2


func _clamp_view() -> void:
	if _w <= 0 or _h <= 0:
		return
	var rect := board_pixel_rect()
	var scaled := Rect2(rect.position * _zoom, rect.size * _zoom)
	var visible := Rect2(position + scaled.position, scaled.size)
	var keep := Vector2(minf(120.0, scaled.size.x * 0.5), minf(120.0, scaled.size.y * 0.5))
	if scaled.size.x <= _frame_size.x:
		visible.position.x = (_frame_size.x - visible.size.x) * 0.5
	else:
		visible.position.x = clampf(
			visible.position.x, keep.x - visible.size.x, _frame_size.x - keep.x
		)
	if scaled.size.y <= _frame_size.y:
		visible.position.y = (_frame_size.y - visible.size.y) * 0.5
	else:
		visible.position.y = clampf(
			visible.position.y, keep.y - visible.size.y, _frame_size.y - keep.y
		)
	position = visible.position - scaled.position
	queue_redraw()


# ---------------------------------------------------------------------------
# 输入：点格 / 悬停 / 拖拽平移 / 滚轮缩放
# ---------------------------------------------------------------------------

func _unhandled_input(event: InputEvent) -> void:
	if _battle == null or _tiles.is_empty():
		return
	if event is InputEventMouseButton:
		var button := event as InputEventMouseButton
		match button.button_index:
			MOUSE_BUTTON_WHEEL_UP:
				if button.pressed:
					zoom_by(ZOOM_STEP)
					get_viewport().set_input_as_handled()
			MOUSE_BUTTON_WHEEL_DOWN:
				if button.pressed:
					zoom_by(1.0 / ZOOM_STEP)
					get_viewport().set_input_as_handled()
			MOUSE_BUTTON_LEFT:
				if button.pressed:
					_dragging = true
					_drag_moved = false
					_drag_accum = 0.0
				elif _dragging:
					_dragging = false
					if not _drag_moved:
						var tile := _tile_under_mouse()
						if tile.x >= 0:
							tile_clicked.emit(tile.x, tile.y)
							get_viewport().set_input_as_handled()
					_drag_moved = false
	elif event is InputEventMouseMotion:
		var motion := event as InputEventMouseMotion
		if _dragging:
			_drag_accum += motion.relative.length()
			if not _drag_moved and _drag_accum > DRAG_THRESHOLD:
				_drag_moved = true
			if _drag_moved:
				position += motion.relative
				_clamp_view()
		else:
			var tile := _tile_under_mouse()
			if tile != _hover:
				_hover = tile
				tile_hovered.emit(tile.x, tile.y)
				queue_redraw()


func _tile_under_mouse() -> Vector2i:
	return px_to_tile(to_local(get_global_mouse_position()))


# ---------------------------------------------------------------------------
# 绘制
# ---------------------------------------------------------------------------

func _draw() -> void:
	if _tiles.is_empty():
		return
	_draw_tiles()
	_draw_highlights()
	_draw_units()
	_draw_hover()


func _draw_tiles() -> void:
	var font := _active_font()
	for y in range(_h):
		for x in range(_w):
			var tile: Dictionary = _tiles[y * _w + x]
			var center := tile_to_px(x, y)
			var points := _hex_points(center)
			var terrain := int(tile.get("terrain", 0))
			var height := int(tile.get("height", 0))
			var blocks := bool(tile.get("blocks", false))
			var base: Color = TERRAIN_COLORS[clampi(terrain, 0, TERRAIN_COLORS.size() - 1)]
			var fill := base.darkened(0.105 * float(height))
			if blocks:
				fill = fill.darkened(0.16)
			# 高台阴影（高度用阴影偏移 + 右上角小数字双重提示）。
			if height > 0:
				var shadow := PackedVector2Array()
				var offset := Vector2(2.0 + 1.5 * float(height), 3.0 + 1.5 * float(height))
				for point in points:
					shadow.append(point + offset)
				draw_colored_polygon(shadow, Color(0.0, 0.0, 0.0, 0.22))
			draw_colored_polygon(points, fill)
			draw_polyline(_closed(points), OUTLINE, 1.0)
			# 地块细纹：林地横纹 / 水域波纹 / 沼泽点纹，让地形可辨。
			_draw_terrain_texture(terrain, center, fill)
			if blocks:
				for k in range(3):
					var dy := (float(k) - 1.0) * 0.30 * hex_size
					var half := 0.58 * hex_size
					draw_line(
						center + Vector2(-half, dy + 0.10 * hex_size),
						center + Vector2(half, dy - 0.10 * hex_size),
						Color(0.05, 0.05, 0.06, 0.35),
						2.0
					)
				draw_polyline(_closed(points), Color(0.10, 0.10, 0.11, 0.85), 2.0)
			if height > 0 and font != null:
				draw_string(
					font,
					center + Vector2(hex_size * 0.34, -hex_size * 0.42),
					str(height),
					HORIZONTAL_ALIGNMENT_LEFT,
					-1,
					FONT_HINT_SIZE,
					Color(0.09, 0.09, 0.10, 0.78)
				)
			var element := int(tile.get("element", 0))
			if element > 0 and element < ELEMENT_COLORS.size():
				draw_circle(
					center + Vector2(-hex_size * 0.42, hex_size * 0.34),
					4.0,
					ELEMENT_COLORS[element]
				)
			if terrain == 5: # 熔岩：额外火星点
				draw_circle(
					center + Vector2(hex_size * 0.34, hex_size * 0.42),
					3.0,
					Color(0.96, 0.52, 0.22, 0.9)
				)
			# 撤离格（棋盘边缘）：金菱提示，可站上去后按「撤离」。
			if x == 0 or y == 0 or x == _w - 1 or y == _h - 1:
				_draw_diamond(
					center + Vector2(-hex_size * 0.46, -hex_size * 0.44),
					4.0,
					Color(GOLD.r, GOLD.g, GOLD.b, 0.85)
				)


func _draw_terrain_texture(terrain: int, center: Vector2, fill: Color) -> void:
	match terrain:
		1: # 林地：三笔墨绿横纹
			for k in range(3):
				var y := center.y + (float(k) - 1.0) * 7.0
				draw_line(
					Vector2(center.x - 10.0, y),
					Vector2(center.x + 10.0, y - 2.0),
					fill.lightened(0.18),
					1.5
				)
		3: # 水域：两道波纹
			for k in range(2):
				var y := center.y + (float(k) - 0.5) * 9.0
				draw_arc(
					Vector2(center.x, y), 11.0, PI * 0.15, PI * 0.85, 8, fill.lightened(0.22), 1.5
				)
		4: # 沼泽：散点
			for k in range(4):
				var px := center.x - 8.0 + float(k % 2) * 16.0
				var py := center.y - 6.0 + float(k >> 1) * 12.0
				draw_circle(Vector2(px, py), 1.6, fill.lightened(0.20))


func _draw_highlights() -> void:
	for key in _reachable.keys():
		var center := tile_to_px(key.x, key.y)
		var points := _hex_points(center)
		draw_colored_polygon(points, Color(JADE.r, JADE.g, JADE.b, 0.22))
		draw_polyline(_closed(points), Color(JADE.r, JADE.g, JADE.b, 0.72), 1.5)
	for key in _attack_range.keys():
		var center := tile_to_px(key.x, key.y)
		var points := _hex_points(center)
		draw_colored_polygon(points, Color(CINNABAR.r, CINNABAR.g, CINNABAR.b, 0.18))
		draw_polyline(_closed(points), Color(CINNABAR.r, CINNABAR.g, CINNABAR.b, 0.62), 1.5)
	for key in _skill_range.keys():
		var center := tile_to_px(key.x, key.y)
		var points := _hex_points(center)
		draw_colored_polygon(points, Color(PURPLE.r, PURPLE.g, PURPLE.b, 0.24))
		draw_polyline(_closed(points), Color(PURPLE.r, PURPLE.g, PURPLE.b, 0.85), 1.8)
	# 当前高亮单位：金边 + 顶部小三角。
	var unit_id := _highlight_unit_id
	if unit_id < 0 and _battle != null:
		unit_id = int(_battle.current_unit_id())
	if _unit_by_id.has(unit_id):
		var info: Dictionary = _unit_by_id[unit_id]
		var center := tile_to_px(int(info["x"]), int(info["y"]))
		draw_polyline(_closed(_hex_points(center)), GOLD, 3.0)
		var pointer := PackedVector2Array([
			center + Vector2(-6.0, -hex_size * 0.92),
			center + Vector2(6.0, -hex_size * 0.92),
			center + Vector2(0.0, -hex_size * 0.72),
		])
		draw_colored_polygon(pointer, GOLD)


func _draw_units() -> void:
	var font := _active_font()
	for info in _units:
		var hp := int(info.get("hp", 0))
		var extracted := bool(info.get("extracted", false))
		if hp <= 0 and not extracted:
			continue
		var center := tile_to_px(int(info.get("x", 0)), int(info.get("y", 0)))
		var team := int(info.get("team", 1))
		var alpha := 0.35 if extracted else 1.0
		var fill := PLAYER_FILL if team == 0 else ENEMY_FILL
		var outline := Color(INK.r, INK.g, INK.b, 0.9 * alpha)
		var name := String(info.get("name", "?"))
		var glyph := name.substr(0, 1) if not name.is_empty() else "?"
		var is_current := int(info.get("id", -1)) == current_unit_id()
		# 当前单位：外圈金弧。
		if is_current and not extracted:
			draw_arc(center, hex_size * 0.56, 0.0, TAU, 32, GOLD, 2.5)
		if team == 0:
			draw_circle(center, 15.0, Color(fill.r, fill.g, fill.b, alpha))
			draw_arc(center, 15.0, 0.0, TAU, 28, outline, 2.0)
		else:
			_draw_diamond(center, 17.0, Color(fill.r, fill.g, fill.b, alpha))
			_draw_diamond_outline(center, 17.0, outline)
		# 中文首字：我方墨字，敌方宣纸字。
		if font != null:
			var text_color := Color(INK.r, INK.g, INK.b, alpha) if team == 0 \
				else Color(PAPER.r, PAPER.g, PAPER.b, alpha)
			var text_size := font.get_string_size(
				glyph, HORIZONTAL_ALIGNMENT_LEFT, -1, FONT_UNIT_SIZE
			)
			draw_string(
				font,
				center + Vector2(-text_size.x * 0.5, text_size.y * 0.36),
				glyph,
				HORIZONTAL_ALIGNMENT_LEFT,
				-1,
				FONT_UNIT_SIZE,
				text_color
			)
		# 飞行标记：上方小翼。
		if bool(info.get("flying", false)):
			var wing := PackedVector2Array([
				center + Vector2(-9.0, -20.0),
				center + Vector2(0.0, -25.0),
				center + Vector2(9.0, -20.0),
			])
			draw_colored_polygon(wing, Color(PAPER.r, PAPER.g, PAPER.b, 0.85 * alpha))
		# 眩晕：星号（上方）。
		if bool(info.get("stunned", false)):
			if font != null:
				draw_string(
					font,
					center + Vector2(6.0, -16.0),
					"*",
					HORIZONTAL_ALIGNMENT_LEFT,
					-1,
					20,
					Color(1.0, 0.86, 0.36, alpha)
				)
		# 防御：盾形（左下）。
		if bool(info.get("defending", false)):
			var shield := PackedVector2Array([
				center + Vector2(-25.0, -2.0),
				center + Vector2(-25.0, -8.0),
				center + Vector2(-19.5, -12.0),
				center + Vector2(-14.0, -8.0),
				center + Vector2(-14.0, -2.0),
				center + Vector2(-19.5, 4.0),
			])
			draw_colored_polygon(shield, Color(0.55, 0.72, 0.86, 0.92 * alpha))
			draw_polyline(_closed(shield), Color(0.16, 0.24, 0.32, alpha), 1.5)
		# Boss 标记：外圈朱砂虚环。
		if bool(info.get("is_boss", false)):
			draw_arc(center, 21.0, 0.0, TAU, 32, Color(CINNABAR.r, CINNABAR.g, CINNABAR.b, alpha), 2.0)
		# HP 条（单位下方，绿→红）。
		var hp_max := maxi(1, int(info.get("hp_max", 1)))
		var ratio := clampf(float(hp) / float(hp_max), 0.0, 1.0)
		var bar_pos := center + Vector2(-17.0, 19.0)
		var bar_size := Vector2(34.0, 5.0)
		draw_rect(Rect2(bar_pos - Vector2.ONE, bar_size + Vector2(2.0, 2.0)), Color(0, 0, 0, 0.55 * alpha))
		draw_rect(Rect2(bar_pos, bar_size), Color(0.09, 0.10, 0.11, 0.9 * alpha))
		var hp_color := Color(0.78, 0.24, 0.18).lerp(Color(0.30, 0.72, 0.42), ratio)
		draw_rect(Rect2(bar_pos, Vector2(bar_size.x * ratio, bar_size.y)), Color(hp_color.r, hp_color.g, hp_color.b, alpha))


func _draw_hover() -> void:
	if _hover.x < 0:
		return
	var points := _hex_points(tile_to_px(_hover.x, _hover.y))
	draw_polyline(_closed(points), Color(1.0, 1.0, 1.0, 0.92), 2.0)


# ---------------------------------------------------------------------------
# 几何 / 颜色小工具
# ---------------------------------------------------------------------------

func _hex_points(center: Vector2) -> PackedVector2Array:
	var points := PackedVector2Array()
	for index in range(6):
		var angle := deg_to_rad(60.0 * float(index) - 30.0)
		points.append(center + Vector2(cos(angle), sin(angle)) * hex_size)
	return points


func _closed(points: PackedVector2Array) -> PackedVector2Array:
	var closed := PackedVector2Array(points)
	if closed.size() > 0:
		closed.append(closed[0])
	return closed


func _draw_diamond(center: Vector2, radius: float, color: Color) -> void:
	draw_colored_polygon(
		PackedVector2Array([
			center + Vector2(0.0, -radius),
			center + Vector2(radius, 0.0),
			center + Vector2(0.0, radius),
			center + Vector2(-radius, 0.0),
		]),
		color
	)


func _draw_diamond_outline(center: Vector2, radius: float, color: Color) -> void:
	var points := PackedVector2Array([
		center + Vector2(0.0, -radius),
		center + Vector2(radius, 0.0),
		center + Vector2(0.0, radius),
		center + Vector2(-radius, 0.0),
	])
	draw_polyline(_closed(points), color, 2.0)


func _active_font() -> Font:
	if _font != null:
		return _font
	return ThemeDB.fallback_font


## 地块快照（冒烟 / 截图脚本断言用）。
func tile_snapshot(x: int, y: int) -> Dictionary:
	if x < 0 or x >= _w or y < 0 or y >= _h:
		return {}
	return _tiles[y * _w + x]


## 单位快照（按 id）。
func unit_snapshot(unit_id: int) -> Dictionary:
	if _unit_by_id.has(unit_id):
		return _unit_by_id[unit_id]
	return {}
