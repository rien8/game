extends Node2D
class_name MainController

const MAP_W := 128
const MAP_H := 128
const BASE_TICKS_PER_SEC := 10.0 # 1x = 10 Ticks/s (36 秒/年)

@onready var bridge: WorldBridge = $WorldBridge
@onready var map_renderer: MapRenderer = $MapRenderer
@onready var entity_renderer: EntityRenderer = $EntityRenderer
@onready var camera_rig: CameraRig = $WorldViewport/Camera2D
@onready var cursor: SelectionCursor = $WorldViewport/SelectionCursor
@onready var hud: HudController = $UILayer/HudRoot
@onready var inspector: InspectorPanel = $UILayer/InspectorPanel
@onready var chronicle: ChroniclePanel = $UILayer/ChroniclePanel

var _speed_mult: int = 1
var _active_power: int = -1
var _sim_accumulator: float = 0.0
var _last_alpha: float = 1.0
var _overlay_frame_counter: int = 0
var _follow_enabled: bool = false

func _ready() -> void:
	_connect_signals()
	_start_new_world(42)

func _connect_signals() -> void:
	hud.speed_selected.connect(func(spd: int) -> void: _speed_mult = spd)
	hud.power_selected.connect(func(pid: int) -> void:
		_active_power = -1 if _active_power == pid else pid
		cursor.active_power = _active_power
	)
	hud.overlay_selected.connect(func(mode: int) -> void:
		map_renderer.set_overlay_mode(mode)
		map_renderer.refresh_overlay(bridge)
	)
	hud.restart_world.connect(func() -> void:
		_start_new_world(0)
	)
	inspector.follow_toggled.connect(func(on: bool) -> void:
		_follow_enabled = on
		if not on:
			camera_rig.clear_follow()
	)
	inspector.closed.connect(func() -> void:
		_follow_enabled = false
		cursor.has_selection = false
		camera_rig.clear_follow()
	)
	chronicle.jump_to_tile.connect(func(tx: float, ty: float) -> void:
		_follow_enabled = false
		camera_rig.focus_tile(tx, ty)
	)

func _start_new_world(seed_val: int) -> void:
	bridge.init_world(MAP_W, MAP_H, seed_val)
	map_renderer.setup(MAP_W, MAP_H)
	map_renderer.refresh_terrain(bridge.get_map_terrain_bytes())
	map_renderer.refresh_overlay(bridge)
	entity_renderer.setup()
	chronicle.clear_logs()
	inspector.clear_selection()
	hud.reset_for_new_world()
	_sim_accumulator = 0.0
	_last_alpha = 1.0
	_active_power = -1
	cursor.active_power = -1
	cursor.has_selection = false

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey:
		var ke := event as InputEventKey
		if ke.pressed and not ke.echo:
			match ke.keycode:
				KEY_SPACE:
					_speed_mult = 1 if _speed_mult == 0 else 0
				KEY_1:
					_speed_mult = 1
				KEY_2:
					_speed_mult = 10
				KEY_3:
					_speed_mult = 50
				KEY_Q:
					_active_power = -1 if _active_power == 0 else 0
					cursor.active_power = _active_power
				KEY_W:
					_active_power = -1 if _active_power == 1 else 1
					cursor.active_power = _active_power
				KEY_E:
					_active_power = -1 if _active_power == 2 else 2
					cursor.active_power = _active_power
				KEY_ESCAPE:
					_active_power = -1
					cursor.active_power = -1

	if event is InputEventMouseButton:
		var mb := event as InputEventMouseButton
		if mb.pressed and mb.button_index == MOUSE_BUTTON_RIGHT:
			_active_power = -1
			cursor.active_power = -1
		elif mb.pressed and mb.button_index == MOUSE_BUTTON_LEFT:
			var world_px := get_global_mouse_position()
			var tile_pos := world_px / 16.0
			if _active_power >= 0:
				var ok := bridge.cast_power(_active_power, int(floor(tile_pos.x)), int(floor(tile_pos.y)))
				if ok:
					map_renderer.refresh_terrain(bridge.get_map_terrain_bytes())
					map_renderer.refresh_overlay(bridge)
					hud.show_toast("神迹已降临！")
				else:
					hud.show_toast(bridge.get_last_cast_error())
			else:
				var picked: Dictionary = bridge.pick_entity_at(tile_pos.x, tile_pos.y, 1.8)
				var kind: int = int(picked.get("kind", 0))
				var id: int = int(picked.get("id", 0))
				if kind != 0 and id > 0:
					inspector.set_target(kind, id)
					cursor.has_selection = true
				else:
					inspector.clear_selection()
					cursor.has_selection = false
					_follow_enabled = false
					camera_rig.clear_follow()

func _process(delta: float) -> void:
	cursor.hover_world_px = get_global_mouse_position()

	if _speed_mult > 0:
		_sim_accumulator += delta * BASE_TICKS_PER_SEC * float(_speed_mult)
		var steps := mini(int(floor(_sim_accumulator)), 60)
		if steps > 0:
			bridge.tick(steps)
			_sim_accumulator -= float(steps)
			if _sim_accumulator > 4.0:
				_sim_accumulator = 0.0
		_last_alpha = clampf(_sim_accumulator, 0.0, 1.0)
	else:
		_sim_accumulator = 0.0

	entity_renderer.update_entities(bridge.get_entity_render_data(_last_alpha))
	entity_renderer.update_tribes(bridge.get_tribe_render_data())

	_overlay_frame_counter += 1
	if (_overlay_frame_counter % 4) == 0:
		map_renderer.refresh_overlay(bridge)

	chronicle.append_events(bridge.pop_event_logs())
	var stats := bridge.get_world_stats()
	hud.update_stats(stats, _speed_mult, _active_power, map_renderer.get_overlay_mode())

	if inspector.visible:
		var detail := inspector.refresh(bridge)
		if detail.get("alive", false):
			var pos_px := Vector2(float(detail.get("x", 0.0)) * 16.0, float(detail.get("y", 0.0)) * 16.0)
			cursor.selected_world_px = pos_px
			cursor.has_selection = true
			if _follow_enabled:
				camera_rig.set_follow_target(pos_px)
		else:
			cursor.has_selection = false
			_follow_enabled = false
			camera_rig.clear_follow()
