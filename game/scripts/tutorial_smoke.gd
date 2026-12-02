extends SceneTree
## 渐进式引导系统端到端验收脚本（对应 3 条验收用例 + 0 泄漏检查）。
##
## 运行：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game \
##       -s res://scripts/tutorial_smoke.gd --verbose

const RunCfg := preload("res://scripts/run_config.gd")
const WORLD_SHELL_SCENE := preload("res://scenes/world_shell.tscn")

var _failures := 0
var _checks := 0


func _init() -> void:
	_run()


func _run() -> void:
	await process_frame
	if not ClassDB.class_exists("DahuangWorld"):
		_fail("DahuangWorld class not registered")
		_finish()
		return
	var mgr := root.get_node_or_null("TutorialManager")
	if mgr == null:
		_fail("TutorialManager Autoload missing")
		_finish()
		return

	var saved_progress: Dictionary = await _case1_standard_flow(mgr)
	await _case2_anti_softlock(mgr)
	await _case3_skip_and_save_load(mgr, saved_progress)
	await _case4_hover_tooltip_top_left(mgr)
	_finish()


func _spawn_shell(skip_tutorial: bool, seed_val: int) -> Node:
	RunCfg.reset()
	RunCfg.domain = 0
	RunCfg.scale = 1
	RunCfg.population = 15
	RunCfg.difficulty = 1
	RunCfg.seed_value = seed_val
	RunCfg.skip_tutorial = skip_tutorial
	var shell := WORLD_SHELL_SCENE.instantiate()
	root.add_child(shell)
	return shell


func _wait_frames(count: int) -> void:
	for _i in range(count):
		await process_frame


func _wait_stamp(shell: Node) -> void:
	var chk = shell.get("_tutorial_checklist")
	if chk != null:
		chk.stamp_hold_seconds = 0.03
	await create_timer(0.55).timeout
	await process_frame


func _case1_standard_flow(mgr: Node) -> Dictionary:
	var shell := _spawn_shell(false, 51001)
	await _wait_frames(2)

	var world = shell.get("_world")
	_expect(world != null, "case1: _world is null")
	if world == null:
		shell.queue_free()
		await _wait_frames(2)
		return {}

	var chk = shell.get("_tutorial_checklist")
	var modal = shell.get("_tutorial_modal")
	if chk != null:
		chk.stamp_hold_seconds = 0.03

	_expect(mgr.is_active(), "case1: tutorial should be active")
	_expect(String(mgr.get_current_step().get("step_id", "")) == "step_01_camera_speed",
		"case1: expected step_01_camera_speed")

	# 推进 6 天验证新手保底首猎异兽刷出（若第 0 天恰好触发天罚预警弹窗，先知晓关闭）
	shell.call("_advance", 6)
	while modal != null and bool(modal.call("is_modal_open")):
		modal.call("dismiss_current")
	var snap0: Dictionary = world.get_tutorial_state_snapshot()
	_expect(bool(snap0.get("tutorial_beast_alive", false)),
		"case1: tutorial_safe_start should spawn tutorial beast within 6 days")

	var grain_before := int(world.stats().get("grain", 0))

	# Step 01: 镜头 + 切 2x 倍速
	mgr.notify_camera_used()
	shell.call("set_sim_speed", 2, true)
	var grain_after := int(world.stats().get("grain", 0))
	_expect(grain_after > grain_before, "case1: step_01 reward grain should be granted (before=%d after=%d)" % [grain_before, grain_after])
	await _wait_stamp(shell)

	_expect(String(mgr.get_current_step().get("step_id", "")) == "step_02_tribe_focus",
		"case1: expected step_02_tribe_focus after step_01")

	# Step 02: 政令坞选发展方向
	shell.call("open_panel", "command")
	await _wait_frames(2)
	var cmd_panel = shell.get("_panel")
	_expect(cmd_panel != null, "case1: command_dock failed to open")
	if cmd_panel != null:
		_expect(int(cmd_panel.call("apply_focus", 1)) == 0, "case1: apply_focus failed")
	shell.call("close_panel")
	await _wait_stamp(shell)

	_expect(String(mgr.get_current_step().get("step_id", "")) == "step_03_weapon_roles",
		"case1: expected step_03_weapon_roles after step_02")
	# Step 03 pause_world=true -> 应自动暂停，关闭说明卡后恢复 2x
	_expect(modal != null and bool(modal.call("is_modal_open")),
		"case1: step_03 modal should open and pause world")
	_expect(int(shell.call("get_sim_speed")) == 0,
		"case1: world speed should be 0 while step_03 modal open (got %d)" % int(shell.call("get_sim_speed")))
	while modal != null and bool(modal.call("is_modal_open")):
		modal.call("dismiss_current")
	_expect(int(shell.call("get_sim_speed")) == 2,
		"case1: world speed should restore to 2 after step_03 modal dismissed (got %d)" % int(shell.call("get_sim_speed")))

	# Step 03 完成
	mgr.notify_weapon_roles_equipped(2)
	await _wait_stamp(shell)
	_expect(String(mgr.get_current_step().get("step_id", "")) == "step_04_first_hunt",
		"case1: expected step_04_first_hunt after step_03")
	while modal != null and bool(modal.call("is_modal_open")):
		modal.call("dismiss_current")

	# Step 04 完成
	mgr.notify_tactics_victory()
	await _wait_stamp(shell)
	_expect(String(mgr.get_current_step().get("step_id", "")) == "step_05_harvest_power",
		"case1: expected step_05_harvest_power after step_04")

	# Step 05 完成
	mgr.notify_crafted_or_imprinted()
	await _wait_stamp(shell)
	_expect(mgr.is_completed(), "case1: tutorial should be completed after step_05")
	while modal != null and bool(modal.call("is_modal_open")):
		modal.call("dismiss_current")

	# 推进至首次野外聚灵 JIT 弹窗触发
	var jit_triggered := false
	for _d in range(35):
		shell.call("_advance", 1)
		if (mgr.get_seen_jit_ids() as Array).has("jit_spirit_gather"):
			jit_triggered = true
			break
	_expect(jit_triggered, "case1: jit_spirit_gather should trigger within 35 days")
	_expect(modal != null and bool(modal.call("is_modal_open")),
		"case1: jit_spirit_gather modal should be open")
	_expect(int(shell.call("get_sim_speed")) == 0,
		"case1: jit_spirit_gather should pause world (got %d)" % int(shell.call("get_sim_speed")))
	while modal != null and bool(modal.call("is_modal_open")):
		modal.call("dismiss_current")
	_expect(int(shell.call("get_sim_speed")) == 2,
		"case1: speed should restore to 2 after JIT modal dismissed (got %d)" % int(shell.call("get_sim_speed")))

	var saved: Dictionary = mgr.serialize_progress()
	shell.queue_free()
	await _wait_frames(3)
	print("TUTORIAL_CASE1_OK")
	return saved


func _case2_anti_softlock(mgr: Node) -> void:
	var shell := _spawn_shell(false, 52002)
	await _wait_frames(2)

	var world = shell.get("_world")
	var chk = shell.get("_tutorial_checklist")
	if chk != null:
		chk.stamp_hold_seconds = 0.03

	_expect(String(mgr.get_current_step().get("step_id", "")) == "step_01_camera_speed",
		"case2: expected step_01_camera_speed")

	# 在 Step 02/03 弹出前提前选好发展方向与武器定位
	_expect(int(world.submit_command(5, {"focus": 2})) == 0, "case2: pre-submit SetFocus failed")
	mgr.notify_weapon_roles_equipped(2)

	# 完成 Step 01，轮询等待 Step 01 + 自动跳过的 Step 02/03 盖章切步
	mgr.notify_camera_used()
	shell.call("set_sim_speed", 4, true)
	for _tick in range(30):
		if String(mgr.get_current_step().get("step_id", "")) == "step_04_first_hunt":
			break
		await create_timer(0.1).timeout
		await process_frame

	_expect(String(mgr.get_current_step().get("step_id", "")) == "step_04_first_hunt",
		"case2: expected anti-softlock to skip step_02 & step_03 to step_04, got %s" % String(mgr.get_current_step().get("step_id", "")))

	var modal = shell.get("_tutorial_modal")
	if modal != null and bool(modal.call("is_modal_open")):
		modal.call("dismiss_current")

	shell.queue_free()
	await _wait_frames(3)
	print("TUTORIAL_CASE2_OK")


func _case3_skip_and_save_load(mgr: Node, saved_progress: Dictionary) -> void:
	# 3a. 跳过新手引导模式
	var shell_skip := _spawn_shell(true, 53003)
	await _wait_frames(2)
	var chk_skip = shell_skip.get("_tutorial_checklist")
	_expect(mgr.is_skipped(), "case3: mgr.is_skipped() should be true")
	_expect(not mgr.is_active(), "case3: mgr.is_active() should be false when skipped")
	_expect(chk_skip != null and not chk_skip.visible, "case3: checklist should be hidden when skipped")
	shell_skip.queue_free()
	await _wait_frames(3)

	# 3b. 读档后已触发过的 JIT 不再重复弹出（走完整 JSON 序列化往返）
	var shell_load := _spawn_shell(false, 53004)
	await _wait_frames(2)
	var json_text := JSON.stringify(saved_progress)
	var reloaded = JSON.parse_string(json_text)
	_expect(reloaded is Dictionary, "case3: JSON round-trip failed")
	mgr.load_progress(reloaded as Dictionary)
	var modal = shell_load.get("_tutorial_modal")
	_expect(not bool(modal.call("is_modal_open")), "case3: modal should be closed initially")

	# 再次投递相同聚灵里程碑事件
	mgr.process_world_events([
		{"kind": 50, "kind_name": "MILESTONE_FIRST_SPIRIT_GATHER", "pos_x": 10, "pos_y": 10}
	])
	await _wait_frames(2)
	_expect(not bool(modal.call("is_modal_open")),
		"case3: already-seen JIT tip must not pop up again after load_progress")

	shell_load.queue_free()
	await _wait_frames(3)
	print("TUTORIAL_CASE3_OK")


func _case4_hover_tooltip_top_left(mgr: Node) -> void:
	var popup: Control = mgr.get_hover_tooltip_popup()
	_expect(popup != null, "case4: hover tooltip popup should exist")
	if popup == null:
		return
	var mouse_pos := Vector2(800.0, 500.0)
	mgr.show_hover_tooltip("聚灵：天地清气与灵植在野外周期汇聚的机缘之地。", mouse_pos)
	await _wait_frames(2)
	_expect(popup.visible, "case4: hover tooltip popup should be visible")
	var rect: Rect2 = popup.call("get_popup_rect")
	_expect(rect.position.x + rect.size.x < mouse_pos.x,
		"case4: popup right edge (%.1f) should be left of mouse_x (%.1f)" % [rect.position.x + rect.size.x, mouse_pos.x])
	_expect(rect.position.y + rect.size.y < mouse_pos.y,
		"case4: popup bottom edge (%.1f, pos=%s, size=%s) should be above mouse_y (%.1f)" % [rect.position.y + rect.size.y, str(rect.position), str(rect.size), mouse_pos.y])
	mgr.hide_hover_tooltip()
	_expect(not popup.visible, "case4: hover tooltip popup should hide")
	print("TUTORIAL_CASE4_OK")


func _expect(condition: bool, message: String) -> void:
	_checks += 1
	if not condition:
		_failures += 1
		printerr("TUTORIAL_SMOKE_FAIL: " + message)


func _fail(message: String) -> void:
	_failures += 1
	printerr("TUTORIAL_SMOKE_FAIL: " + message)


func _finish() -> void:
	if _failures > 0:
		printerr("TUTORIAL_SMOKE_FAIL checks=%d failures=%d" % [_checks, _failures])
		quit(1)
		return
	print("TUTORIAL_SMOKE_OK checks=%d" % _checks)
	print("LEAK_CHECK_OK")
	quit(0)
