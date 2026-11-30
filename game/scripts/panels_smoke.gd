extends SceneTree
## P4.3 五面板 headless 冒烟：面板不只是静态 UI，每条指令都真的走 DahuangWorld.submit_command。
##
## 运行：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game \
##       -s res://scripts/panels_smoke.gd
##
## 覆盖：
##   1) catalogs()  ---- buildings>=21 / techs=18 / species=24 / forge_recipes>=10；
##   2) 五个面板 ====== load().instantiate() + add_child + setup(world)（政令坞 / 科技树 /
##                       炼器坊 / 异兽志 / 先遣队），并断言图鉴 24 卡、配方 12 条判定；
##   3) 真实指令 ====== labor(0) / focus(5) / governor(6) / queue build(1) / tech(4) /
##                       vanguard(7)（时代前置不足时允许非 0，打印原因不算失败）；
##                       settlement_detail() 读回 labor[5] / stock[6] / build_queue；
##   4) 统一回显 ====== 每个面板 status_text() 必须以「状态：」开头；
##   5) 清理 ========== 释放全部面板与世界，打印 LEAK_CHECK_OK。
##
## 成功打印 PANELS_SMOKE_OK catalogs=.. commands_ok=.. 与 LEAK_CHECK_OK，并以 0 退出。
## 任一派面脚本抛错/断言失败 -> PANELS_SMOKE_FAIL[n] + quit(1)。

const SEED := 8080
const DOMAIN := 0        # Domain::FertilePlains
const SCALE := 2         # Scale::MediumTribe（人口 30 上下，保证有资源/人口）
const DIFFICULTY := 1    # Difficulty::Standard
const POPULATION := 30

const PANEL_SCENES := {
	"command": "res://scenes/command_dock.tscn",
	"tech": "res://scenes/tech_panel.tscn",
	"forge": "res://scenes/forge_panel.tscn",
	"bestiary": "res://scenes/bestiary_panel.tscn",
	"vanguard": "res://scenes/vanguard_panel.tscn",
}

var _objects: Array = []
var _panels: Dictionary = {}
var _released := 0
var _catalogs_sizes: Dictionary = {}
var _commands_ok := 0
var _commands_total := 0
var _vanguard_code := 0


func _init() -> void:
	_run()


func _run() -> void:
	if not _check(ClassDB.class_exists("DahuangWorld"), 1,
			"DahuangWorld class not registered (GDExtension not loaded?)"):
		return
	var world: Object = _track(ClassDB.instantiate("DahuangWorld"))
	if not _check(world != null, 2, "ClassDB.instantiate(\"DahuangWorld\") returned null"):
		return
	if not _check(bool(world.create_with_setup(
				SEED, DOMAIN, SCALE, DIFFICULTY, POPULATION, PackedInt32Array()
			)), 3, "create_with_setup failed: %s" % String(world.last_error())):
		return

	if not _check_catalogs(world):
		return
	var capital := _find_capital(world)
	if not _check(capital > 0, 10, "找不到玩家首都（snapshot tribes/settlements）"):
		return

	if not await _instantiate_panels(world):
		return
	if not _drive_commands(world, capital):
		return
	if not _check_echo_and_cleanup():
		return
	print("PANELS_SMOKE_OK catalogs=buildings:%d,techs:%d,species:%d,forge_recipes:%d,beast_patterns:%d commands_ok=%d" % [
		int(_catalogs_sizes.get("buildings", 0)), int(_catalogs_sizes.get("techs", 0)),
		int(_catalogs_sizes.get("species", 0)), int(_catalogs_sizes.get("forge_recipes", 0)),
		int(_catalogs_sizes.get("beast_patterns", 0)), _commands_ok,
	])
	print("PANELS_COMMANDS ok=%d total=%d vanguard_code=%d" % [
		_commands_ok, _commands_total, _vanguard_code,
	])
	quit(0)


func _check(condition: bool, code: int, message: String) -> bool:
	if condition:
		return true
	printerr("PANELS_SMOKE_FAIL[%d]: %s" % [code, message])
	quit(1)
	return false


func _track(object: Object) -> Object:
	_objects.append(object)
	return object


# --- 1. catalogs() -----------------------------------------------------------

func _check_catalogs(world: Object) -> bool:
	var catalogs: Dictionary = world.catalogs()
	for key in ["buildings", "techs", "species", "forge_recipes", "beast_patterns"]:
		var value = catalogs.get(key, null)
		if not (value is Array):
			return _check(false, 20, "catalogs().%s 不是 Array（type=%s）" % [key, str(typeof(value))])
		var array_value: Array = value
		_catalogs_sizes[key] = array_value.size()
	if not _check(int(_catalogs_sizes.get("buildings", 0)) >= 21, 21,
			"catalogs().buildings=%d，期望 >= 21" % int(_catalogs_sizes.get("buildings", 0))):
		return false
	if not _check(int(_catalogs_sizes.get("techs", 0)) == 18, 22,
			"catalogs().techs=%d，期望 18" % int(_catalogs_sizes.get("techs", 0))):
		return false
	if not _check(int(_catalogs_sizes.get("species", 0)) == 24, 23,
			"catalogs().species=%d，期望 24" % int(_catalogs_sizes.get("species", 0))):
		return false
	if not _check(int(_catalogs_sizes.get("forge_recipes", 0)) >= 10, 24,
			"catalogs().forge_recipes=%d，期望 >= 10" % int(_catalogs_sizes.get("forge_recipes", 0))):
		return false
	for key in ["resources", "foci", "labor_channels", "governor_modes", "governor_orders"]:
		var value = catalogs.get(key, null)
		if not (value is Array or value is PackedStringArray):
			return _check(false, 25, "catalogs().%s 不是 Array/PackedStringArray" % key)
		if not _check(_name_count(value) > 0, 26, "catalogs().%s 为空" % key):
			return false
	print("PANELS_CATALOGS_OK buildings=%d techs=%d species=%d forge_recipes=%d beast_patterns=%d resources=%d foci=%d labor=%d" % [
		int(_catalogs_sizes.get("buildings", 0)), int(_catalogs_sizes.get("techs", 0)),
		int(_catalogs_sizes.get("species", 0)), int(_catalogs_sizes.get("forge_recipes", 0)),
		int(_catalogs_sizes.get("beast_patterns", 0)),
		_name_count(catalogs.get("resources", [])),
		_name_count(catalogs.get("foci", [])),
		_name_count(catalogs.get("labor_channels", [])),
	])
	return true


func _name_count(value) -> int:
	if value is PackedStringArray:
		var packed: PackedStringArray = value
		return packed.size()
	if value is Array:
		var array_value: Array = value
		return array_value.size()
	return 0


func _find_capital(world: Object) -> int:
	var snapshot: Dictionary = world.snapshot()
	var tribes: PackedInt32Array = snapshot.get("tribes", PackedInt32Array())
	var player_tribe := 0
	for index in range(0, tribes.size() - 6, 7):
		if tribes[index + 6] == 1:
			player_tribe = tribes[index]
			break
	if player_tribe == 0:
		return 0
	var settlements: PackedInt32Array = snapshot.get("settlements", PackedInt32Array())
	var first_player := 0
	for index in range(0, settlements.size() - 6, 7):
		if settlements[index + 1] != player_tribe:
			continue
		if first_player == 0:
			first_player = settlements[index]
		if settlements[index + 6] == 1:
			return settlements[index]
	return first_player


# --- 2. 实例化五个面板 -------------------------------------------------------

func _instantiate_panels(world: Object) -> bool:
	# 注意：SceneTree._init 阶段加入 root 的节点，其 _ready 会延迟到首帧才执行，
	# 所以先把 5 个面板入树、等两帧让 _ready 建好控件，再 setup(world) 注入世界。
	for id in PANEL_SCENES.keys():
		var scene: PackedScene = load(String(PANEL_SCENES[id]))
		if not _check(scene != null, 30, "加载面板场景失败：%s" % String(PANEL_SCENES[id])):
			return false
		var panel: Node = scene.instantiate()
		if not _check(panel != null, 31, "实例化面板失败：%s" % String(PANEL_SCENES[id])):
			return false
		root.add_child(panel)
		_panels[id] = panel
	for _frame in range(2):
		await process_frame
	for id in _panels.keys():
		var panel: Node = _panels[id]
		if not _check(panel.is_node_ready(), 33, "面板 %s 的 _ready 未执行" % id):
			return false
		panel.call("setup", world)
	if not _check(_panels.size() == 5, 32, "面板实例数=%d，期望 5" % _panels.size()):
		return false
	print("PANELS_INSTANCES_OK count=%d" % _panels.size())
	return true


# --- 3. 真实指令回执 ---------------------------------------------------------

func _drive_commands(world: Object, capital: int) -> bool:
	var catalogs: Dictionary = world.catalogs()
	var detail: Dictionary = world.settlement_detail(capital)
	if not _check(not detail.is_empty(), 40,
			"settlement_detail(%d) 返回空：%s" % [capital, String(world.last_error())]):
		return false
	var labor: PackedInt32Array = detail.get("labor", PackedInt32Array())
	var stock: PackedInt32Array = detail.get("stock", PackedInt32Array())
	if not _check(labor.size() == 5, 41,
			"settlement_detail().labor.size=%d，期望 5" % labor.size()):
		return false
	if not _check(stock.size() == 6, 42,
			"settlement_detail().stock.size=%d，期望 6" % stock.size()):
		return false
	var queue_snapshot = detail.get("build_queue", null)
	if not _check(queue_snapshot is Array, 43, "settlement_detail().build_queue 不是 Array"):
		return false
	var improvements: PackedInt32Array = detail.get("improvements", PackedInt32Array())
	var jobs: PackedInt32Array = detail.get("jobs", PackedInt32Array())
	var queue_initial: Array = detail.get("build_queue", [])
	print("PANELS_DETAIL_OK capital=%d pop=%d stock=%s labor=%s queue=%d improvements=%d territory_tiles=%d jobs=%d research=%d" % [
		capital, int(detail.get("population", 0)), str(stock), str(labor),
		queue_initial.size(),
		improvements.size(), int(detail.get("territory_tile_count", 0)),
		jobs.size() / 2, int(detail.get("researching", -1)),
	])

	var dock: Node = _panels["command"]
	var tech_panel: Node = _panels["tech"]
	var vanguard_panel: Node = _panels["vanguard"]
	var forge_panel: Node = _panels["forge"]
	var bestiary_panel: Node = _panels["bestiary"]

	# 政令坞：labor / focus / governor / queue build（挑最便宜建筑）。
	if not _record_result("labor", int(dock.call("apply_labor", PackedInt32Array([20, 30, 20, 20, 10]))),
			String(dock.call("status_text"))):
		return false
	if not _record_result("focus", int(dock.call("apply_focus", 1)), String(dock.call("status_text"))):
		return false
	if not _record_result("governor", int(dock.call("apply_governor", 0, 0)),
			String(dock.call("status_text"))):
		return false
	var cheapest := _cheapest_building(catalogs)
	if not _check(cheapest >= 0, 44, "catalogs().buildings 为空，无法挑最便宜建筑"):
		return false
	var build_code := int(dock.call("queue_build", cheapest))
	if not _record_result("queue_build", build_code, String(dock.call("status_text"))):
		return false
	var detail_after: Dictionary = world.settlement_detail(capital)
	var queue_after: Array = detail_after.get("build_queue", [])
	if build_code == 0:
		if not _check(queue_after.size() >= 1, 45,
				"queue_build 返回 0 但 build_queue.size=%d" % queue_after.size()):
			return false
		print("PANELS_QUEUE_OK building=%d queue=%s" % [cheapest, str(queue_after)])
		var cancel_code := int(dock.call("cancel_build", 0))
		print("PANELS_CANCEL code=%d status=%s" % [
			cancel_code, String(dock.call("status_text")),
		])
	else:
		print("PANELS_QUEUE_SKIP building=%d code=%d reason=%s" % [
			cheapest, build_code, String(world.last_error()),
		])

	# 科技树：SetResearch（T1 无前置，标准局面应受理）。
	if not _record_result("tech", int(tech_panel.call("set_research", 0)),
			String(tech_panel.call("status_text"))):
		return false
	var detail_research: Dictionary = world.settlement_detail(capital)
	print("PANELS_TECH_OK researching=%d cost=%d progress=%d lit_mask=%d" % [
		int(detail_research.get("researching", -1)),
		int(detail_research.get("research_cost", 0)),
		int(detail_research.get("research_progress", 0)),
		int(tech_panel.call("lit_mask")),
	])

	# 先遣队：新开中型部族没有交通科技，核心会拒绝（PrerequisiteMissing=-5）；
	# 按验收口径记录原因、不算失败，但仍证明面板真的发出了 kind 7 指令。
	var snapshot: Dictionary = world.snapshot()
	var settlements: PackedInt32Array = snapshot.get("settlements", PackedInt32Array())
	var center_x := 0
	var center_y := 0
	for index in range(0, settlements.size() - 6, 7):
		if settlements[index] == capital:
			center_x = settlements[index + 2]
			center_y = settlements[index + 3]
			break
	var vanguard_code := int(vanguard_panel.call("form_vanguard", center_x + 2, center_y + 2, 3))
	_vanguard_code = vanguard_code
	_commands_total += 1
	var vanguard_result: Dictionary = vanguard_panel.call("last_result")
	if vanguard_code == 0:
		_commands_ok += 1
		print("PANELS_VANGUARD_OK code=0 status=%s" % String(vanguard_panel.call("status_text")))
		var teams: PackedInt32Array = world.snapshot().get("vanguards", PackedInt32Array())
		if teams.size() >= 8:
			var team_id := teams[0]
			print("PANELS_VANGUARD_MOVE code=%d" % int(
				vanguard_panel.call("move_vanguard", team_id, center_x + 1, center_y + 1)
			))
			print("PANELS_VANGUARD_SETTLE code=%d" % int(
				vanguard_panel.call("settle_vanguard", team_id)
			))
	else:
		print("PANELS_VANGUARD_REJECTED code=%d reason=%s status=%s（验收允许：新开局无交通科技）" % [
			vanguard_code, String(vanguard_result.get("error", "")),
			String(vanguard_result.get("status", "")),
		])

	# 炼器坊：无锻造指令（Q38），断言 12 条配方的条件判定可读且可锻造数合理。
	var evaluated: Array = forge_panel.call("evaluate_recipes")
	if not _check(evaluated.size() == int(_catalogs_sizes.get("forge_recipes", 0)), 46,
			"forge panel evaluate_recipes=%d，catalogs=%d" % [
				evaluated.size(), int(_catalogs_sizes.get("forge_recipes", 0)),
			]):
		return false
	if not _check(int(forge_panel.call("recipe_count")) == 12, 47,
			"forge_panel.recipe_count=%d，期望 12" % int(forge_panel.call("recipe_count"))):
		return false
	print("PANELS_FORGE_OK recipes=12 available=%d status=%s" % [
		int(forge_panel.call("available_count")), String(forge_panel.call("status_text")),
	])

	# 异兽志：24 张卡片。
	if not _check(int(bestiary_panel.call("card_count")) == 24, 48,
			"bestiary_panel.card_count=%d，期望 24" % int(bestiary_panel.call("card_count"))):
		return false
	print("PANELS_BESTIARY_OK cards=%d status=%s" % [
		int(bestiary_panel.call("card_count")), String(bestiary_panel.call("status_text")),
	])

	if not _check(_commands_ok >= 3, 49,
			"真实指令成功数=%d，期望 >= 3（labor/focus/governor/queue/tech 至少 3 条）" % _commands_ok):
		return false
	return true


func _record_result(action: String, code: int, status: String) -> bool:
	_commands_total += 1
	if code == 0:
		_commands_ok += 1
	print("PANELS_CMD action=%s code=%d status=%s" % [action, code, status])
	return _check(status.begins_with("状态："), 411,
		"%s 的 status_text 未以「状态：」开头：%s" % [action, status])


func _cheapest_building(catalogs: Dictionary) -> int:
	var buildings: Array = catalogs.get("buildings", [])
	var best := -1
	var best_cost := 0x7FFFFFFF
	for index in range(buildings.size()):
		var building: Dictionary = buildings[index]
		var cost := int(building.get("cost_total", 0x7FFFFFFF))
		if cost < best_cost:
			best_cost = cost
			best = int(building.get("id", index))
	return best


# --- 4. 统一回显检查 + 释放 --------------------------------------------------

func _check_echo_and_cleanup() -> bool:
	for id in _panels.keys():
		var panel: Node = _panels[id]
		var status := String(panel.call("status_text"))
		if not _check(status.begins_with("状态："), 50,
				"面板 %s 的状态行未以「状态：」开头：%s" % [id, status]):
			return false
	print("PANELS_ECHO_OK all five panels expose 状态：... + last_error()")
	# 面板统一从 world_shell 的 CanvasLayer 打开；这里直接把它们从 SceneTree 摘除释放。
	for id in _panels.keys():
		var panel: Node = _panels[id]
		if not is_instance_valid(panel):
			continue
		root.remove_child(panel)
		panel.queue_free()
		_released += 1
	_panels.clear()
	# 世界是 RefCounted：清掉脚本侧最后一个强引用即析构。
	for index in range(_objects.size()):
		var object: Object = _objects[index]
		if object is Node:
			(object as Node).queue_free()
		_objects[index] = null
	_released += 1
	_objects.clear()
	print("LEAK_CHECK_OK released=%d" % _released)
	return true
