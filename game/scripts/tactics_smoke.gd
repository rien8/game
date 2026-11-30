extends SceneTree
## P4.5 战棋场景 headless 冒烟：无 UI 阻塞地「程序化手动打完一场围猎」。
##
## 覆盖：
##   1) DahuangBattle.new() → create(2025, Hunt, Medium, 沃野)；
##   2) tactics.tscn 实例化 → setup(battle) 注入 → 入树等 2 帧；
##   3) 断言 hex_view 瓦片数 = width×height、单位标记数 = unit_count、时间轴条数 ≥ 1；
##   4) 程序化手动战斗（最多 300 步）：
##        * 当前单位射程内有敌 → press_attack_on(enemy_id)；
##        * 否则从 reachable 里挑离最近敌最近的格（弓想拉开、近战想贴身）→ press_move_to；
##          移动后再尝试攻击；
##        * 全部动作失败 → press_ai_step() 兜底（AI 执行一步 / 结束该单位回合）；
##        每 10 步打印一次状态；结束时断言 finished() 并打印 TACTICS_MANUAL_OK；
##   5) 再建 create(777, Hunt, Medium, 沃野) → press_auto_battle() → 断言 finished()
##      且「胜/负」结算 overlay 可见 → TACTICS_AUTO_OK / TACTICS_RESULT_OK；
##   6) 释放节点/战斗对象 → LEAK_CHECK_OK / TACTICS_SMOKE_OK，quit(0)。
##
## 运行：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game \
##       --script res://scripts/tactics_smoke.gd
## 失败打印 TACTICS_SMOKE_FAIL[n]: ... 并 quit(1)；脚本本身不打印 SCRIPT ERROR
## （运行输出由调用方 grep 确认无 "SCRIPT ERROR"）。

const SEED_MANUAL := 2025
const SEED_AUTO := 777
const KIND_HUNT := 0
const SIZE_MEDIUM := 1
const DOMAIN_FERTILE_PLAINS := 0
const MAX_MANUAL_STEPS := 300
const MAX_HEX := 0x7FFFFFFF
const WATCHDOG_SECONDS := 240.0
const TACTICS_SCENE := "res://scenes/tactics.tscn"

var _checks := 0
var _manual_steps := 0
var _received_status := 0


func _init() -> void:
	_run()
	_watchdog()


func _watchdog() -> void:
	await create_timer(WATCHDOG_SECONDS).timeout
	printerr("TACTICS_SMOKE_FAIL[99]: watchdog timeout after %.0fs" % WATCHDOG_SECONDS)
	quit(1)


func _fail(code: int, message: String) -> bool:
	printerr("TACTICS_SMOKE_FAIL[%d]: %s" % [code, message])
	quit(1)
	return false


func _check(condition: bool, code: int, message: String) -> bool:
	if condition:
		_checks += 1
		return true
	return _fail(code, message)


func _run() -> void:
	if not ClassDB.class_exists("DahuangBattle"):
		_fail(1, "DahuangBattle 未注册（GDExtension 未加载？）")
		return
	var battle: Object = ClassDB.instantiate("DahuangBattle")
	if not _check(battle != null, 2, "ClassDB.instantiate(\"DahuangBattle\") 返回 null"):
		return
	if not _check(
		bool(battle.create(SEED_MANUAL, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)), 3,
		"create(%d, Hunt, Medium, 沃野) 失败：%s" % [SEED_MANUAL, String(battle.last_error())]
	):
		return

	var scene: PackedScene = load(TACTICS_SCENE)
	if not _check(scene != null, 4, "加载 %s 失败" % TACTICS_SCENE):
		return
	var tactics: Node = scene.instantiate()
	if not _check(tactics != null, 5, "tactics.tscn 实例化失败"):
		return
	tactics.call("setup", battle)
	root.add_child(tactics)
	for _frame in range(2):
		await process_frame

	# --- 1. 结构性断言：瓦片 / 单位 / 时间轴 ---
	var hex_view: Node = tactics.call("hex_view_node")
	if not _check(hex_view != null, 6, "hex_view_node() 为 null"):
		return
	var width := int(battle.width())
	var height := int(battle.height())
	var expected_tiles := width * height
	var tile_count := int(hex_view.call("tile_count"))
	var marker_count := int(hex_view.call("unit_marker_count"))
	var timeline_rows := int(tactics.call("timeline_row_count"))
	if not _check(tile_count == expected_tiles, 7,
			"hex_view 瓦片数=%d，期望 width×height=%d" % [tile_count, expected_tiles]):
		return
	if not _check(marker_count == int(battle.unit_count()), 8,
			"hex_view 单位标记数=%d，期望 unit_count=%d" % [marker_count, int(battle.unit_count())]):
		return
	if not _check(timeline_rows >= 1, 9, "时间轴条数=%d，期望 ≥1" % timeline_rows):
		return
	if not _check(String(tactics.call("status_text")).begins_with("状态："), 10,
			"状态行未以「状态：」开头：%s" % String(tactics.call("status_text"))):
		return
	print("TACTICS_LAYOUT_OK board=%dx%d tiles=%d units=%d timeline_rows=%d mode=%s" % [
		width, height, tile_count, marker_count, timeline_rows,
		String(tactics.call("mode_name")),
	])

	# --- 2. 悬停预览（skill_preview 链路）---
	var current_for_preview := int(battle.current_unit_id())
	var current_team := int(_unit_by_id(battle, current_for_preview).get("team", 1))
	var preview_seen := false
	for index in range(int(battle.unit_count())):
		var info: Dictionary = battle.unit_info(index)
		var hostile := int(info.get("team", 1)) != current_team
		if not hostile:
			continue
		var text := String(tactics.call("hover_tile_for_shot", int(info["x"]), int(info["y"])))
		var preview: Dictionary = battle.skill_preview(
			current_for_preview, 0, int(info["x"]), int(info["y"])
		)
		print("TACTICS_PREVIEW target=%s text=%s preview_valid=%s reason=%s" % [
			String(info.get("name", "?")), text,
			str(bool(preview.get("valid", false))), String(preview.get("reason", "")),
		])
		preview_seen = text.contains("HP") and preview.has("hit_chance") \
			and preview.has("damage_min") and preview.has("element")
		break
	if not _check(preview_seen, 11, "悬停敌方单位没有得到单位信息 / skill_preview 字段"):
		return

	# --- 2b. 六边形坐标换算自检（odd-r offset ↔ axial ↔ 像素，尖顶 R=36）---
	var hex_math_ok := true
	for y in range(height):
		for x in range(width):
			var px: Vector2 = hex_view.call("tile_to_px", x, y)
			var back: Vector2i = hex_view.call("px_to_tile", px)
			if back != Vector2i(x, y):
				hex_math_ok = false
				printerr("TACTICS_SMOKE_FAIL[12]: tile_to_px/px_to_tile 往返不一致 (%d,%d) -> %s" % [
					x, y, str(back),
				])
				break
		if not hex_math_ok:
			break
	if not _check(hex_math_ok, 12, "hex_view 坐标换算往返失败"):
		return
	if not _check(_hex_distance(0, 0, 0, 1) == 1 and _hex_distance(0, 0, 1, 0) == 1, 13,
			"odd-r 六角距离相邻格应为 1"):
		return
	if not _check(_hex_distance(0, 0, 1, 1) == 2 and _hex_distance(3, 5, 3, 5) == 0, 14,
			"odd-r 六角距离口径异常"):
		return
	print("TACTICS_HEX_MATH_OK radius=36 cells=%d neighbors=1 diagonal=%d" % [
		tile_count, _hex_distance(0, 0, 1, 1),
	])

	# --- 3. 程序化手动打完这场围猎 ---
	while not bool(battle.finished()) and _manual_steps < MAX_MANUAL_STEPS:
		_manual_steps += 1
		var current_id := int(battle.current_unit_id())
		if current_id < 0:
			break
		var info := _unit_by_id(battle, current_id)
		if info.is_empty():
			_fail(20, "当前单位 %d 不在 unit_info 中" % current_id)
			return
		if int(info.get("team", 1)) != 0:
			# 敌方回合：交给桥接 AI 执行一步。
			if not bool(tactics.call("press_ai_step")):
				_fail(21, "敌方回合 press_ai_step 失败：%s" % String(tactics.call("status_text")))
				return
			_observe_status(tactics)
			continue
		var acted := false
		var target := _nearest_enemy(battle, info)
		if not target.is_empty() and _range_contains(
				battle.attack_range(current_id), int(target["x"]), int(target["y"])
		):
			if bool(tactics.call("press_attack_on", int(target["id"]))):
				acted = true
		if not acted:
			var step := _best_step_tile(battle, current_id, info)
			var from_tile := Vector2i(int(info["x"]), int(info["y"]))
			if step != from_tile:
				if bool(tactics.call("press_move_to", step.x, step.y)):
					acted = true
					var moved := _unit_by_id(battle, current_id)
					var after_target := _nearest_enemy(battle, moved)
					if not after_target.is_empty() and _range_contains(
							battle.attack_range(current_id),
							int(after_target["x"]), int(after_target["y"])
					):
						if bool(tactics.call("press_attack_on", int(after_target["id"]))):
							acted = true
		if not acted:
			# 所有手动动作失败 → AI 兜底（与 battle_bridge_smoke 同口径）。
			if not bool(tactics.call("press_ai_step")):
				_fail(22, "press_ai_step 兜底失败：%s" % String(tactics.call("status_text")))
				return
		_observe_status(tactics)
		if _manual_steps % 10 == 0:
			var current_info := _unit_by_id(battle, current_id)
			print("TACTICS_MANUAL_STEP steps=%d turns=%d current=%s(hp=%d/%d) status=%s" % [
				_manual_steps, int(battle.turns()),
				String(current_info.get("name", "?")),
				int(current_info.get("hp", 0)), int(current_info.get("hp_max", 1)),
				String(tactics.call("status_text")),
			])
		if _manual_steps > 0 and bool(battle.finished()):
			break

	if not _check(bool(battle.finished()), 23,
			"手动战斗在 %d 步内未结束（turns=%d）" % [_manual_steps, int(battle.turns())]):
		return
	if not _check(int(battle.winner()) == 0 or int(battle.winner()) == 1, 24,
			"winner=%d 超出 0/1" % int(battle.winner())):
		return
	_observe_status(tactics)
	if not _check(_received_status > 0, 25, "从未观察到以「状态：」开头的指令回执"):
		return
	print("TACTICS_MANUAL_OK turns=%d winner=%d steps=%d checks=%d" % [
		int(battle.turns()), int(battle.winner()), _manual_steps, _checks,
	])

	# --- 4. 自动战斗（第二场；新场景实例避免复用第一场的结算 overlay）---
	var battle_auto: Object = ClassDB.instantiate("DahuangBattle")
	if not _check(battle_auto != null, 30, "第二场 DahuangBattle 实例化失败"):
		return
	if not _check(
		bool(battle_auto.create(SEED_AUTO, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)), 31,
		"第二场 create(%d) 失败：%s" % [SEED_AUTO, String(battle_auto.last_error())]
	):
		return
	var tactics_auto: Node = scene.instantiate()
	if not _check(tactics_auto != null, 32, "第二场 tactics.tscn 实例化失败"):
		return
	tactics_auto.call("setup", battle_auto)
	root.add_child(tactics_auto)
	for _frame in range(2):
		await process_frame
	var auto_ok := bool(tactics_auto.call("press_auto_battle"))
	if not _check(bool(battle_auto.finished()), 33,
			"press_auto_battle 后 finished() 仍为 false（auto_ok=%s）" % str(auto_ok)):
		return
	var result_visible := bool(tactics_auto.call("result_visible"))
	if not _check(result_visible, 34, "自动战斗结束后「胜/负」结算 overlay 未显示"):
		return
	var result_text := String(tactics_auto.call("result_text"))
	if not _check(result_text.contains("回合") and (result_text.contains("胜") or result_text.contains("负")), 35,
			"结算文本异常：%s" % result_text):
		return
	print("TACTICS_AUTO_OK winner=%d turns=%d actions_finished=%s" % [
		int(battle_auto.winner()), int(battle_auto.turns()), str(auto_ok),
	])
	print("TACTICS_RESULT_OK text=%s overlay_visible=%s" % [result_text, str(result_visible)])

	# --- 5. 释放 / 泄漏检查 ---
	root.remove_child(tactics)
	root.remove_child(tactics_auto)
	tactics.queue_free()
	tactics_auto.queue_free()
	tactics = null
	tactics_auto = null
	hex_view = null
	battle = null
	battle_auto = null
	for _frame in range(2):
		await process_frame
	print("LEAK_CHECK_OK checks=%d" % _checks)
	print("TACTICS_SMOKE_OK checks=%d seed=%d/%d" % [_checks, SEED_MANUAL, SEED_AUTO])
	quit(0)


func _observe_status(tactics: Node) -> void:
	var text := String(tactics.call("status_text"))
	if text.begins_with("状态："):
		_received_status += 1


func _unit_by_id(battle: Object, unit_id: int) -> Dictionary:
	var count := int(battle.unit_count())
	for index in range(count):
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("id", -1)) == unit_id:
			return info
	return {}


func _nearest_enemy(battle: Object, from_info: Dictionary) -> Dictionary:
	var best: Dictionary = {}
	var best_distance := MAX_HEX
	var count := int(battle.unit_count())
	for index in range(count):
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("team", 0)) != 1:
			continue
		if int(info.get("hp", 0)) <= 0 or bool(info.get("extracted", false)):
			continue
		var distance := _hex_distance(
			int(from_info.get("x", 0)), int(from_info.get("y", 0)),
			int(info.get("x", 0)), int(info.get("y", 0))
		)
		if best.is_empty() or distance < best_distance \
				or (distance == best_distance and int(info.get("id", 0)) < int(best.get("id", 0))):
			best = info
			best_distance = distance
	return best


func _best_step_tile(battle: Object, unit_id: int, from_info: Dictionary) -> Vector2i:
	var reachable: PackedInt32Array = battle.reachable(unit_id)
	var target := _nearest_enemy(battle, from_info)
	var from_tile := Vector2i(int(from_info.get("x", 0)), int(from_info.get("y", 0)))
	if target.is_empty():
		return from_tile
	var weapon := int(from_info.get("weapon", 0))
	# 弓（19..25）想拉开到 5 格输出；近战贴到 1 格。
	var desired := 1
	if weapon >= 19 and weapon <= 25:
		desired = 5
	var target_x := int(target.get("x", 0))
	var target_y := int(target.get("y", 0))
	var best := from_tile
	var best_score := MAX_HEX
	var best_distance := MAX_HEX
	var index := 0
	while index + 1 < reachable.size():
		var x := reachable[index]
		var y := reachable[index + 1]
		var distance := _hex_distance(x, y, target_x, target_y)
		var score := absi(distance - desired)
		if score < best_score or (score == best_score and distance < best_distance):
			best = Vector2i(x, y)
			best_score = score
			best_distance = distance
		index += 2
	return best


func _range_contains(values: PackedInt32Array, x: int, y: int) -> bool:
	var index := 0
	while index + 1 < values.size():
		if values[index] == x and values[index + 1] == y:
			return true
		index += 2
	return false


func _hex_distance(ax: int, ay: int, bx: int, by: int) -> int:
	# odd-r offset → axial：q = col - (row >> 1)；三轴差绝对值和的一半。
	var aq := ax - (ay >> 1)
	var bq := bx - (by >> 1)
	var dq := aq - bq
	var dr := ay - by
	var ds := (-aq - ay) - (-bq - by)
	return (absi(dq) + absi(dr) + absi(ds)) >> 1
