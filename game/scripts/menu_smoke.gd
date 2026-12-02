extends SceneTree
## P4.1 主菜单 headless 冒烟：5 域 × 4 规模全部走一遍「菜单选参 → RunConfig → DahuangWorld.create」。
##
## 运行：
##   godot/Godot_v4.7.2-stable_win64_console.exe --headless --path game --script res://scripts/menu_smoke.gd
## 成功打印 MENU_SMOKE_OK domains=5 scales=4 并 exit 0；失败打印 MENU_SMOKE_FAIL 并 exit 1。

const RC := preload("res://scripts/run_config.gd")
const MENU_SCENE := "res://scenes/menu.tscn"

const DOMAIN_COUNT := 5
const SCALE_COUNT := 4
const SCALE_POP_MIN: Array = [3, 12, 30, 50]
const SCALE_POP_MAX: Array = [5, 15, 35, 50]
const SCALE_COST: Array = [0, 40, 80, 100]
const SCALE_REFUND: Array = [40, 0, 0, 0]
const DIFFICULTY_COUNT := 3

var _failures := 0
var _checks := 0


func _init() -> void:
	_run()


func _run() -> void:
	await process_frame
	var menu_scene: PackedScene = load(MENU_SCENE)
	if menu_scene == null:
		_fail("cannot load " + MENU_SCENE)
		_finish()
		return
	var menu: Node = menu_scene.instantiate()
	if menu == null:
		_fail("cannot instantiate " + MENU_SCENE)
		_finish()
		return
	root.add_child(menu)
	await process_frame

	if not menu.has_method("apply_selection_for_test") or not menu.has_method("start_game_for_test"):
		_fail("menu_controller missing test hooks")
		_finish()
		return

	var worlds_created := 0
	for domain in DOMAIN_COUNT:
		for scale in SCALE_COUNT:
			# 用 (domain+scale)%3 轮换难度，20 次覆盖 3 档难度。
			var difficulty := (domain + scale) % DIFFICULTY_COUNT
			var seed_value := 100000 + domain * 100 + scale
			menu.apply_selection_for_test(domain, scale, difficulty, seed_value)
			await process_frame

			var ok: bool = menu.start_game_for_test()
			if not ok:
				_fail("start_game_for_test returned false for domain=%d scale=%d" % [domain, scale])
				continue

			_check_run_config(domain, scale, difficulty, seed_value)
			worlds_created += _check_world(domain, scale, difficulty, seed_value)

	_check_random_domain(menu)
	await _check_world_shell(menu)
	await _check_scene_switch(menu)
	_finish(worlds_created)


func _check_scene_switch(menu: Node) -> void:
	menu.apply_selection_for_test(0, 1, 1, 123456)
	menu.call("_on_start_pressed")
	await process_frame
	await process_frame
	var scene: Node = current_scene
	if scene == null:
		_fail("change_scene_to_file did not set current_scene")
		return
	var world = scene.get("_world")
	_expect(world != null, "switched scene has no world instance")
	if world != null:
		_expect(int(world.stats().get("tick", -1)) == 0, "switched world tick should start at 0")
	print("SCENE_SWITCH_OK scene=%s" % scene.name)


func _check_run_config(domain: int, scale: int, difficulty: int, seed_value: int) -> void:
	_expect(RC.domain == domain, "RunConfig.domain=%d expected %d" % [RC.domain, domain])
	_expect(RC.scale == scale, "RunConfig.scale=%d expected %d" % [RC.scale, scale])
	_expect(RC.difficulty == difficulty, "RunConfig.difficulty=%d expected %d" % [RC.difficulty, difficulty])
	_expect(RC.seed_value == seed_value, "RunConfig.seed_value=%d expected %d" % [RC.seed_value, seed_value])
	_expect(
		RC.population >= SCALE_POP_MIN[scale] and RC.population <= SCALE_POP_MAX[scale],
		"RunConfig.population=%d outside scale %d bounds" % [RC.population, scale]
	)
	var granted: int = RC.DEFAULT_FATE_POINTS + SCALE_REFUND[scale]
	var spent: int = SCALE_COST[scale]
	_expect(RC.fate_granted == granted, "fate_granted=%d expected %d" % [RC.fate_granted, granted])
	_expect(RC.fate_spent == spent, "fate_spent=%d expected %d" % [RC.fate_spent, spent])
	_expect(
		RC.fate_remaining == granted - spent,
		"fate_remaining=%d expected %d" % [RC.fate_remaining, granted - spent]
	)
	_expect(RC.fate_remaining >= 0, "fate_remaining negative: %d" % RC.fate_remaining)


func _check_world(domain: int, scale: int, difficulty: int, seed_value: int) -> int:
	if not ClassDB.class_exists("DahuangWorld"):
		_fail("DahuangWorld class not registered (GDExtension not loaded?)")
		return 0
	var world := DahuangWorld.new()
	if world == null:
		_fail("DahuangWorld.new() returned null")
		return 0
	if not world.create(RC.seed_value, RC.domain, RC.scale, RC.difficulty):
		_fail("create failed for domain=%d scale=%d: %s" % [domain, scale, world.last_error()])
		return 0
	var stats: Dictionary = world.stats()
	_expect(int(stats.get("domain", -1)) == domain, "world domain=%d expected %d" % [
		int(stats.get("domain", -1)), domain,
	])
	_expect(int(stats.get("difficulty", -1)) == difficulty, "world difficulty mismatch")
	# 无气运消费项时：核心 fate_points 应等于菜单账本（含火种返还 / 规模扣费）。
	_expect(
		int(stats.get("fate_points", -1)) == RC.fate_remaining,
		"world fate_points=%d expected RunConfig.fate_remaining=%d" % [
			int(stats.get("fate_points", -1)), RC.fate_remaining,
		]
	)
	# 已知契约缺口：桥接 create() 无 population 参数，固定按档位上界生成。
	_expect(
		int(stats.get("player_population", -1)) == SCALE_POP_MAX[scale],
		"world player_population=%d expected scale max %d" % [
			int(stats.get("player_population", -1)), SCALE_POP_MAX[scale],
		]
	)
	_expect(int(stats.get("tick", -1)) == 0, "world tick should start at 0")
	_expect(int(world.step(1)) == 1, "step(1) returned != 1")
	_expect(int(world.stats().get("tick", -1)) == 1, "tick != 1 after step(1)")
	_expect(world.state_hash() != 0, "state_hash == 0")
	_expect(world.events() is Array, "events() is not Array")
	world = null
	return 1


func _check_random_domain(menu: Node) -> void:
	menu.apply_selection_for_test(-1, 1, 2, 424242)
	if not menu.start_game_for_test():
		_fail("start_game_for_test returned false for random domain")
		return
	_expect(RC.domain == -1, "RunConfig.domain=%d expected -1 (random)" % RC.domain)
	var granted: int = RC.DEFAULT_FATE_POINTS + RC.RANDOM_DOMAIN_BONUS
	_expect(RC.fate_granted == granted, "random domain fate_granted=%d expected %d" % [
		RC.fate_granted, granted,
	])
	_expect(RC.fate_remaining == granted - SCALE_COST[1], "random domain fate_remaining mismatch")
	if not ClassDB.class_exists("DahuangWorld"):
		return
	var world := DahuangWorld.new()
	if not world.create(RC.seed_value, RC.domain, RC.scale, RC.difficulty):
		_fail("create failed for random domain: %s" % world.last_error())
		return
	var resolved := int(world.stats().get("domain", -1))
	_expect(resolved >= 0 and resolved < DOMAIN_COUNT, "random domain resolved to %d" % resolved)
	# 随机域 +25 气运必须真的进核心（RunConfig 与 stats 同口径）。
	_expect(
		int(world.stats().get("fate_points", -1)) == RC.fate_remaining,
		"random domain world fate_points=%d expected %d" % [
			int(world.stats().get("fate_points", -1)), RC.fate_remaining,
		]
	)
	world = null


func _check_world_shell(menu: Node) -> void:
	menu.apply_selection_for_test(2, 1, 1, 777001)
	if not menu.start_game_for_test():
		_fail("start_game_for_test returned false before world shell check")
		return
	var shell_scene: PackedScene = load("res://scenes/world_shell.tscn")
	if shell_scene == null:
		_fail("cannot load res://scenes/world_shell.tscn")
		return
	var shell: Node = shell_scene.instantiate()
	if shell == null:
		_fail("cannot instantiate res://scenes/world_shell.tscn")
		return
	root.add_child(shell)
	await process_frame

	var world = shell.get("_world")
	if world == null:
		_fail("world_shell._world is null after _ready")
		return
	_expect(int(world.stats().get("tick", -1)) == 0, "world_shell world tick should start at 0")
	var date_label: Label = shell.get_node("HudOverlay/TopBar/TopHBox/DateLabel")
	var pop_label: Label = shell.get_node("HudOverlay/TopBar/TopHBox/PopLabel")
	var res_label: Label = shell.get_node("HudOverlay/TopBar/TopHBox/ResourceLabel")
	var fate_label: Label = shell.get_node("HudOverlay/TopBar/TopHBox/FateLabel")
	var faith_label: Label = shell.get_node("HudOverlay/TopBar/TopHBox/FaithLabel")
	var stats_panel: Control = shell.get_node("HudOverlay/StatsPanel")
	var hash_label: Label = shell.get_node("HudOverlay/StatsPanel/StatsVBox/HashLabel")
	var map_info: Label = shell.get_node("HudOverlay/StatsPanel/StatsVBox/MapInfoLabel")
	var event_log: Label = shell.get_node("HudOverlay/EventPanel/EventVBox/EventLogLabel")
	var inspector_card: Control = shell.get_node("HudOverlay/InspectorCard")
	_expect(not stats_panel.visible, "debug stats_panel should be hidden by default")
	_expect(not inspector_card.visible, "inspector_card should be hidden by default")
	_expect(date_label.text.contains("第 1 天"), "top bar date=%s expected 第 1 天" % date_label.text)
	_expect(pop_label.text.begins_with("👥 "), "top bar population missing")
	_expect(res_label.text.begins_with("🌾 "), "top bar resources missing")
	_expect(fate_label.text.begins_with("☯ "), "top bar fate missing")
	_expect(faith_label.text.begins_with("✨ "), "top bar faith missing")
	_expect(hash_label.text.begins_with("hash "), "debug hash missing")
	_expect(map_info.text.contains("×") and map_info.text.contains("异兽"), "map info incomplete")

	shell.call("_show_inspector", 0.0, 0.0)
	_expect(inspector_card.visible, "inspector_card should appear after query")

	shell.call("_on_step_30")
	_expect(int(world.stats().get("tick", -1)) == 30, "world tick after step 30 != 30")
	_expect(date_label.text.contains("第 31 天"), "top bar date=%s expected 第 31 天" % date_label.text)
	_expect(event_log.text.length() > 0, "event log is empty")

	shell.queue_free()
	await process_frame
	print("WORLD_SHELL_SMOKE_OK day=31")


func _expect(condition: bool, message: String) -> void:
	_checks += 1
	if condition:
		return
	_fail(message)


func _fail(message: String) -> void:
	_failures += 1
	printerr("MENU_SMOKE_FAIL: " + message)


func _finish(worlds_created: int = 0) -> void:
	if _failures > 0:
		printerr("MENU_SMOKE_FAIL checks=%d failures=%d" % [_checks, _failures])
		quit(1)
		return
	print("MENU_SMOKE_OK domains=5 scales=4")
	print("  checks=%d worlds=%d difficulties=3" % [_checks, worlds_created])
	quit(0)
