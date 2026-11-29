extends Node
class_name MapRenderer

const TILE_PX := 16.0
const MAX_PROP_INSTANCES := 8192

@export var ground_sprite: Sprite2D
@export var props_multimesh: MultiMeshInstance2D
@export var heatmap_sprite: Sprite2D

var _world_width: int = 128
var _world_height: int = 128
var _overlay_mode: int = -1
var _overlay_enabled: bool = false
var _overlay_image: Image
var _overlay_texture: ImageTexture

var _control_image: Image
var _control_texture: ImageTexture
var _props_atlas_tex: Texture2D
var _last_terrain_rev: int = -1
var _last_prop_rev: int = -1

func setup(width: int, height: int) -> void:
	_world_width = width
	_world_height = height
	_last_terrain_rev = -1
	_last_prop_rev = -1

	_control_image = Image.create_empty(width, height, false, Image.FORMAT_RGBA8)
	_control_texture = ImageTexture.create_from_image(_control_image)

	if ground_sprite != null:
		var base_img := Image.create_empty(width, height, false, Image.FORMAT_RGBA8)
		base_img.fill(Color.WHITE)
		ground_sprite.texture = ImageTexture.create_from_image(base_img)
		ground_sprite.centered = false
		ground_sprite.position = Vector2.ZERO
		ground_sprite.scale = Vector2(TILE_PX, TILE_PX)
		if ground_sprite.material is ShaderMaterial:
			var mat := ground_sprite.material as ShaderMaterial
			mat.set_shader_parameter("u_control_tex", _control_texture)
			mat.set_shader_parameter("u_tex_water", load("res://assets/map/ground_water.png"))
			mat.set_shader_parameter("u_tex_wasteland", load("res://assets/map/ground_wasteland.png"))
			mat.set_shader_parameter("u_tex_plains", load("res://assets/map/ground_plains.png"))
			mat.set_shader_parameter("u_tex_lush", load("res://assets/map/ground_lush.png"))
			mat.set_shader_parameter("u_tex_blight", load("res://assets/map/ground_blight.png"))
			mat.set_shader_parameter("u_map_size", Vector2(float(width), float(height)))
			mat.set_shader_parameter("u_tile_repeat", 22.0)

	if props_multimesh != null:
		if _props_atlas_tex == null:
			_props_atlas_tex = load("res://assets/map/props_atlas.png")
		var mm := MultiMesh.new()
		mm.transform_format = MultiMesh.TRANSFORM_2D
		mm.use_colors = true
		mm.use_custom_data = true
		var qm := QuadMesh.new()
		# 底部中心对齐：quad 宽 1 格，高 1 格，中心向上偏移 0.42 格使 world_y 贴合地物脚底
		qm.size = Vector2(TILE_PX, TILE_PX)
		qm.center_offset = Vector3(0.0, -TILE_PX * 0.42, 0.0)
		mm.mesh = qm
		mm.instance_count = MAX_PROP_INSTANCES
		mm.visible_instance_count = 0
		props_multimesh.multimesh = mm
		props_multimesh.texture = _props_atlas_tex

	_overlay_image = Image.create_empty(width, height, false, Image.FORMAT_RGBA8)
	_overlay_texture = ImageTexture.create_from_image(_overlay_image)
	if heatmap_sprite != null:
		heatmap_sprite.texture = _overlay_texture
		heatmap_sprite.centered = false
		heatmap_sprite.position = Vector2.ZERO
		heatmap_sprite.scale = Vector2(TILE_PX, TILE_PX)
		heatmap_sprite.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR
		heatmap_sprite.visible = _overlay_enabled

func refresh_from_bridge(bridge: WorldBridge) -> void:
	if bridge == null:
		return
	var revs: Dictionary = bridge.get_pcg_map_revisions()
	var t_rev: int = int(revs.get("terrain_revision", 0))
	var p_rev: int = int(revs.get("prop_revision", 0))

	if t_rev != _last_terrain_rev:
		_last_terrain_rev = t_rev
		var bytes: PackedByteArray = bridge.get_pcg_control_bytes()
		if bytes.size() == _world_width * _world_height * 4 and _control_image != null:
			_control_image.set_data(_world_width, _world_height, false, Image.FORMAT_RGBA8, bytes)
			_control_texture.update(_control_image)

	if p_rev != _last_prop_rev:
		_last_prop_rev = p_rev
		_update_props(bridge.get_pcg_prop_instances())

func _update_props(prop_floats: PackedFloat32Array) -> void:
	if props_multimesh == null or props_multimesh.multimesh == null:
		return
	var mm := props_multimesh.multimesh
	var count := mini(prop_floats.size() / 6, mm.instance_count)
	for i in range(count):
		var base := i * 6
		var px := prop_floats[base + 0] * TILE_PX
		var py := prop_floats[base + 1] * TILE_PX
		var sc := prop_floats[base + 2]
		var kind := prop_floats[base + 3]
		var flip_x := prop_floats[base + 4]
		var sc_y := sc * 1.32 if kind < 1.5 else sc
		var xform := Transform2D(0.0, Vector2(sc, sc_y), 0.0, Vector2(px, py))
		mm.set_instance_transform_2d(i, xform)
		mm.set_instance_color(i, Color.WHITE)
		mm.set_instance_custom_data(i, Color(kind / 255.0, flip_x, 0.0, 1.0))
	mm.visible_instance_count = count

func set_overlay_mode(mode: int) -> void:
	if mode < 0:
		_overlay_enabled = false
		if heatmap_sprite != null:
			heatmap_sprite.visible = false
	else:
		_overlay_enabled = true
		_overlay_mode = mode
		if heatmap_sprite != null:
			heatmap_sprite.visible = true

func get_overlay_mode() -> int:
	return _overlay_mode if _overlay_enabled else -1

func refresh_overlay(bridge: WorldBridge) -> void:
	if not _overlay_enabled or bridge == null or _overlay_image == null:
		return
	var bytes: PackedByteArray = bridge.get_pcg_overlay_bytes(_overlay_mode)
	if bytes.size() != _world_width * _world_height * 4:
		return
	_overlay_image.set_data(_world_width, _world_height, false, Image.FORMAT_RGBA8, bytes)
	_overlay_texture.update(_overlay_image)
