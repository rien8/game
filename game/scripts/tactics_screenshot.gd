extends SceneTree
## P4.5 战棋场景 / HUD 窗口截图（必须用窗口版 Godot；headless 没有真实渲染）。
##
##   godot\Godot_v4.7.2-stable_win64_console.exe --path game \
##       --script res://scripts/tactics_screenshot.gd
##
## 产出（E:/work/sandbox-sim/build/reports/）：
##   * p45_tactics.png          —— 布局全貌（选中当前单位：金边 + 翠玉可达 + 朱砂射程 + 悬停技能预览）
##   * p45_tactics_selected.png —— 选中高亮特写（放大到当前单位）
##   * p45_tactics_result.png   —— 自动战斗打完后的「胜/负」结算 overlay
##   * p45_shell_entry.png      —— world_shell 底部「演武场」按钮可见可点
##   * p45_shell_overlay.png    —— 点开「演武场」后战棋覆盖层出现（世界壳保留）
## 另外：窗口真实渲染采样 3 秒，断言 TACTICS_FPS_AVG ≥ 30。
## 成功打印 SCREENSHOT_OK 并 quit(0)；失败 SCREENSHOT_FAIL 并 quit(1)。
## 像素检查（颜色数 > 800、非全黑）由 Pillow 在外部执行。

const SEED := 2025
const DOMAIN := 0
const KIND_HUNT := 0
const SIZE_MEDIUM := 1
const OUT_DIR := "E:/work/sandbox-sim/build/reports"
const OUT_LAYOUT := OUT_DIR + "/p45_tactics.png"
const OUT_SELECTED := OUT_DIR + "/p45_tactics_selected.png"
const OUT_RESULT := OUT_DIR + "/p45_tactics_result.png"
const OUT_SHELL_ENTRY := OUT_DIR + "/p45_shell_entry.png"
const OUT_SHELL_OVERLAY := OUT_DIR + "/p45_shell_overlay.png"
const WATCHDOG_SECONDS := 240.0
const FPS_MIN := 30.0
const FPS_SAMPLE_SECONDS := 3.0
const WINDOW_WIDTH := 1440
const WINDOW_HEIGHT := 900

const RunCfg := preload("res://scripts/run_config.gd")
const TACTICS_SCENE := "res://scenes/tactics.tscn"
const SHELL_SCENE := "res://scenes/world_shell.tscn"

var _frames_waited := 0


func _init() -> void:
	_run()
	_watchdog()


func _watchdog() -> void:
	await create_timer(WATCHDOG_SECONDS).timeout
	printerr("SCREENSHOT_FAIL: watchdog timeout after %.0fs" % WATCHDOG_SECONDS)
	quit(1)


func _fail(message: String) -> void:
	printerr("SCREENSHOT_FAIL: " + message)
	quit(1)


func _wait_frames(count: int) -> void:
	for _index in range(count):
		await process_frame
		_frames_waited += 1


func _save_viewport(path: String) -> bool:
	await RenderingServer.frame_post_draw
	var image: Image = root.get_texture().get_image()
	if image == null or image.is_empty():
		_fail("viewport image is empty for %s" % path)
		return false
	var error := image.save_png(path)
	if error != OK:
		_fail("save_png(%s) error=%d" % [path, error])
		return false
	print("SCREENSHOT_SAVED=%s size=%dx%d" % [path, image.get_width(), image.get_height()])
	return true


func _run() -> void:
	if not ClassDB.class_exists("DahuangBattle"):
		_fail("DahuangBattle class not registered")
		return
	DirAccess.make_dir_recursive_absolute(OUT_DIR)
	await _wait_frames(1)

	root.content_scale_mode = Window.CONTENT_SCALE_MODE_DISABLED
	if DisplayServer.window_get_size() != Vector2i(WINDOW_WIDTH, WINDOW_HEIGHT):
		DisplayServer.window_set_size(Vector2i(WINDOW_WIDTH, WINDOW_HEIGHT))
	await _wait_frames(2)

	var battle: Object = ClassDB.instantiate("DahuangBattle")
	if battle == null:
		_fail("DahuangBattle instantiate failed")
		return
	if not bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN)):
		_fail("battle.create failed: %s" % String(battle.last_error()))
		return

	var scene: PackedScene = load(TACTICS_SCENE)
	if scene == null:
		_fail("%s load failed" % TACTICS_SCENE)
		return
	var tactics: Node = scene.instantiate()
	if tactics == null:
		_fail("tactics.tscn instantiate failed")
		return
	tactics.call("setup", battle)
	root.add_child(tactics)
	await _wait_frames(4)

	# --- 1. 选中当前单位（高亮可达 / 射程）+ 悬停战技预览 --------------------
	# CTB 速度快的异兽可能先手：先让 AI 走到我方回合，截图才是「玩家指挥」状态。
	var advanced := 0
	while advanced < 12:
		var cur_id := int(battle.current_unit_id())
		var cur_info := _unit_by_id(battle, cur_id)
		if cur_info.is_empty() or int(cur_info.get("team", 1)) == 0:
			break
		if bool(battle.finished()):
			break
		tactics.call("press_ai_step")
		advanced += 1
		await _wait_frames(1)
	var current_id := int(battle.current_unit_id())
	var current_info := _unit_by_id(battle, current_id)
	if current_info.is_empty():
		_fail("current unit %d missing from unit_info" % current_id)
		return
	if int(current_info.get("team", 1)) != 0:
		_fail("AI 先手 %d 步后仍不是我方回合（current=%s）" % [
			advanced, String(current_info.get("name", "?")),
		])
		return
	print("TACTICS_TURN_OK advanced=%d current=%s team=%d" % [
		advanced, String(current_info.get("name", "?")), int(current_info.get("team", 1)),
	])

	# 继续用 AI 推进到我方单位已进入可预览距离（含伤害/命中），让技能预览有真实数值。
	var engage_steps := 0
	var engaged: Dictionary = {}
	while engage_steps < 80:
		if bool(battle.finished()):
			_fail("推进到交战距离前战斗已结束")
			return
		var cur_id := int(battle.current_unit_id())
		var cur_info := _unit_by_id(battle, cur_id)
		if not cur_info.is_empty() and int(cur_info.get("team", 1)) == 0:
			engaged = _find_preview_target(battle, cur_id, cur_info)
			if not engaged.is_empty():
				break
		tactics.call("press_ai_step")
		engage_steps += 1
		await _wait_frames(1)
	if engaged.is_empty():
		_fail("推进 %d 步后仍没有可预览目标（skill_preview 无 valid 且普攻不在射程）" % engage_steps)
		return
	current_id = int(battle.current_unit_id())
	current_info = _unit_by_id(battle, current_id)
	var target_info: Dictionary = engaged.get("info", {})
	print("TACTICS_ENGAGE_OK steps=%d current=%s target=%s skill_valid=%s" % [
		engage_steps, String(current_info.get("name", "?")),
		String(target_info.get("name", "?")), str(bool(engaged.get("skill_valid", false))),
	])
	var hex_view: Node = tactics.call("hex_view_node")
	hex_view.call("set_highlight", current_id)
	var skill_ok := false
	var preview_text := ""
	if bool(engaged.get("skill_valid", false)):
		skill_ok = bool(tactics.call("select_skill_for_shot", 0))
		if not skill_ok:
			_fail("select_skill_for_shot(0) 失败：%s" % String(tactics.call("status_text")))
			return
	else:
		tactics.call("enter_attack_mode")
		skill_ok = false
	preview_text = String(tactics.call(
		"hover_tile_for_shot", int(target_info.get("x", 0)), int(target_info.get("y", 0))
	))
	await _wait_frames(3)
	var layout_saved: bool = await _save_viewport(OUT_LAYOUT)
	if not layout_saved:
		return
	print("TACTICS_SHOT_OK mode=%s current=%s skill_selected=%s preview=%s" % [
		String(tactics.call("mode_name")), String(current_info.get("name", "?")),
		str(skill_ok), preview_text,
	])
	if not (preview_text.contains("命中") and preview_text.contains("伤害")):
		_fail("预览行缺少命中率/伤害区间：%s" % preview_text)
		return

	# --- 2. 选中高亮特写：放大到当前单位 --------------------------------------
	tactics.call("focus_tile_for_shot", int(current_info["x"]), int(current_info["y"]), 1.35)
	await _wait_frames(3)
	var selected_saved: bool = await _save_viewport(OUT_SELECTED)
	if not selected_saved:
		return
	print("TACTICS_SELECTED_SHOT_OK zoom=1.35 tile=(%d,%d)" % [
		int(current_info["x"]), int(current_info["y"]),
	])

	# --- 2b. 键盘 / 右键输入链路：1~4 选技能、右键取消 ------------------------
	var input_ok := await _check_input_mapping(tactics)
	if not input_ok:
		return

	# --- 3. 窗口真实渲染帧率：3 秒采样（高亮 / 悬停态） -----------------------
	tactics.call("fit_board_for_shot")
	await _wait_frames(6)
	var start_us := Time.get_ticks_usec()
	var frames := 0
	var fps_total := 0.0
	while float(Time.get_ticks_usec() - start_us) / 1000000.0 < FPS_SAMPLE_SECONDS:
		await process_frame
		fps_total += Engine.get_frames_per_second()
		frames += 1
	var fps_avg := fps_total / float(maxi(frames, 1))
	var elapsed := float(Time.get_ticks_usec() - start_us) / 1000000.0
	print("TACTICS_FPS_AVG=%.1f frames=%d seconds=%.2f board=%dx%d" % [
		fps_avg, frames, elapsed, int(battle.width()), int(battle.height()),
	])
	if fps_avg < FPS_MIN:
		_fail("TACTICS_FPS_AVG=%.1f < %.0f" % [fps_avg, FPS_MIN])
		return

	# --- 4. 自动战斗打完 → 胜/负结算 overlay ---------------------------------
	var finished := bool(tactics.call("press_auto_battle"))
	if not bool(battle.finished()):
		_fail("press_auto_battle did not finish the battle")
		return
	if not bool(tactics.call("result_visible")):
		_fail("result overlay is not visible after auto battle")
		return
	await _wait_frames(3)
	var result_saved: bool = await _save_viewport(OUT_RESULT)
	if not result_saved:
		return
	print("TACTICS_RESULT_SHOT_OK winner=%d turns=%d text=%s" % [
		int(battle.winner()), int(battle.turns()), String(tactics.call("result_text")),
	])

	# 释放战棋场景，进入世界壳入口截图。
	root.remove_child(tactics)
	tactics.queue_free()
	tactics = null
	hex_view = null
	battle = null
	await _wait_frames(2)

	# --- 5. world_shell「演武场」入口：按钮可见可点 → 覆盖层出现 --------------
	var shell_ok: bool = await _capture_shell_entry()
	if not shell_ok:
		return
	print("SCREENSHOT_OK frames=%d version=%s" % [
		_frames_waited, Engine.get_version_info().get("string", ""),
	])
	quit(0)


## 键盘 1~4 / 右键取消 的真实输入链路（Input.parse_input_event → _unhandled_input）。
func _check_input_mapping(tactics: Node) -> bool:
	_send_key(KEY_1)
	await _wait_frames(2)
	var after_key := String(tactics.call("mode_name"))
	if after_key != "skill":
		_fail("键盘 1 未进入技能模式：mode=%s status=%s" % [
			after_key, String(tactics.call("status_text")),
		])
		return false
	_send_right_click()
	await _wait_frames(2)
	var after_right := String(tactics.call("mode_name"))
	if after_right != "idle":
		_fail("右键未取消技能模式：mode=%s" % after_right)
		return false
	print("TACTICS_INPUT_OK key_1=%s right_click_cancel=%s" % [after_key, after_right])
	return true


func _send_key(keycode: int) -> void:
	var event := InputEventKey.new()
	event.keycode = keycode
	event.physical_keycode = keycode
	event.pressed = true
	Input.parse_input_event(event)


func _send_right_click() -> void:
	var event := InputEventMouseButton.new()
	event.button_index = MOUSE_BUTTON_RIGHT
	event.pressed = true
	event.position = Vector2(700.0, 420.0)
	Input.parse_input_event(event)


func _capture_shell_entry() -> bool:
	RunCfg.domain = DOMAIN
	RunCfg.scale = 1
	RunCfg.population = 15
	RunCfg.difficulty = 1
	RunCfg.seed_value = SEED
	RunCfg.fate_granted = 100
	RunCfg.fate_spent = 0
	RunCfg.fate_remaining = 100
	RunCfg.fate_option_indices = PackedInt32Array()

	var shell_scene: PackedScene = load(SHELL_SCENE)
	if shell_scene == null:
		_fail("%s load failed" % SHELL_SCENE)
		return false
	var shell: Node = shell_scene.instantiate()
	if shell == null:
		_fail("world_shell.tscn instantiate failed")
		return false
	root.add_child(shell)
	await _wait_frames(5)
	var world = shell.get("_world")
	if world == null:
		_fail("world_shell._world is null")
		return false
	shell.call("_on_pause")
	await _wait_frames(2)
	# Q35：覆盖层打开前后世界状态必须逐位不变（沙盒战不读写世界）。
	var stats_before: Dictionary = world.stats()
	var hash_before := int(stats_before.get("state_hash", 0))
	var tick_before := int(stats_before.get("tick", -1))

	var tactics_button: Button = shell.get_node("Margin/Layout/PanelBar/TacticsButton")
	if tactics_button == null:
		_fail("world_shell 缺少「演武场」按钮（TacticsButton）")
		return false
	var button_text := tactics_button.text
	var button_visible := tactics_button.is_visible_in_tree()
	var button_rect := tactics_button.get_global_rect()
	if not button_visible or tactics_button.disabled:
		_fail("「演武场」按钮不可见或不可点：visible=%s disabled=%s" % [
			str(button_visible), str(tactics_button.disabled),
		])
		return false
	if not button_rect.has_area():
		_fail("「演武场」按钮 rect 为空")
		return false
	var saved_entry: bool = await _save_viewport(OUT_SHELL_ENTRY)
	if not saved_entry:
		return false
	print("SHELL_TACTICS_BUTTON_OK text=%s visible=%s rect=(%.0f,%.0f,%.0fx%.0f)" % [
		button_text, str(button_visible), button_rect.position.x, button_rect.position.y,
		button_rect.size.x, button_rect.size.y,
	])

	# 真实点击（emit pressed，走按钮信号 → world_shell.open_tactics）。
	tactics_button.pressed.emit()
	await _wait_frames(5)
	var overlay = shell.get("_tactics")
	if overlay == null:
		_fail("点击「演武场」后覆盖层未创建")
		return false
	if not (overlay is Control) or not (overlay as Control).is_visible_in_tree():
		_fail("演武场覆盖层不可见")
		return false
	var overlay_battle = overlay.call("battle_node")
	if overlay_battle == null:
		_fail("演武场覆盖层未创建 DahuangBattle")
		return false
	var covered_width: float = (overlay as Control).get_global_rect().size.x
	var covered_height: float = (overlay as Control).get_global_rect().size.y
	if covered_width < 1000.0 or covered_height < 600.0:
		_fail("覆盖层尺寸异常：%.0fx%.0f" % [covered_width, covered_height])
		return false
	var saved_overlay: bool = await _save_viewport(OUT_SHELL_OVERLAY)
	if not saved_overlay:
		return false
	print("SHELL_TACTICS_OVERLAY_OK board=%dx%d units=%d size=%.0fx%.0f seed=%d domain=%d" % [
		int(overlay_battle.width()), int(overlay_battle.height()),
		int(overlay_battle.unit_count()), covered_width, covered_height,
		int(overlay.get("seed")), int(overlay.get("domain")),
	])

	# 关闭覆盖层：走战棋场景真实的「返回世界壳」链路（closed 信号 → world_shell 释放），
	# 并确认世界壳仍在、世界状态逐位不变。
	overlay.call("return_to_world_shell")
	await _wait_frames(3)
	if shell.get("_tactics") != null:
		_fail("返回世界壳后覆盖层未释放")
		return false
	if shell.get("_world") == null:
		_fail("关闭演武场后世界实例丢失（Q35：世界状态必须保持）")
		return false
	var stats_after: Dictionary = world.stats()
	var hash_after := int(stats_after.get("state_hash", 0))
	var tick_after := int(stats_after.get("tick", -1))
	if hash_before != hash_after or tick_before != tick_after:
		_fail("Q35 失败：演武场前后世界状态变化 hash %d→%d / tick %d→%d" % [
			hash_before, hash_after, tick_before, tick_after,
		])
		return false
	print("Q35_WORLD_UNCHANGED_OK state_hash=%d tick=%d" % [hash_after, tick_after])
	root.remove_child(shell)
	shell.queue_free()
	shell = null
	await _wait_frames(2)
	return true


func _unit_by_id(battle: Object, unit_id: int) -> Dictionary:
	var count := int(battle.unit_count())
	for index in range(count):
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("id", -1)) == unit_id:
			return info
	return {}


## 找一个「当前单位能预览出伤害数值」的敌方目标：优先技能栏首个战技，
## 否则退化为普攻射程内的敌人。返回 { "info": Dictionary, "skill_valid": bool }。
func _find_preview_target(battle: Object, current_id: int, info: Dictionary) -> Dictionary:
	var skills: PackedInt32Array = info.get("skills", PackedInt32Array())
	var skill_id := int(skills[0]) if skills.size() > 0 else 0
	var attack_range: PackedInt32Array = battle.attack_range(current_id)
	var fallback: Dictionary = {}
	var count := int(battle.unit_count())
	for index in range(count):
		var enemy: Dictionary = battle.unit_info(index)
		if int(enemy.get("team", 0)) == 0:
			continue
		if int(enemy.get("hp", 0)) <= 0 or bool(enemy.get("extracted", false)):
			continue
		var enemy_x := int(enemy.get("x", 0))
		var enemy_y := int(enemy.get("y", 0))
		if skills.size() > 0:
			var preview: Dictionary = battle.skill_preview(current_id, skill_id, enemy_x, enemy_y)
			if bool(preview.get("valid", false)) and int(preview.get("damage_max", 0)) > 0:
				return {"info": enemy, "skill_valid": true}
		if fallback.is_empty() and _range_contains(attack_range, enemy_x, enemy_y):
			fallback = {"info": enemy, "skill_valid": false}
	return fallback


func _range_contains(values: PackedInt32Array, x: int, y: int) -> bool:
	var index := 0
	while index + 1 < values.size():
		if values[index] == x and values[index + 1] == y:
			return true
		index += 2
	return false


func _first_enemy(battle: Object) -> Dictionary:
	var count := int(battle.unit_count())
	for index in range(count):
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("team", 0)) == 1 and int(info.get("hp", 0)) > 0:
			return info
	return {}
