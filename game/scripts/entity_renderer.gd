extends Node
class_name EntityRenderer

const TILE_PX := 16.0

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

func setup() -> void:
	_init_mm(human_multimesh, 1200, human_spritesheet, 8.0)
	_init_mm(beast_multimesh, 256, beast_spritesheet, 12.0)
	_init_mm(totem_multimesh, 32, totem_spritesheet, 4.0)

func _init_mm(mm_inst: MultiMeshInstance2D, max_count: int, ext_tex: Texture2D, total_rows: float) -> void:
	if mm_inst == null:
		return
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_2D
	mm.use_colors = true
	mm.use_custom_data = true
	var qm := QuadMesh.new()
	qm.size = Vector2(TILE_PX, TILE_PX)
	mm.mesh = qm
	mm.instance_count = max_count
	mm.visible_instance_count = 0
	mm_inst.multimesh = mm

	if ext_tex != null:
		mm_inst.texture = ext_tex
	if mm_inst.material is ShaderMaterial:
		var mat := mm_inst.material as ShaderMaterial
		mat.set_shader_parameter("use_external_texture", ext_tex != null)
		mat.set_shader_parameter("sheet_cols_frames", sheet_cols_frames)
		mat.set_shader_parameter("sheet_rows_per_variant", sheet_rows_per_variant)
		mat.set_shader_parameter("anim_fps", anim_fps)
		mat.set_shader_parameter("total_sheet_rows", total_rows)

func update_entities(entity_floats: PackedFloat32Array) -> void:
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
		var anim_st := entity_floats[base + 8]
		var flags := entity_floats[base + 9]

		var xform := Transform2D(0.0, Vector2(sc, sc), 0.0, Vector2(px, py))
		var custom := Color(facing / 4.0, anim_st / 4.0, e_type / 8.0, flags / 16.0)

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
		t_mm.set_instance_custom_data(i, Color(0.0, 0.75, 0.0, 0.0))
	t_mm.visible_instance_count = cnt
