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
var _active_map_tool: int = 0
var _sim_accumulator: float = 0.0
var _overlay_frame_counter: int = 0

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
	hud.map_tool_selected.connect(func(tid: int) -> void:
		_active_map_tool = tid
		_active_power = -1
		cursor.active_power = -1
	)
	hud.reseed_map_requested.connect(func() -> void:
		_start_new_world(0)
	)
	hud.restart_world.connect(func() -> void:
		_start_new_world(0)
	)
	chronicle.jump_to_tile.connect(func(tx: float, ty: float) -> void:
		camera_rig.focus_tile(tx, ty)
	)

func _start_new_world(seed_val: int) -> void:
	bridge.init_world(MAP_W, MAP_H, seed_val)
	map_renderer.setup(MAP_W, MAP_H)
	map_renderer.refresh_from_bridge(bridge)
	map_renderer.refresh_overlay(bridge)
	chronicle.clear_logs()
	inspector.clear_selection()
	hud.reset_for_new_world()
	_sim_accumulator = 0.0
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
				KEY_E:
					_active_power = -1 if _active_power == 1 else 1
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
			var tx := int(floor(world_px.x / 16.0))
			var ty := int(floor(world_px.y / 16.0))
			if _active_power >= 0:
				var ok := bridge.pcg_cast_divine(mini(_active_power, 1), tx, ty)
				if ok:
					map_renderer.refresh_from_bridge(bridge)
					map_renderer.refresh_overlay(bridge)
					hud.show_toast("天道神迹已降临！")
				else:
					hud.show_toast(bridge.get_last_cast_error())
			else:
				_apply_map_sandbox_tool(tx, ty)

func _apply_map_sandbox_tool(tx: int, ty: int) -> void:
	var ok := true
	match _active_map_tool:
		0:
			pass
		1:
			ok = bridge.pcg_place_settlement(tx, ty, false)
			if ok:
				hud.show_toast("已建立小型聚落")
		2:
			ok = bridge.pcg_place_settlement(tx, ty, true)
			if ok:
				hud.show_toast("已建起大型聚落")
		3:
			ok = bridge.pcg_ruin_settlement(tx, ty)
			if ok:
				hud.show_toast("部落灭绝，聚落破败（随时间将被自然同化）")
		4:
			ok = bridge.pcg_apply_activity(0, tx, ty, 4.5, 1.5)
			if ok:
				hud.show_toast("已施加人兽采食踩踏压力")
		5:
			ok = bridge.pcg_apply_activity(1, tx, ty, 4.5, 1.5)
			if ok:
				hud.show_toast("已施加人类伐木开垦")
		6:
			ok = bridge.pcg_cast_divine(0, tx, ty)
			if ok:
				hud.show_toast("天道聚灵成脉")
		7:
			ok = bridge.pcg_cast_divine(1, tx, ty)
			if ok:
				hud.show_toast("天雷净煞封隙")
		8:
			ok = bridge.pcg_trigger_calamity(0, tx, ty, 8.0)
			if ok:
				hud.show_toast("煞潮喷发！")
		9:
			ok = bridge.pcg_trigger_calamity(1, tx, ty, 8.0)
			if ok:
				hud.show_toast("赤地大旱！")
		10:
			ok = bridge.pcg_trigger_calamity(2, tx, ty, 8.0)
			if ok:
				hud.show_toast("洪泽漫溢！")
		11:
			ok = bridge.pcg_trigger_calamity(3, tx, ty, 7.0)
			if ok:
				hud.show_toast("山崩地裂！")

	if not ok:
		hud.show_toast(bridge.get_last_cast_error())
	hud.update_pcg_tile_readout(bridge.get_pcg_tile_info(tx, ty))
	map_renderer.refresh_from_bridge(bridge)
	map_renderer.refresh_overlay(bridge)

func _process(delta: float) -> void:
	cursor.hover_world_px = get_global_mouse_position()

	if _speed_mult > 0:
		_sim_accumulator += delta * BASE_TICKS_PER_SEC * float(_speed_mult)
		var steps := mini(int(floor(_sim_accumulator)), 60)
		if steps > 0:
			bridge.tick_pcg_map(steps)
			_sim_accumulator -= float(steps)
			if _sim_accumulator > 4.0:
				_sim_accumulator = 0.0
	else:
		_sim_accumulator = 0.0

	map_renderer.refresh_from_bridge(bridge)

	_overlay_frame_counter += 1
	if (_overlay_frame_counter % 4) == 0:
		map_renderer.refresh_overlay(bridge)

	chronicle.append_events(bridge.pop_pcg_change_logs())

	var pcg_revs := bridge.get_pcg_map_revisions()
	var stats := bridge.get_world_stats()
	stats["year"] = pcg_revs.get("year", 1)
	hud.update_stats(stats, _speed_mult, _active_power, map_renderer.get_overlay_mode())
