extends Node2D
class_name MapRenderer
## P4.2 大地图渲染器（world_map.tscn 根节点）。
##
## 渲染分层（全部只在 setup / step 之后 refresh，_process 里不做重建）：
##   1) 地块层 GroundLayer/GroundSprite
##      · 把 snapshot().terrain 一次构造成 192×192 RGBA Image（每格 1 texel）并按
##        biome 调色板 + 灵脉 / 焦土标志上色；Sprite2D 放大 8 倍 → 1536px 地图；
##      · 第二张 192×192 Image 打包 qi / blight / 灵脉 / 焦土，交给 ink_ground.gdshader
##        做半透明着色与宣纸颗粒（一次上传，无逐帧重建，无 36,864 个节点）。
##   2) 领土层 TerritoryLayer：每个聚落一个 Polygon2D 半透明领土 + Line2D 墨线边界，
##      玩家 / 邻族不同色调（不规则的墨迹轮廓）。
##   3) 实体层 EntityLayer：人族 / 异兽各一个 MultiMeshInstance2D（QuadMesh 8×8，
##      instance_count == 存活数），人族按 settlement_id 分色，异兽按 species / hp_max
##      分级大小与颜色；聚落用 Poly2D 菱形标记。
##   4) 事件层 OverlayLayer：
##      · SurgeMarks（P4.2 占位）：snapshot().surges 的聚灵点菱形标记；
##      · FxLayer（P4.4）：fx_layer.gd 的祥云 / 劫云 / 落雷 / 飘字，由
##        set_overlay_events(events) 转发事件驱动（没有事件时完全静止）。
##   5) 迷雾层 FogLayer/FogSprite：192×192 RGBA Image（alpha 0 可见 / 180 未见，
##      玩家聚落 radius 外淡出），fog_of_war.gdshader 叠加纸纹与可调浓淡。
##
## 坐标口径：全部实体位置 = 格坐标 × 8px（地图 (0,0) ~ (1536,1536)）。

const GROUND_SHADER := preload("res://shaders/ink_ground.gdshader")
const FOG_SHADER := preload("res://shaders/fog_of_war.gdshader")
const FX_LAYER_SCRIPT := preload("res://scripts/fx_layer.gd")

const TILE_PX := 8
const ENTITY_QUAD_PX := 8.0
const TERRITORY_SEGMENTS := 28
const FOG_ALPHA_MAX := 180
const FOG_FADE_TILES := 3.0
const BOSS_HP_THRESHOLD := 300
const LARGE_SPECIES_CUTOFF := 12
const MAX_OVERLAY_MARKS := 48

# 设计文档色板：玄墨 / 鎏金 / 宣纸 / 烟岚 / 翠玉 / 朱砂
const INK := Color("#121417")
const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const JADE := Color("#4EA88F")
const CINNABAR := Color("#C84B31")

# 6 类 biome + 灵脉 / 焦土 = 8 种地块水墨色（由设计色板调和）。
const BIOME_PALETTE := [
	Color("#2B3F44"), # 0 水域：deep ink teal
	Color("#C0AC84"), # 1 荒地：dry ochre
	Color("#A6B38B"), # 2 草原：sage paper
	Color("#7FA878"), # 3 富饶草地：jade grass
	Color("#4A6854"), # 4 森林：pine ink
	Color("#8A8577"), # 5 山脉：rock grey
	Color("#C9A96A"), # 6 灵脉：gold vein
	Color("#7A3A2E"), # 7 煞气焦土：cinnabar scorch
]

const NEIGHBOR_COLORS := [
	Color("#4EA88F"), # 翠玉
	Color("#C84B31"), # 朱砂
	Color("#9BA0A6"), # 烟岚
	Color("#F0EBE1"), # 宣纸
]

const BEAST_SMALL_COLOR := Color("#5A615E")
const BEAST_LARGE_COLOR := Color("#7A4A38")
const BEAST_BOSS_SCALE := 1.35
const BEAST_LARGE_SCALE := 0.85
const BEAST_SMALL_SCALE := 0.45

@onready var _ground_sprite: Sprite2D = $GroundLayer/GroundSprite
@onready var _territory_layer: Node2D = $TerritoryLayer
@onready var _human_mesh_node: MultiMeshInstance2D = $EntityLayer/HumanMesh
@onready var _beast_mesh_node: MultiMeshInstance2D = $EntityLayer/BeastMesh
@onready var _marker_layer: Node2D = $EntityLayer/SettlementMarkers
@onready var _overlay_layer: Node2D = $OverlayLayer
@onready var _fog_sprite: Sprite2D = $FogLayer/FogSprite
@onready var _map_frame: Line2D = $FrameLayer/MapFrame
@onready var _camera = $MapCamera
## P4.4 FX 层（OverlayLayer 子节点）与 P4.2 聚灵占位标记容器。
var _fx_layer: Node2D = null
var _overlay_marks: Node2D = null

var _world = null
var _snapshot: Dictionary = {}

var _map_w := 192
var _map_h := 192

var _ground_texture: ImageTexture = null
var _field_texture: ImageTexture = null
var _fog_texture: ImageTexture = null
var _white_texture: ImageTexture = null
var _ground_material: ShaderMaterial = null
var _fog_material: ShaderMaterial = null

var _fog_base := PackedByteArray()
var _fog_clear := PackedByteArray()

var _pal_r := PackedInt32Array()
var _pal_g := PackedInt32Array()
var _pal_b := PackedInt32Array()

var _player_tribe_ids: Dictionary = {}
var _settlements: Array = []
var _settlement_colors: Dictionary = {}
var _overlay_events: Array = []

var _player_focus_tile := Vector2(96.0, 96.0)
var _player_focus_px := Vector2(768.0, 768.0)
var _player_settlement_count := 0

var _fog_visible := true
var _fog_strength := 1.0

# ---- 冒烟 / 调试统计（MAP_RENDER_OK 用） ----
var last_setup_ms := 0.0
var last_refresh_ms := 0.0
var last_ground_ms := 0.0
var last_fog_ms := 0.0
var last_entity_ms := 0.0
var human_instances := 0
var beast_instances := 0
var territory_polygon_count := 0
var fog_texture_ready := false
var setup_calls := 0
var refresh_calls := 0


func _ready() -> void:
	# 地图以外的留白用玄墨，避免 SubViewport / 根视口露出灰色底。
	RenderingServer.set_default_clear_color(Color("#0F1114"))
	_ensure_overlay_fx()


# ---------------------------------------------------------------------------
# 对外：setup / refresh / 查询
# ---------------------------------------------------------------------------
## 绑定世界并完成全部静态资源初始化，然后立刻渲染一帧；返回耗时与计数。
func setup(world) -> Dictionary:
	var t0 := Time.get_ticks_usec()
	setup_calls += 1
	_world = world
	if _world == null:
		return {"setup_ms": 0.0}
	_ensure_overlay_fx()
	var snapshot: Dictionary = _world.snapshot()
	_configure_resources(snapshot)
	var info: Dictionary = refresh()
	if _camera != null:
		_camera.set_map_size(Vector2(_map_w * TILE_PX, _map_h * TILE_PX))
		focus_player()
	if _fx_layer != null:
		_fx_layer.setup(_world, float(TILE_PX))
		_fx_layer.set_camera(_camera)
	last_setup_ms = float(Time.get_ticks_usec() - t0) / 1000.0
	info["setup_ms"] = last_setup_ms
	return info


## 重建地块 / 灵气 / 迷雾 / 实体 / 领土 / 事件标记（只在 step 之后调用）。
func refresh() -> Dictionary:
	if _world == null:
		return {"ms": 0.0}
	if _ground_texture == null:
		_configure_resources(_world.snapshot())
	var t0 := Time.get_ticks_usec()
	refresh_calls += 1
	var snapshot: Dictionary = _world.snapshot()
	_snapshot = snapshot
	_refresh_context(snapshot)
	_build_ground(snapshot)
	_build_fog(snapshot)
	_build_entities(snapshot)
	_build_territory()
	_build_settlement_markers()
	_build_overlay(snapshot)
	_update_player_focus()
	last_refresh_ms = float(Time.get_ticks_usec() - t0) / 1000.0
	return {
		"ms": last_refresh_ms,
		"humans": human_instances,
		"beasts": beast_instances,
		"settlements": territory_polygon_count,
		"fog": fog_texture_ready,
	}


func get_ground_texture() -> ImageTexture:
	return _ground_texture


func get_field_texture() -> ImageTexture:
	return _field_texture


func get_fog_texture() -> ImageTexture:
	return _fog_texture


func get_camera() -> Camera2D:
	return _camera


func get_territory_polygon_count() -> int:
	return territory_polygon_count


func get_player_focus_tile() -> Vector2:
	return _player_focus_tile


func get_player_focus_px() -> Vector2:
	return _player_focus_px


func get_last_setup_ms() -> float:
	return last_setup_ms


func get_last_refresh_ms() -> float:
	return last_refresh_ms


func get_last_ground_ms() -> float:
	return last_ground_ms


func get_last_fog_ms() -> float:
	return last_fog_ms


func get_last_entity_ms() -> float:
	return last_entity_ms


func get_human_multimesh() -> MultiMesh:
	return _human_mesh_node.multimesh if _human_mesh_node != null else null


func get_beast_multimesh() -> MultiMesh:
	return _beast_mesh_node.multimesh if _beast_mesh_node != null else null


## 迷雾整体浓淡（0 = 关，1 = 默认 180/255 不透明度）；UI / 截图用。
func set_fog_strength(value: float) -> void:
	_fog_strength = clampf(value, 0.0, 1.5)
	if _fog_material != null:
		_fog_material.set_shader_parameter("u_strength", _fog_strength)


func get_fog_strength() -> float:
	return _fog_strength


func set_fog_visible(visible_now: bool) -> void:
	_fog_visible = visible_now
	if _fog_sprite != null:
		_fog_sprite.visible = _fog_visible


## P4.4 接口：把本 tick 的天道事件转发给 FX 层（祥云 / 劫云 / 落雷）。
## 事件只用于表现，不写回世界（A5：特效绝不改实体位置）。
func set_overlay_events(events: Array) -> void:
	_overlay_events = events
	if _fx_layer != null:
		_fx_layer.on_events(events)


## P4.4 FX 层根节点（冒烟 / 调试用）；未进树时为 null。
func fx_root() -> Node2D:
	return _fx_layer


## 地图相机（与 get_camera() 同口径；P4.4 约定别名）。
func camera() -> Camera2D:
	return _camera


## FX 层内部计数（冒烟 / HUD 调试图层用）。
func fx_stats() -> Dictionary:
	if _fx_layer == null:
		return {}
	return _fx_layer.stats()


## 重新聚焦玩家首都（启动 / 点"回到首都"时调用）。
func focus_player() -> void:
	_update_player_focus()
	if _camera == null:
		return
	_camera.focus_on(_player_focus_tile.x + 0.5, _player_focus_tile.y + 0.5, float(TILE_PX))


## 把整张地图框进当前视口（世界壳在 SubViewport 布局完成后调用；独立地图仍用默认 0.5×）。
func fit_camera_to_view() -> void:
	if _camera == null:
		return
	var viewport_size: Vector2 = _camera.get_viewport_rect().size
	if viewport_size.x <= 0.0 or viewport_size.y <= 0.0:
		return
	var map_px := Vector2(float(_map_w * TILE_PX), float(_map_h * TILE_PX))
	var level := minf(viewport_size.x / map_px.x, viewport_size.y / map_px.y) * 0.98
	_camera.set_zoom_level(level)
	_camera.set_center_px(map_px * 0.5)


# ---------------------------------------------------------------------------
# 初始化
# ---------------------------------------------------------------------------
## P4.4：在 OverlayLayer 里准备两个固定子节点 —— SurgeMarks（占位标记，可整层重建）
## 与 FxLayer（特效层，跨 refresh 持久存在，绝不随 _build_overlay 清空）。
func _ensure_overlay_fx() -> void:
	if _overlay_layer == null:
		return
	if _overlay_marks == null or not is_instance_valid(_overlay_marks):
		_overlay_marks = Node2D.new()
		_overlay_marks.name = "SurgeMarks"
		_overlay_layer.add_child(_overlay_marks)
	if _fx_layer == null or not is_instance_valid(_fx_layer):
		_fx_layer = FX_LAYER_SCRIPT.new()
		if _fx_layer != null:
			_fx_layer.name = "FxLayer"
			# 特效画在迷雾 / 地图边框之上（天象属"天"，不被迷雾吃掉）。
			_fx_layer.z_index = 3
			_overlay_layer.add_child(_fx_layer)


func _configure_resources(snapshot: Dictionary) -> void:
	_map_w = int(snapshot.get("width", 192))
	_map_h = int(snapshot.get("height", 192))
	_init_palette()
	_build_fog_bases()

	# 地面调色板纹理（首次全玄墨，refresh 时 update）。
	var ground_image := Image.create(_map_w, _map_h, false, Image.FORMAT_RGBA8)
	ground_image.fill(INK)
	_ground_texture = ImageTexture.create_from_image(ground_image)
	_ground_sprite.texture = _ground_texture
	_ground_sprite.centered = false
	_ground_sprite.position = Vector2.ZERO
	_ground_sprite.scale = Vector2(TILE_PX, TILE_PX)
	_ground_sprite.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST

	_ground_material = ShaderMaterial.new()
	_ground_material.shader = GROUND_SHADER
	_ground_material.set_shader_parameter("u_map_size", Vector2(_map_w, _map_h))
	_ground_material.set_shader_parameter("u_tile_px", float(TILE_PX))
	_ground_sprite.material = _ground_material

	# qi / blight / 灵脉 / 焦土 打包纹理。
	var field_image := Image.create(_map_w, _map_h, false, Image.FORMAT_RGBA8)
	field_image.fill(Color.BLACK)
	_field_texture = ImageTexture.create_from_image(field_image)
	_ground_material.set_shader_parameter("u_field_tex", _field_texture)

	# 迷雾纹理（RGB=玄墨，A=浓淡）。
	var fog_image := Image.create(_map_w, _map_h, false, Image.FORMAT_RGBA8)
	fog_image.fill(INK)
	_fog_texture = ImageTexture.create_from_image(fog_image)
	fog_texture_ready = true
	_fog_sprite.texture = _fog_texture
	_fog_sprite.centered = false
	_fog_sprite.position = Vector2.ZERO
	_fog_sprite.scale = Vector2(TILE_PX, TILE_PX)
	_fog_sprite.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR

	_fog_material = ShaderMaterial.new()
	_fog_material.shader = FOG_SHADER
	_fog_material.set_shader_parameter("u_map_size", Vector2(_map_w, _map_h))
	_fog_material.set_shader_parameter("u_tile_px", float(TILE_PX))
	_fog_material.set_shader_parameter("u_strength", _fog_strength)
	_fog_sprite.material = _fog_material
	_fog_sprite.visible = _fog_visible

	# 地图外框：鎏金细线，让留白读作"未装裱的宣纸"。
	if _map_frame != null:
		var map_px := float(_map_w * TILE_PX)
		var map_py := float(_map_h * TILE_PX)
		_map_frame.points = PackedVector2Array([
			Vector2(0.0, 0.0), Vector2(map_px, 0.0),
			Vector2(map_px, map_py), Vector2(0.0, map_py), Vector2(0.0, 0.0),
		])
		_map_frame.width = 3.0
		_map_frame.default_color = Color(GOLD.r, GOLD.g, GOLD.b, 0.38)
		_map_frame.antialiased = true

	# 实体 MultiMesh：白色 2×2 贴图 + QuadMesh 8×8，实例颜色着色。
	var white_image := Image.create(2, 2, false, Image.FORMAT_RGBA8)
	white_image.fill(Color.WHITE)
	_white_texture = ImageTexture.create_from_image(white_image)
	_human_mesh_node.texture = _white_texture
	_human_mesh_node.multimesh = _make_multimesh()
	_beast_mesh_node.texture = _white_texture
	_beast_mesh_node.multimesh = _make_multimesh()

	if _camera != null:
		_camera.set_map_size(Vector2(_map_w * TILE_PX, _map_h * TILE_PX))


func _make_multimesh() -> MultiMesh:
	var multimesh := MultiMesh.new()
	multimesh.transform_format = MultiMesh.TRANSFORM_2D
	multimesh.use_colors = true
	multimesh.use_custom_data = false
	var quad := QuadMesh.new()
	quad.size = Vector2(ENTITY_QUAD_PX, ENTITY_QUAD_PX)
	multimesh.mesh = quad
	multimesh.instance_count = 0
	multimesh.visible_instance_count = 0
	return multimesh


func _init_palette() -> void:
	var count := BIOME_PALETTE.size()
	_pal_r.resize(count)
	_pal_g.resize(count)
	_pal_b.resize(count)
	for index in range(count):
		# 每种地块色向宣纸轻混，得到"墨分五色"的浅绛底。
		var color: Color = (BIOME_PALETTE[index] as Color).lerp(PAPER, 0.05)
		_pal_r[index] = color.r8
		_pal_g[index] = color.g8
		_pal_b[index] = color.b8


func _build_fog_bases() -> void:
	var tile_count := _map_w * _map_h
	_fog_base.resize(tile_count * 4)
	_fog_clear.resize(tile_count * 4)
	var ink_r := INK.r8
	var ink_g := INK.g8
	var ink_b := INK.b8
	for index in range(tile_count):
		var offset := index * 4
		_fog_base[offset] = ink_r
		_fog_base[offset + 1] = ink_g
		_fog_base[offset + 2] = ink_b
		_fog_base[offset + 3] = FOG_ALPHA_MAX
		_fog_clear[offset] = ink_r
		_fog_clear[offset + 1] = ink_g
		_fog_clear[offset + 2] = ink_b
		_fog_clear[offset + 3] = 0


# ---------------------------------------------------------------------------
# 1) 地块层：terrain → 192×192 调色板 Image + qi/blight 场图
# ---------------------------------------------------------------------------
func _build_ground(snapshot: Dictionary) -> void:
	var t0 := Time.get_ticks_usec()
	var tile_count := _map_w * _map_h
	var terrain: PackedInt32Array = snapshot.get("terrain", PackedInt32Array())
	var flags: PackedInt32Array = snapshot.get("flags", PackedInt32Array())
	var qi: PackedFloat32Array = snapshot.get("qi", PackedFloat32Array())
	var blight: PackedFloat32Array = snapshot.get("blight", PackedFloat32Array())
	if terrain.size() != tile_count or flags.size() != tile_count:
		last_ground_ms = 0.0
		return
	if qi.size() != tile_count or blight.size() != tile_count:
		last_ground_ms = 0.0
		return

	var ground_bytes := PackedByteArray()
	ground_bytes.resize(tile_count * 4)
	var field_bytes := PackedByteArray()
	field_bytes.resize(tile_count * 4)

	var pal_r := _pal_r
	var pal_g := _pal_g
	var pal_b := _pal_b
	for index in range(tile_count):
		var flag := flags[index]
		var palette_index := terrain[index]
		if (flag & 1) != 0:
			palette_index = 6 # SurfaceFlag::SPIRIT_VEIN
		elif (flag & 6) != 0:
			palette_index = 7 # BLIGHT_RIFT / BLIGHT_SCORCHED

		var offset := index * 4
		ground_bytes[offset] = pal_r[palette_index]
		ground_bytes[offset + 1] = pal_g[palette_index]
		ground_bytes[offset + 2] = pal_b[palette_index]
		ground_bytes[offset + 3] = 255

		field_bytes[offset] = clampi(int(qi[index] * 2.55), 0, 255)
		field_bytes[offset + 1] = clampi(int(blight[index] * 2.55), 0, 255)
		field_bytes[offset + 2] = 255 if (flag & 1) != 0 else 0
		field_bytes[offset + 3] = 255 if (flag & 4) != 0 else 0

	_ground_texture.update(Image.create_from_data(_map_w, _map_h, false, Image.FORMAT_RGBA8, ground_bytes))
	_field_texture.update(Image.create_from_data(_map_w, _map_h, false, Image.FORMAT_RGBA8, field_bytes))
	last_ground_ms = float(Time.get_ticks_usec() - t0) / 1000.0


# ---------------------------------------------------------------------------
# 2) 迷雾层：玩家聚落 radius 内 alpha=0，外侧渐变到 180
# ---------------------------------------------------------------------------
func _build_fog(snapshot: Dictionary) -> void:
	var t0 := Time.get_ticks_usec()
	var bytes := _fog_base.duplicate()
	var has_reveal := false
	for settlement in _settlements:
		if not _player_tribe_ids.has(settlement["owner"]):
			continue
		has_reveal = true
		var center_x := float(settlement["cx"])
		var center_y := float(settlement["cy"])
		var radius := maxf(float(settlement["radius"]), 1.0)
		var reach := radius + FOG_FADE_TILES
		var x0 := maxi(0, int(floor(center_x - reach)))
		var x1 := mini(_map_w - 1, int(ceil(center_x + reach)))
		var y0 := maxi(0, int(floor(center_y - reach)))
		var y1 := mini(_map_h - 1, int(ceil(center_y + reach)))
		for tile_y in range(y0, y1 + 1):
			var dy := float(tile_y) - center_y
			var row := tile_y * _map_w
			for tile_x in range(x0, x1 + 1):
				var dx := float(tile_x) - center_x
				var distance := sqrt(dx * dx + dy * dy)
				if distance >= reach:
					continue
				var alpha := 0
				if distance > radius:
					alpha = clampi(
						int(FOG_ALPHA_MAX * (distance - radius) / FOG_FADE_TILES),
						0,
						FOG_ALPHA_MAX
					)
				var alpha_offset := (row + tile_x) * 4 + 3
				if alpha < bytes[alpha_offset]:
					bytes[alpha_offset] = alpha
	if not has_reveal:
		# 没有玩家聚落时全图可见，避免整屏死黑。
		bytes = _fog_clear.duplicate()
	_fog_texture.update(Image.create_from_data(_map_w, _map_h, false, Image.FORMAT_RGBA8, bytes))
	_fog_sprite.visible = _fog_visible
	_fog_material.set_shader_parameter("u_strength", _fog_strength)
	last_fog_ms = float(Time.get_ticks_usec() - t0) / 1000.0


# ---------------------------------------------------------------------------
# 3) 实体层：MultiMesh（人族 / 异兽）
# ---------------------------------------------------------------------------
func _build_entities(snapshot: Dictionary) -> void:
	var t0 := Time.get_ticks_usec()
	_build_humans(snapshot.get("humans", PackedInt32Array()))
	_build_beasts(snapshot.get("beasts", PackedInt32Array()))
	last_entity_ms = float(Time.get_ticks_usec() - t0) / 1000.0


func _build_humans(humans: PackedInt32Array) -> void:
	var alive := 0
	for index in range(0, humans.size(), 5):
		if humans[index + 4] == 1:
			alive += 1
	var multimesh := _human_mesh_node.multimesh
	if multimesh == null:
		return
	multimesh.instance_count = alive
	var slot := 0
	for index in range(0, humans.size(), 5):
		if humans[index + 4] != 1:
			continue
		var settlement_id := humans[index + 3]
		var color: Color = BEAST_SMALL_COLOR
		if _settlement_colors.has(settlement_id):
			color = _settlement_colors[settlement_id]
		var position := Vector2(
			humans[index + 1] * TILE_PX + TILE_PX * 0.5,
			humans[index + 2] * TILE_PX + TILE_PX * 0.5
		)
		multimesh.set_instance_transform_2d(slot, Transform2D(0.0, Vector2.ONE, 0.0, position))
		multimesh.set_instance_color(slot, color)
		slot += 1
	multimesh.visible_instance_count = alive
	human_instances = alive


func _build_beasts(beasts: PackedInt32Array) -> void:
	var alive := 0
	for index in range(0, beasts.size(), 7):
		if beasts[index + 6] == 1:
			alive += 1
	var multimesh := _beast_mesh_node.multimesh
	if multimesh == null:
		return
	multimesh.instance_count = alive
	var slot := 0
	for index in range(0, beasts.size(), 7):
		if beasts[index + 6] != 1:
			continue
		var species := beasts[index + 3]
		var hp_max := beasts[index + 5]
		var scale := BEAST_SMALL_SCALE
		var color := BEAST_SMALL_COLOR
		if hp_max >= BOSS_HP_THRESHOLD:
			scale = BEAST_BOSS_SCALE
			color = CINNABAR
		elif species >= LARGE_SPECIES_CUTOFF:
			scale = BEAST_LARGE_SCALE
			color = BEAST_LARGE_COLOR
		elif hp_max >= 120:
			scale = 0.7
			color = BEAST_LARGE_COLOR.lerp(CINNABAR, 0.32)
		var position := Vector2(
			beasts[index + 1] * TILE_PX + TILE_PX * 0.5,
			beasts[index + 2] * TILE_PX + TILE_PX * 0.5
		)
		# 旋转 45° 让异兽呈菱形墨点，与人族的方形像素点区分开。
		multimesh.set_instance_transform_2d(
			slot, Transform2D(PI * 0.25, Vector2(scale, scale), 0.0, position)
		)
		multimesh.set_instance_color(slot, color)
		slot += 1
	multimesh.visible_instance_count = alive
	beast_instances = alive


# ---------------------------------------------------------------------------
# 4) 领土层 + 聚落标记
# ---------------------------------------------------------------------------
func _build_territory() -> void:
	_clear_layer(_territory_layer)
	var count := 0
	for settlement in _settlements:
		var center := Vector2(
			(float(settlement["cx"]) + 0.5) * TILE_PX,
			(float(settlement["cy"]) + 0.5) * TILE_PX
		)
		var radius := maxf(float(settlement["radius"]), 1.0) * TILE_PX
		var color: Color = GOLD
		if _settlement_colors.has(settlement["id"]):
			color = _settlement_colors[settlement["id"]]
		var is_player := _player_tribe_ids.has(settlement["owner"])
		var points := _territory_polygon(center, radius, int(settlement["id"]))

		var fill := Polygon2D.new()
		fill.polygon = points
		fill.color = Color(color.r, color.g, color.b, 0.30 if is_player else 0.18)
		_territory_layer.add_child(fill)

		var outline := Line2D.new()
		var closed := points.duplicate()
		closed.append(points[0])
		outline.points = closed
		outline.width = 2.0
		outline.default_color = Color(color.r, color.g, color.b, 0.80)
		outline.antialiased = true
		outline.joint_mode = Line2D.LINE_JOINT_ROUND
		_territory_layer.add_child(outline)
		count += 1
	territory_polygon_count = count


func _build_settlement_markers() -> void:
	_clear_layer(_marker_layer)
	for settlement in _settlements:
		var center := Vector2(
			(float(settlement["cx"]) + 0.5) * TILE_PX,
			(float(settlement["cy"]) + 0.5) * TILE_PX
		)
		var color: Color = GOLD
		if _settlement_colors.has(settlement["id"]):
			color = _settlement_colors[settlement["id"]]
		var is_capital := int(settlement["capital"]) == 1
		var size := 8.0 if is_capital else 6.0

		var outer := Polygon2D.new()
		outer.polygon = _diamond(center, size)
		outer.color = Color(color.r, color.g, color.b, 0.95)
		_marker_layer.add_child(outer)

		var inner := Polygon2D.new()
		inner.polygon = _diamond(center, size * 0.42)
		inner.color = Color(PAPER.r, PAPER.g, PAPER.b, 0.9) if is_capital else INK
		_marker_layer.add_child(inner)


func _territory_polygon(center: Vector2, radius: float, seed_value: int) -> PackedVector2Array:
	var points := PackedVector2Array()
	var phase_a := float(seed_value % 7)
	var phase_b := float(seed_value % 13)
	for index in range(TERRITORY_SEGMENTS):
		var angle := TAU * float(index) / float(TERRITORY_SEGMENTS)
		var wobble := 0.10 * sin(angle * 3.0 + phase_a) + 0.05 * sin(angle * 7.0 + phase_b)
		points.append(center + Vector2(cos(angle), sin(angle)) * radius * (1.0 + wobble))
	return points


func _diamond(center: Vector2, radius: float) -> PackedVector2Array:
	return PackedVector2Array([
		center + Vector2(0.0, -radius),
		center + Vector2(radius, 0.0),
		center + Vector2(0.0, radius),
		center + Vector2(-radius, 0.0),
	])


# ---------------------------------------------------------------------------
# 5) 事件层（P4.2 占位标记；P4.4 的正式特效在独立的 FxLayer 里，不随本函数重建）
# ---------------------------------------------------------------------------
func _build_overlay(snapshot: Dictionary) -> void:
	if _overlay_marks == null or not is_instance_valid(_overlay_marks):
		_ensure_overlay_fx()
	if _overlay_marks == null:
		return
	_clear_layer(_overlay_marks)
	var surges: PackedInt32Array = snapshot.get("surges", PackedInt32Array())
	var stride := 5
	var mark_count := mini(surges.size() / stride, MAX_OVERLAY_MARKS)
	for index in range(mark_count):
		var base := index * stride
		var center := Vector2(
			(surges[base + 1] + 0.5) * TILE_PX,
			(surges[base + 2] + 0.5) * TILE_PX
		)
		var mark := Polygon2D.new()
		mark.polygon = _diamond(center, 12.0)
		mark.color = Color(JADE.r, JADE.g, JADE.b, 0.28)
		_overlay_marks.add_child(mark)
		var ring := Line2D.new()
		var closed := mark.polygon.duplicate()
		closed.append(mark.polygon[0])
		ring.points = closed
		ring.width = 1.2
		ring.default_color = Color(GOLD.r, GOLD.g, GOLD.b, 0.55)
		ring.antialiased = true
		_overlay_marks.add_child(ring)


# ---------------------------------------------------------------------------
# 快照解析 / 焦点
# ---------------------------------------------------------------------------
func _refresh_context(snapshot: Dictionary) -> void:
	_player_tribe_ids = {}
	var tribes: PackedInt32Array = snapshot.get("tribes", PackedInt32Array())
	for index in range(0, tribes.size() - 6, 7):
		if tribes[index + 6] == 1:
			_player_tribe_ids[tribes[index]] = true

	_settlements = []
	var settlements: PackedInt32Array = snapshot.get("settlements", PackedInt32Array())
	for index in range(0, settlements.size() - 6, 7):
		_settlements.append({
			"id": settlements[index],
			"owner": settlements[index + 1],
			"cx": settlements[index + 2],
			"cy": settlements[index + 3],
			"radius": settlements[index + 4],
			"population": settlements[index + 5],
			"capital": settlements[index + 6],
		})

	_settlement_colors = {}
	_player_settlement_count = 0
	var neighbor_index := 0
	for settlement in _settlements:
		var owner := int(settlement["owner"])
		var color: Color
		if _player_tribe_ids.has(owner):
			color = GOLD
			_player_settlement_count += 1
		else:
			color = NEIGHBOR_COLORS[neighbor_index % NEIGHBOR_COLORS.size()]
			neighbor_index += 1
		_settlement_colors[int(settlement["id"])] = color


func _update_player_focus() -> void:
	var chosen = null
	for settlement in _settlements:
		if not _player_tribe_ids.has(settlement["owner"]):
			continue
		if chosen == null:
			chosen = settlement
		elif int(settlement["capital"]) == 1 and int(chosen["capital"]) != 1:
			chosen = settlement
	if chosen == null:
		_player_focus_tile = Vector2(float(_map_w) * 0.5, float(_map_h) * 0.5)
		_player_focus_px = _player_focus_tile * float(TILE_PX)
		return
	_player_focus_tile = Vector2(float(chosen["cx"]), float(chosen["cy"]))
	_player_focus_px = Vector2(
		(float(chosen["cx"]) + 0.5) * TILE_PX,
		(float(chosen["cy"]) + 0.5) * TILE_PX
	)


func _clear_layer(layer: Node) -> void:
	for child in layer.get_children():
		layer.remove_child(child)
		child.queue_free()
