extends Node
## 《大荒天道》渐进式游戏引导系统核心状态机（Autoload 单例）。
##
## 双轨制设计：
##   1) 主线要务轨道（Linear Track）：按 tutorial_steps.json 顺序推进 Step 01~05，
##      每次进入步骤先查状态快照防卡死（已满足则立刻盖章跳过）。
##   2) 事件触发轨道（Just-in-Time Track）：监听世界里程碑事件与资源状态快照，
##      首次发生聚灵/先遣者解锁/个体天罚预警时弹出单条水墨说明卡，单存档只触发一次。

signal state_changed
signal step_completed(step_id: String, step_data: Dictionary)
signal jit_tip_requested(tip_data: Dictionary, event_info: Dictionary)
signal focus_world_requested(tile_x: float, tile_y: float)
signal highlight_target_changed(target_key: String, target_control: Control)

const CONFIG_PATH := "res://data/tutorial_steps.json"
const DEFAULT_SAVE_PATH := "user://tutorial_progress.json"
const UiLayers := preload("res://scripts/ui_layers.gd")
const TOOLTIP_POPUP_SCENE := preload("res://scenes/ui/tutorial/tutorial_tooltip_popup.tscn")

const EVENT_KIND_TO_NAME := {
	50: "MILESTONE_FIRST_SPIRIT_GATHER",
	51: "MILESTONE_FIRST_TRIBULATION_WARN",
	52: "MILESTONE_FIRST_BATTLE_WIN",
	53: "MILESTONE_FIRST_SUB_TRIBE_BUILT",
}

var _mainline_steps: Array = []
var _jit_tips: Array = []

var _world = null
var _shell = null

## UI 锚点注册表：key -> Array[Control]（栈式，支持弹窗覆盖后恢复底层按钮高亮）。
var _targets: Dictionary = {}

## 引导状态
var _skipped := false
var _active := false
var _current_step_index := 0
var _advancing_step := false
var _completed_steps: Array[String] = []
var _seen_jit_ids: Array[String] = []
var _shown_step_modal_ids: Array[String] = []

## UI 交互与本地补充态（用于尚未接入 C++ 持久化或即时反馈的判定）
var _camera_interacted := false
var _speed_changed := false
var _local_equipped_roles := 0
var _local_battles_won := 0
var _local_crafted_or_imprinted := false

## 自动暂停 / 恢复倍速保护
var _tip_pause_depth := 0
var _saved_speed := 1

## 全局鼠标左上角悬浮提示弹窗
var _tooltip_layer: CanvasLayer = null
var _tooltip_popup: Control = null


func _ready() -> void:
	load_config()
	_setup_tooltip_layer()


func _setup_tooltip_layer() -> void:
	if _tooltip_layer != null:
		return
	_tooltip_layer = CanvasLayer.new()
	_tooltip_layer.name = "TooltipLayer"
	UiLayers.apply_canvas_layer(_tooltip_layer, UiLayers.TOOLTIP)
	add_child(_tooltip_layer)
	_tooltip_popup = TOOLTIP_POPUP_SCENE.instantiate() as Control
	if _tooltip_popup != null:
		_tooltip_layer.add_child(_tooltip_popup)


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey:
		var ke := event as InputEventKey
		if ke.pressed and not ke.echo and ke.keycode == KEY_F8:
			if _active and not _skipped:
				debug_complete_current_step()
				get_viewport().set_input_as_handled()


func load_config(path: String = CONFIG_PATH) -> bool:
	_mainline_steps.clear()
	_jit_tips.clear()
	if not FileAccess.file_exists(path):
		return false
	var text := FileAccess.get_file_as_string(path)
	var parsed = JSON.parse_string(text)
	if not (parsed is Dictionary):
		return false
	var data: Dictionary = parsed
	var steps = data.get("mainline_steps", [])
	if steps is Array:
		_mainline_steps = steps.duplicate(true)
	var jits = data.get("jit_tips", [])
	if jits is Array:
		_jit_tips = jits.duplicate(true)
	return true


func bind_world_context(world, shell) -> void:
	_world = world
	_shell = shell


func unbind_world_context(shell = null) -> void:
	if shell == null or _shell == shell:
		_world = null
		_shell = null
		_tip_pause_depth = 0
		hide_hover_tooltip()


func show_hover_tooltip(text: String, mouse_pos: Vector2 = Vector2(-1.0, -1.0)) -> void:
	if _tooltip_popup != null and _tooltip_popup.has_method("show_tooltip"):
		_tooltip_popup.show_tooltip(text, mouse_pos)


func hide_hover_tooltip() -> void:
	if _tooltip_popup != null and _tooltip_popup.has_method("hide_tooltip"):
		_tooltip_popup.hide_tooltip()


func get_hover_tooltip_popup() -> Control:
	return _tooltip_popup


func attach_hover_tooltip(control: Control, text: String) -> void:
	if control == null or not is_instance_valid(control):
		return
	control.tooltip_text = ""
	control.set_meta("_tutorial_tooltip_text", text)
	var enter_cb := _on_control_tooltip_enter.bind(control)
	if not control.mouse_entered.is_connected(enter_cb):
		control.mouse_entered.connect(enter_cb)
	if not control.mouse_exited.is_connected(hide_hover_tooltip):
		control.mouse_exited.connect(hide_hover_tooltip)
	if not control.tree_exiting.is_connected(hide_hover_tooltip):
		control.tree_exiting.connect(hide_hover_tooltip)


func _on_control_tooltip_enter(control: Control) -> void:
	if control == null or not is_instance_valid(control):
		return
	var text := String(control.get_meta("_tutorial_tooltip_text", ""))
	if not text.is_empty():
		show_hover_tooltip(text)


# ---------------------------------------------------------------------------
# UI 锚点解耦注册
# ---------------------------------------------------------------------------

func register_target(key: String, control: Control) -> void:
	if key.is_empty() or control == null or not is_instance_valid(control):
		return
	var stack: Array = _targets.get(key, [])
	if stack.has(control):
		stack.erase(control)
	stack.append(control)
	_targets[key] = stack
	var cb := _on_target_exiting.bind(key, control)
	if not control.tree_exiting.is_connected(cb):
		control.tree_exiting.connect(cb)
	if key == get_active_highlight_key():
		highlight_target_changed.emit(key, get_active_highlight_control())


func unregister_target(key: String, control: Control) -> void:
	if not _targets.has(key):
		return
	var stack: Array = _targets[key]
	stack.erase(control)
	if stack.is_empty():
		_targets.erase(key)
	else:
		_targets[key] = stack
	if key == get_active_highlight_key():
		highlight_target_changed.emit(key, get_active_highlight_control())


func _on_target_exiting(key: String, control: Control) -> void:
	unregister_target(key, control)


func get_target_control(key: String) -> Control:
	var stack: Array = _targets.get(key, [])
	for index in range(stack.size() - 1, -1, -1):
		var candidate = stack[index]
		if candidate != null and is_instance_valid(candidate) and candidate is Control:
			return candidate as Control
	return null


func get_active_highlight_key() -> String:
	if not _active or _skipped or _advancing_step:
		return ""
	var step := get_current_step()
	return String(step.get("ui_target_key", ""))


func get_active_highlight_control() -> Control:
	var key := get_active_highlight_key()
	if key.is_empty():
		return null
	return get_target_control(key)


# ---------------------------------------------------------------------------
# 生命周期与主线状态机
# ---------------------------------------------------------------------------

func start_tutorial(skip: bool) -> void:
	if _mainline_steps.is_empty():
		load_config()
	hide_hover_tooltip()
	_skipped = skip
	_current_step_index = 0
	_advancing_step = false
	_completed_steps.clear()
	_seen_jit_ids.clear()
	_shown_step_modal_ids.clear()
	_camera_interacted = false
	_speed_changed = false
	_local_equipped_roles = 0
	_local_battles_won = 0
	_local_crafted_or_imprinted = false
	_tip_pause_depth = 0
	_saved_speed = 1

	if skip:
		_active = false
		highlight_target_changed.emit("", null)
		state_changed.emit()
		return

	_active = not _mainline_steps.is_empty()
	state_changed.emit()
	if _active:
		_enter_current_step()


func is_active() -> bool:
	return _active and not _skipped


func is_skipped() -> bool:
	return _skipped


func is_completed() -> bool:
	return not _skipped and not _active and _current_step_index >= _mainline_steps.size()


func get_current_step() -> Dictionary:
	if not _active or _skipped:
		return {}
	if _current_step_index < 0 or _current_step_index >= _mainline_steps.size():
		return {}
	return (_mainline_steps[_current_step_index] as Dictionary).duplicate(true)


func get_current_step_index() -> int:
	return _current_step_index


func get_total_steps() -> int:
	return _mainline_steps.size()


func get_completed_steps() -> Array[String]:
	return _completed_steps.duplicate()


func get_seen_jit_ids() -> Array[String]:
	return _seen_jit_ids.duplicate()


func _enter_current_step() -> void:
	if not _active or _skipped:
		return
	if _current_step_index >= _mainline_steps.size():
		_active = false
		highlight_target_changed.emit("", null)
		state_changed.emit()
		return

	var step := get_current_step()
	var snap := _get_merged_snapshot()
	# 防卡死：进入步骤前先查状态快照，已提前完成则立刻盖章完成并跳至下一步。
	if _is_step_satisfied(step, snap):
		_complete_current_step()
		return

	var target_key := String(step.get("ui_target_key", ""))
	highlight_target_changed.emit(target_key, get_target_control(target_key))
	state_changed.emit()

	var step_id := String(step.get("step_id", ""))
	if bool(step.get("pause_world", false)) and not _shown_step_modal_ids.has(step_id):
		_shown_step_modal_ids.append(step_id)
		var modal_data := {
			"jit_id": "step_tip_" + step_id,
			"title": String(step.get("title", "")),
			"body": String(step.get("tip_text", "")),
			"ui_target_key": target_key,
			"pause_world": true,
			"focus_camera_on_event": target_key == "world_first_beast_marker",
			"is_step_tip": true,
		}
		var event_info := {}
		if target_key == "world_first_beast_marker" and bool(snap.get("tutorial_beast_alive", false)):
			event_info = {
				"pos_x": int(snap.get("tutorial_beast_x", 0)),
				"pos_y": int(snap.get("tutorial_beast_y", 0)),
			}
		jit_tip_requested.emit(modal_data, event_info)


func poll_world_state() -> void:
	var snap := _get_merged_snapshot()
	if _active and not _skipped and not _advancing_step:
		var step := get_current_step()
		if not step.is_empty() and _is_step_satisfied(step, snap):
			_complete_current_step()

	# JIT 状态触发（如资源与人口满足先遣者条件）
	if not _skipped:
		for raw_tip in _jit_tips:
			var tip: Dictionary = raw_tip
			var jit_id := String(tip.get("jit_id", ""))
			if jit_id.is_empty() or _seen_jit_ids.has(jit_id):
				continue
			if String(tip.get("trigger_event", "")) == "STATE_SURPLUS_FOR_VANGUARD":
				if bool(snap.get("has_surplus_for_vanguard", false)):
					_trigger_jit_tip(tip, {})


func process_world_events(events: Array) -> void:
	if _skipped or events.is_empty():
		return
	for raw in events:
		if not (raw is Dictionary):
			continue
		var ev: Dictionary = raw
		var kind_name := String(ev.get("kind_name", ""))
		if kind_name.is_empty():
			kind_name = String(EVENT_KIND_TO_NAME.get(int(ev.get("kind", 0)), ""))
		if kind_name.is_empty():
			continue
		for raw_tip in _jit_tips:
			var tip: Dictionary = raw_tip
			var jit_id := String(tip.get("jit_id", ""))
			if jit_id.is_empty() or _seen_jit_ids.has(jit_id):
				continue
			if String(tip.get("trigger_event", "")) == kind_name:
				_trigger_jit_tip(tip, ev)


func _trigger_jit_tip(tip: Dictionary, event_info: Dictionary) -> void:
	var jit_id := String(tip.get("jit_id", ""))
	if jit_id.is_empty() or _seen_jit_ids.has(jit_id):
		return
	_seen_jit_ids.append(jit_id)
	if bool(tip.get("focus_camera_on_event", false)) and event_info.has("pos_x") and event_info.has("pos_y"):
		focus_world_requested.emit(float(event_info.get("pos_x", 0)), float(event_info.get("pos_y", 0)))
	jit_tip_requested.emit(tip.duplicate(true), event_info.duplicate(true))


func _complete_current_step() -> void:
	if _advancing_step or not _active or _skipped:
		return
	var step := get_current_step()
	if step.is_empty():
		return
	var step_id := String(step.get("step_id", ""))
	if not _completed_steps.has(step_id):
		_completed_steps.append(step_id)

	var reward: Dictionary = step.get("reward", {})
	var food := float(reward.get("food", 0))
	var wood := float(reward.get("wood", 0))
	if _world != null and (food > 0.0 or wood > 0.0) and _world.has_method("grant_tutorial_reward"):
		_world.grant_tutorial_reward(food, wood)
		if _shell != null and _shell.has_method("_refresh_all"):
			_shell._refresh_all()

	_advancing_step = true
	highlight_target_changed.emit("", null)
	step_completed.emit(step_id, step)

	# 若当前没有 UI（如纯逻辑测试）监听 step_completed，立刻推进避免卡住。
	if step_completed.get_connections().is_empty():
		confirm_step_transition()


func confirm_step_transition() -> void:
	if not _advancing_step:
		return
	_advancing_step = false
	_current_step_index += 1
	if _current_step_index >= _mainline_steps.size():
		_active = false
		highlight_target_changed.emit("", null)
		state_changed.emit()
		return
	_enter_current_step()


func debug_complete_current_step() -> void:
	if not _active or _skipped or _advancing_step:
		return
	_complete_current_step()


# ---------------------------------------------------------------------------
# 状态快照与条件评估
# ---------------------------------------------------------------------------

func _get_merged_snapshot() -> Dictionary:
	var snap := {}
	if _world != null and _world.has_method("get_tutorial_state_snapshot"):
		snap = _world.get_tutorial_state_snapshot()
	snap["equipped_weapon_roles"] = maxi(
		int(snap.get("equipped_weapon_roles", 0)),
		_local_equipped_roles
	)
	snap["battles_won"] = maxi(
		int(snap.get("battles_won", 0)),
		_local_battles_won
	)
	snap["has_crafted_or_imprinted"] = bool(snap.get("has_crafted_or_imprinted", false)) or _local_crafted_or_imprinted
	return snap


func _is_step_satisfied(step: Dictionary, snap: Dictionary) -> bool:
	var ctype := String(step.get("complete_type", ""))
	var ckey := String(step.get("complete_key", ""))
	if ctype == "ui_signal":
		if ckey == "camera_and_speed_used":
			return _camera_interacted and _speed_changed
		return false
	if ctype == "state_snapshot":
		return evaluate_snapshot_condition(ckey, snap)
	return false


static func evaluate_snapshot_condition(expr: String, snapshot: Dictionary) -> bool:
	var trimmed := expr.strip_edges()
	if trimmed.is_empty():
		return false
	for op in [">=", "<=", "==", "!=", ">", "<"]:
		var idx := trimmed.find(op)
		if idx > 0:
			var key := trimmed.substr(0, idx).strip_edges()
			var rhs_str := trimmed.substr(idx + op.length()).strip_edges()
			var lhs := int(snapshot.get(key, 0))
			var rhs := int(rhs_str)
			match op:
				">=": return lhs >= rhs
				"<=": return lhs <= rhs
				"==": return lhs == rhs
				"!=": return lhs != rhs
				">": return lhs > rhs
				"<": return lhs < rhs
	return bool(snapshot.get(trimmed, false))


# ---------------------------------------------------------------------------
# UI 交互通知入口
# ---------------------------------------------------------------------------

func notify_camera_used() -> void:
	if _camera_interacted:
		return
	_camera_interacted = true
	poll_world_state()


func notify_speed_changed(_speed: int) -> void:
	if _speed_changed:
		return
	_speed_changed = true
	poll_world_state()


func notify_focus_selected() -> void:
	poll_world_state()


func notify_weapon_roles_equipped(role_count: int) -> void:
	if role_count > _local_equipped_roles:
		_local_equipped_roles = role_count
	poll_world_state()


func notify_tactics_victory() -> void:
	_local_battles_won += 1
	poll_world_state()


func notify_crafted_or_imprinted() -> void:
	_local_crafted_or_imprinted = true
	poll_world_state()


func request_focus_on_current_target() -> void:
	var step := get_current_step()
	if step.is_empty():
		return
	var target_key := String(step.get("ui_target_key", ""))
	if target_key == "world_first_beast_marker":
		var snap := _get_merged_snapshot()
		if bool(snap.get("tutorial_beast_alive", false)):
			focus_world_requested.emit(float(snap.get("tutorial_beast_x", 0)), float(snap.get("tutorial_beast_y", 0)))
			return
		if snap.has("capital_x") and snap.has("capital_y"):
			focus_world_requested.emit(float(snap.get("capital_x", 0)), float(snap.get("capital_y", 0)))
			return
	highlight_target_changed.emit(target_key, get_target_control(target_key))


# ---------------------------------------------------------------------------
# 自动暂停 / 恢复倍速保护
# ---------------------------------------------------------------------------

func pause_for_tip() -> void:
	if _tip_pause_depth == 0:
		if _shell != null and _shell.has_method("get_sim_speed") and _shell.has_method("set_sim_speed"):
			_saved_speed = int(_shell.get_sim_speed())
			if _saved_speed != 0:
				_shell.set_sim_speed(0, false)
	_tip_pause_depth += 1


func resume_after_tip() -> void:
	if _tip_pause_depth <= 0:
		_tip_pause_depth = 0
		return
	_tip_pause_depth -= 1
	if _tip_pause_depth == 0:
		if _shell != null and _shell.has_method("set_sim_speed"):
			_shell.set_sim_speed(_saved_speed, false)


func get_saved_speed() -> int:
	return _saved_speed


# ---------------------------------------------------------------------------
# 存档序列化
# ---------------------------------------------------------------------------

func serialize_progress() -> Dictionary:
	return {
		"version": 1,
		"skipped": _skipped,
		"active": _active,
		"current_step_id": String(get_current_step().get("step_id", "")),
		"current_step_index": _current_step_index,
		"completed_steps": _completed_steps.duplicate(),
		"seen_jit_ids": _seen_jit_ids.duplicate(),
		"shown_step_modal_ids": _shown_step_modal_ids.duplicate(),
		"camera_interacted": _camera_interacted,
		"speed_changed": _speed_changed,
		"local_equipped_roles": _local_equipped_roles,
		"local_battles_won": _local_battles_won,
		"local_crafted_or_imprinted": _local_crafted_or_imprinted,
	}


func load_progress(data: Dictionary) -> void:
	if _mainline_steps.is_empty():
		load_config()
	_skipped = bool(data.get("skipped", false))
	_advancing_step = false
	_tip_pause_depth = 0

	_completed_steps.clear()
	for s in data.get("completed_steps", []):
		_completed_steps.append(String(s))

	_seen_jit_ids.clear()
	for j in data.get("seen_jit_ids", []):
		_seen_jit_ids.append(String(j))

	_shown_step_modal_ids.clear()
	for m in data.get("shown_step_modal_ids", []):
		_shown_step_modal_ids.append(String(m))

	_camera_interacted = bool(data.get("camera_interacted", false))
	_speed_changed = bool(data.get("speed_changed", false))
	_local_equipped_roles = int(data.get("local_equipped_roles", 0))
	_local_battles_won = int(data.get("local_battles_won", 0))
	_local_crafted_or_imprinted = bool(data.get("local_crafted_or_imprinted", false))

	var target_id := String(data.get("current_step_id", ""))
	if not target_id.is_empty():
		var resolved_idx := _find_step_index(target_id)
		_current_step_index = resolved_idx if resolved_idx >= 0 else int(data.get("current_step_index", 0))
	else:
		_current_step_index = int(data.get("current_step_index", _completed_steps.size()))

	if _skipped or _current_step_index >= _mainline_steps.size():
		_active = false
		highlight_target_changed.emit("", null)
	else:
		_active = bool(data.get("active", true))
		var step := get_current_step()
		var key := String(step.get("ui_target_key", "")) if _active else ""
		highlight_target_changed.emit(key, get_target_control(key) if not key.is_empty() else null)
	state_changed.emit()


func _find_step_index(step_id: String) -> int:
	for idx in range(_mainline_steps.size()):
		if String((_mainline_steps[idx] as Dictionary).get("step_id", "")) == step_id:
			return idx
	return -1


func save_progress_to_file(path: String = DEFAULT_SAVE_PATH) -> bool:
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		return false
	file.store_string(JSON.stringify(serialize_progress(), "  "))
	file.close()
	return true


func load_progress_from_file(path: String = DEFAULT_SAVE_PATH) -> bool:
	if not FileAccess.file_exists(path):
		return false
	var text := FileAccess.get_file_as_string(path)
	var parsed = JSON.parse_string(text)
	if not (parsed is Dictionary):
		return false
	load_progress(parsed as Dictionary)
	return true
