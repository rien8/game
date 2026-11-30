extends Node
class_name EntityRenderer

const TILE_PX := 16.0
const BUBBLE_POOL_SIZE := 24
const ZOOM_CLOSEUP_THRESHOLD := 1.15

const ACTION_FORAGE := 1
const ACTION_FLEE := 2
const ACTION_RITUAL := 4
const DEFAULT_HUMAN_SHEET := preload("res://assets/sprites/human_4x4_sheet.png")

@export_group("External SpriteSheet Slots (Optional)")
@export var human_spritesheet: Texture2D = null
@export var beast_spritesheet: Texture2D = null
@export var totem_spritesheet: Texture2D = null

@export_group("SpriteSheet Grid Contract")
@export var sheet_cols_frames: int = 4
@export var sheet_rows_per_variant: int = 4
@export var anim_fps: float = 6.0

@export_group("Scene MultiMesh Nodes")
@export var human_multimesh: MultiMeshInstance2D
@export var beast_multimesh: MultiMeshInstance2D
@export var totem_multimesh: MultiMeshInstance2D

const TRIBE_COLORS: Array[Color] = [
	Color(0.28, 0.78, 0.92), Color(0.95, 0.72, 0.25), Color(0.55, 0.88, 0.42), Color(0.92, 0.48, 0.65),
	Color(0.68, 0.58, 0.96), Color(0.98, 0.55, 0.30), Color(0.32, 0.90, 0.72), Color(0.96, 0.90, 0.38),
	Color(0.42, 0.62, 0.98), Color(0.86, 0.44, 0.92), Color(0.72, 0.92, 0.28), Color(0.96, 0.68, 0.68),
	Color(0.38, 0.82, 0.56), Color(0.88, 0.76, 0.52), Color(0.60, 0.80, 0.98), Color(0.98, 0.82, 0.52),
]

var _bubble_pool: Array[Sprite2D] = []
var _bubble_tex_forage: ImageTexture
var _bubble_tex_flee: ImageTexture
var _bubble_tex_ritual: ImageTexture
var _macro_overlay: MacroLodOverlay

var _cached_entities: PackedFloat32Array = PackedFloat32Array()
var _cached_tribes: PackedFloat32Array = PackedFloat32Array()
var _lod_time: float = 0.0

class MacroLodOverlay:
	extends Node2D

	var macro_active: bool = false
	var anim_time: float = 0.0
	var tribe_points: PackedVector2Array = PackedVector2Array()
	var danger_points: PackedVector2Array = PackedVector2Array()

	func _draw() -> void:
		if not macro_active:
			return
		# 宏观表现 1：部族祭祀升腾的香槟金 (#D4B475) 香火微粒
		var gold := Color(0.831, 0.706, 0.459, 0.72)
		for i in range(tribe_points.size()):
			var center := tribe_points[i]
			for k in range(3):
				var t := fposmod(anim_time * 0.55 + float(i) * 0.31 + float(k) * 0.33, 1.0)
				var drift_x := sin(anim_time * 2.2 + float(k) * 2.1 + float(i)) * 4.5
				var pos := center + Vector2(drift_x, -8.0 - t * 22.0)
				var alpha := (1.0 - t) * 0.78
				draw_circle(pos, 2.2 + (1.0 - t) * 1.4, Color(gold.r, gold.g, gold.b, alpha))

		# 宏观表现 2：高危逃窜 / 大妖兽潮时的印泥朱 (#C84B31) 预警波纹
		var cinnabar := Color(0.784, 0.294, 0.192, 0.85)
		for i in range(danger_points.size()):
			var center := danger_points[i]
			var phase := fposmod(anim_time * 1.1 + float(i) * 0.23, 1.0)
			var radius := 8.0 + phase * 26.0
			var alpha := (1.0 - phase) * 0.72
			draw_arc(center, radius, 0.0, TAU, 24, Color(cinnabar.r, cinnabar.g, cinnabar.b, alpha), 1.8)

func setup() -> void:
	var h_tex: Texture2D = human_spritesheet if human_spritesheet != null else DEFAULT_HUMAN_SHEET
	_init_mm(human_multimesh, 1200, h_tex, 4.0)
	_init_mm(beast_multimesh, 256, beast_spritesheet, 12.0)
	_init_mm(totem_multimesh, 32, totem_spritesheet, 4.0)
	_ensure_lod_nodes()

func _ensure_lod_nodes() -> void:
	if _bubble_tex_forage == null:
		_bubble_tex_forage = _make_bubble_texture(Color(0.32, 0.72, 0.38))
		_bubble_tex_flee = _make_bubble_texture(Color(0.784, 0.294, 0.192))
		_bubble_tex_ritual = _make_bubble_texture(Color(0.831, 0.706, 0.459))

	var host := human_multimesh.get_parent() if human_multimesh != null else self
	if _bubble_pool.is_empty() and host != null:
		for i in range(BUBBLE_POOL_SIZE):
			var sp := Sprite2D.new()
			sp.z_index = 6
			sp.visible = false
			sp.scale = Vector2(0.85, 0.85)
			host.add_child(sp)
			_bubble_pool.append(sp)

	if _macro_overlay == null and host != null:
		_macro_overlay = MacroLodOverlay.new()
		_macro_overlay.z_index = 6
		host.add_child(_macro_overlay)

func _make_bubble_texture(glyph_col: Color) -> ImageTexture:
	var img := Image.create(12, 12, false, Image.FORMAT_RGBA8)
	img.fill(Color(0, 0, 0, 0))
	var paper := Color(0.95, 0.91, 0.82, 0.90)
	var border := Color(0.18, 0.15, 0.12, 0.85)
	for y in range(12):
		for x in range(12):
			var dx := float(x) - 5.5
			var dy := float(y) - 5.5
			var r := sqrt(dx * dx + dy * dy)
			if r <= 4.2:
				img.set_pixel(x, y, paper)
			elif r <= 5.2:
				img.set_pixel(x, y, border)
	for y in range(4, 8):
		for x in range(4, 8):
			img.set_pixel(x, y, glyph_col)
	return ImageTexture.create_from_image(img)

func _init_mm(mm_inst: MultiMeshInstance2D, max_count: int, ext_tex: Texture2D, total_rows: float) -> void:
	if mm_inst == null:
		return
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_2D
	mm.use_colors = true
	mm.use_custom_data = true
	var qm := QuadMesh.new()
	var quad_sz := 28.0 if ext_tex != null else TILE_PX
	qm.size = Vector2(quad_sz, quad_sz)
	mm.mesh = qm
	mm.instance_count = max_count
	mm.visible_instance_count = 0
	mm_inst.multimesh = mm

	if ext_tex != null:
		mm_inst.texture = ext_tex
	if mm_inst.material is ShaderMaterial:
		var mat := mm_inst.material.duplicate() as ShaderMaterial
		mm_inst.material = mat
		mat.set_shader_parameter("use_external_texture", ext_tex != null)
		mat.set_shader_parameter("sheet_cols_frames", sheet_cols_frames)
		mat.set_shader_parameter("sheet_rows_per_variant", sheet_rows_per_variant)
		mat.set_shader_parameter("anim_fps", anim_fps)
		mat.set_shader_parameter("total_sheet_rows", total_rows)

func update_entities(entity_floats: PackedFloat32Array) -> void:
	_cached_entities = entity_floats
	if human_multimesh == null or beast_multimesh == null:
		return
	var h_mm := human_multimesh.multimesh
	var b_mm := beast_multimesh.multimesh
	var h_idx := 0
	var b_idx := 0
	var total := entity_floats.size() / 10

	for i in range(total):
		var base := i * 10
		var px := entity_floats[base + 0] * TILE_PX
		var py := entity_floats[base + 1] * TILE_PX
		var sc := entity_floats[base + 2]
		var e_type := entity_floats[base + 3]
		var col := Color(entity_floats[base + 4], entity_floats[base + 5], entity_floats[base + 6], 1.0)
		var facing := entity_floats[base + 7]
		var action_val := entity_floats[base + 8]
		var packed := int(round(entity_floats[base + 9]))

		var flags := packed & 0xF
		var phase := float((packed >> 4) & 0xFF) / 255.0
		var scale_x := -sc if int(round(facing)) == 1 else sc

		var xform := Transform2D(0.0, Vector2(scale_x, sc), 0.0, Vector2(px, py))
		var custom := Color(action_val / 8.0, (e_type + facing * 8.0) / 32.0, phase, float(flags) / 16.0)

		if e_type < 1.5:
			if h_idx < h_mm.instance_count:
				h_mm.set_instance_transform_2d(h_idx, xform)
				h_mm.set_instance_color(h_idx, col)
				h_mm.set_instance_custom_data(h_idx, custom)
				h_idx += 1
		else:
			if b_idx < b_mm.instance_count:
				b_mm.set_instance_transform_2d(b_idx, xform)
				b_mm.set_instance_color(b_idx, col)
				b_mm.set_instance_custom_data(b_idx, custom)
				b_idx += 1

	h_mm.visible_instance_count = h_idx
	b_mm.visible_instance_count = b_idx

func update_tribes(tribe_floats: PackedFloat32Array) -> void:
	_cached_tribes = tribe_floats
	if totem_multimesh == null or totem_multimesh.multimesh == null:
		return
	var t_mm := totem_multimesh.multimesh
	var cnt := mini(tribe_floats.size() / 6, t_mm.instance_count)
	for i in range(cnt):
		var base := i * 6
		var px := tribe_floats[base + 0] * TILE_PX
		var py := tribe_floats[base + 1] * TILE_PX
		var color_id := int(tribe_floats[base + 2]) % TRIBE_COLORS.size()
		var col := TRIBE_COLORS[color_id]
		var xform := Transform2D(0.0, Vector2(1.4, 1.4), 0.0, Vector2(px, py))
		t_mm.set_instance_transform_2d(i, xform)
		t_mm.set_instance_color(i, col)
		t_mm.set_instance_custom_data(i, Color(4.0 / 8.0, 0.0, 0.0, 1.0))
	t_mm.visible_instance_count = cnt

func update_lod_effects(camera: Camera2D, speed_mult: int, delta: float) -> void:
	if _bubble_pool.is_empty() and _macro_overlay == null:
		return
	_lod_time += delta

	var closeup := camera != null and camera.zoom.x >= ZOOM_CLOSEUP_THRESHOLD and speed_mult <= 1
	if closeup:
		if _macro_overlay != null and _macro_overlay.macro_active:
			_macro_overlay.macro_active = false
			_macro_overlay.queue_redraw()
		_update_closeup_bubbles(camera)
	else:
		for sp in _bubble_pool:
			sp.visible = false
		if _macro_overlay != null:
			_update_macro_overlay(delta)

func _update_closeup_bubbles(camera: Camera2D) -> void:
	var vp_size := camera.get_viewport_rect().size / maxf(camera.zoom.x, 0.1)
	var center := camera.get_screen_center_position()
	var half := vp_size * 0.55
	var min_p := center - half
	var max_p := center + half

	var used := 0
	var total := _cached_entities.size() / 10
	for i in range(total):
		if used >= BUBBLE_POOL_SIZE:
			break
		var base := i * 10
		var e_type := _cached_entities[base + 3]
		if e_type >= 1.5:
			continue
		var action := int(round(_cached_entities[base + 8]))
		if action != ACTION_FORAGE and action != ACTION_FLEE and action != ACTION_RITUAL:
			continue
		var px := _cached_entities[base + 0] * TILE_PX
		var py := _cached_entities[base + 1] * TILE_PX
		if px < min_p.x or px > max_p.x or py < min_p.y or py > max_p.y:
			continue

		var sp := _bubble_pool[used]
		if action == ACTION_FLEE:
			sp.texture = _bubble_tex_flee
		elif action == ACTION_RITUAL:
			sp.texture = _bubble_tex_ritual
		else:
			sp.texture = _bubble_tex_forage
		sp.position = Vector2(px, py - 13.0 + sin(_lod_time * 4.0 + float(used)) * 1.2)
		sp.visible = true
		used += 1

	for j in range(used, _bubble_pool.size()):
		_bubble_pool[j].visible = false

func _update_macro_overlay(_delta: float) -> void:
	_macro_overlay.macro_active = true
	_macro_overlay.anim_time = _lod_time

	var t_pts := PackedVector2Array()
	var tribe_cnt := _cached_tribes.size() / 6
	for i in range(tribe_cnt):
		var base := i * 6
		var px := _cached_tribes[base + 0] * TILE_PX
		var py := _cached_tribes[base + 1] * TILE_PX
		t_pts.append(Vector2(px, py))
	_macro_overlay.tribe_points = t_pts

	var d_pts := PackedVector2Array()
	var total := _cached_entities.size() / 10
	for i in range(total):
		if d_pts.size() >= 18:
			break
		var base := i * 10
		var e_type := _cached_entities[base + 3]
		var action := int(round(_cached_entities[base + 8]))
		var is_danger := (e_type < 1.5 and action == ACTION_FLEE) or (e_type >= 3.5)
		if is_danger:
			var pos := Vector2(_cached_entities[base + 0] * TILE_PX, _cached_entities[base + 1] * TILE_PX)
			var too_close := false
			for existing in d_pts:
				if existing.distance_squared_to(pos) < 48.0 * 48.0:
					too_close = true
					break
			if not too_close:
				d_pts.append(pos)
	_macro_overlay.danger_points = d_pts
	_macro_overlay.queue_redraw()
