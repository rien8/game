extends Node
class_name MapRenderer

const TILE_PX := 16

@export var terrain_tilemap: TileMapLayer
@export var heatmap_sprite: Sprite2D

var _world_width: int = 128
var _world_height: int = 128
var _overlay_mode: int = 0
var _overlay_enabled: bool = true
var _overlay_image: Image
var _overlay_texture: ImageTexture

func setup(width: int, height: int) -> void:
	_world_width = width
	_world_height = height
	_build_procedural_tileset()
	_overlay_image = Image.create_empty(width, height, false, Image.FORMAT_RGBA8)
	_overlay_texture = ImageTexture.create_from_image(_overlay_image)
	if heatmap_sprite != null:
		heatmap_sprite.texture = _overlay_texture
		heatmap_sprite.centered = false
		heatmap_sprite.position = Vector2.ZERO
		heatmap_sprite.scale = Vector2(TILE_PX, TILE_PX)
		heatmap_sprite.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR

func _build_procedural_tileset() -> void:
	if terrain_tilemap == null:
		return
	var img := Image.create_empty(TILE_PX * 4, TILE_PX * 2, false, Image.FORMAT_RGBA8)
	var base_colors: Array[Color] = [
		Color(0.56, 0.49, 0.36, 1.0), # 0: 荒原
		Color(0.22, 0.40, 0.24, 1.0), # 1: 山林
		Color(0.13, 0.29, 0.48, 1.0), # 2: 水域
		Color(0.24, 0.58, 0.54, 1.0), # 3: 灵脉
	]
	for t_idx in range(4):
		var ox := t_idx * TILE_PX
		var c := base_colors[t_idx]
		for py in range(TILE_PX):
			for px in range(TILE_PX):
				var noise := float((px * 37 + py * 17 + t_idx * 13) % 11) / 11.0 - 0.5
				var col := c + Color(noise * 0.04, noise * 0.04, noise * 0.04, 0.0)
				if t_idx == 1 and ((px + py) % 5 == 0):
					col = col.darkened(0.12)
				elif t_idx == 2 and (py % 4 == 0 and (px + py) % 3 == 0):
					col = col.lightened(0.12)
				elif t_idx == 3 and (abs(px - 8) + abs(py - 8) <= 4):
					col = Color(0.50, 0.92, 0.85, 1.0)
				img.set_pixel(ox + px, py, col)

				# 第 2 行：带瘴气裂隙紫黑裂纹标记
				var rift_col := col.darkened(0.25)
				if abs(px - py) <= 1 or abs(px + py - 15) <= 1:
					rift_col = Color(0.45, 0.08, 0.52, 1.0)
				img.set_pixel(ox + px, TILE_PX + py, rift_col)

	var tex := ImageTexture.create_from_image(img)
	var atlas := TileSetAtlasSource.new()
	atlas.texture = tex
	atlas.texture_region_size = Vector2i(TILE_PX, TILE_PX)
	for row in range(2):
		for col_i in range(4):
			atlas.create_tile(Vector2i(col_i, row))

	var ts := TileSet.new()
	ts.tile_size = Vector2i(TILE_PX, TILE_PX)
	ts.add_source(atlas, 0)
	terrain_tilemap.tile_set = ts

func refresh_terrain(terrain_bytes: PackedByteArray) -> void:
	if terrain_tilemap == null or terrain_bytes.size() != _world_width * _world_height:
		return
	for y in range(_world_height):
		var row_base := y * _world_width
		for x in range(_world_width):
			var b := terrain_bytes[row_base + x]
			var t_id := b & 0x03
			var is_rift := (b & 0x80) != 0
			terrain_tilemap.set_cell(Vector2i(x, y), 0, Vector2i(t_id, 1 if is_rift else 0))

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
	var bytes: PackedByteArray = bridge.get_map_overlay_bytes(_overlay_mode)
	if bytes.size() != _world_width * _world_height * 4:
		return
	_overlay_image.set_data(_world_width, _world_height, false, Image.FORMAT_RGBA8, bytes)
	_overlay_texture.update(_overlay_image)
