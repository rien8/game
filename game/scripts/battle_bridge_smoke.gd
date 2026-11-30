extends SceneTree
## P3.2 BattleBridge（DahuangBattle）headless 冒烟脚本。
##
## 覆盖：
##   1) 类注册 / create(4242, Hunt, Medium, 沃野) / board=WxH units=N current=id；
##   2) 只读查询键：unit_info / tile_info / timeline / reachable / attack_range / skill_preview；
##   3) 手动指挥（当前单位是我方 → 手动 move/attack/wait；敌方 → ai_step）直到 finished()；
##   4) auto_battle(2000) 跑完整场并断言 finished()；
##   5) 确定性：两次 create(4242) + 同序列 3 次 ai_step → state_hash / timeline 完全相等；
##      额外：两场同 seed auto_battle 的步数 / 回合 / 胜者 / 终局 hash 也相等；
##   6) configure_party 自定义阵容（6 人）与非法参数拒绝。
##
## 运行：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game --script res://scripts/battle_bridge_smoke.gd
##
## 全部通过打印 BATTLE_BRIDGE_SMOKE_OK 并以 0 退出；任一断言失败打印
## BATTLE_BRIDGE_SMOKE_FAIL[n] 并以 1 退出。

const SEED := 4242
const KIND_HUNT := 0
const SIZE_MEDIUM := 1
const DOMAIN_FERTILE_PLAINS := 0
const MAX_MANUAL_STEPS := 200
const MAX_AUTO_ACTIONS := 2000
const MAX_HEX := 0x7FFFFFFF

var _failed := false
var _preview_seen := false
var _skill_preview_seen := false
var _skill_preview_attempts := 0
var _damage_checks := 0
var _manual_steps := 0


func _init() -> void:
	_run()


func _check(condition: bool, code: int, message: String) -> bool:
	if condition:
		return true
	_failed = true
	printerr("BATTLE_BRIDGE_SMOKE_FAIL[%d]: %s" % [code, message])
	quit(1)
	return false


func _instantiate() -> Object:
	var battle: Object = ClassDB.instantiate("DahuangBattle")
	return battle


func _unit_index_of(battle: Object, unit_id: int) -> int:
	var count := int(battle.unit_count())
	for index in range(count):
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("id", -1)) == unit_id:
			return index
	return -1


func _hex_distance(ax: int, ay: int, bx: int, by: int) -> int:
	# odd-r offset → axial (q, r)，再按六角距离求三轴差绝对值和的一半。
	var aq := ax - int((ay - (ay & 1)) / 2)
	var bq := bx - int((by - (by & 1)) / 2)
	var dq := aq - bq
	var dr := ay - by
	var ds := (-aq - ay) - (-bq - by)
	return int((absi(dq) + absi(dr) + absi(ds)) / 2)


func _range_contains(values: PackedInt32Array, x: int, y: int) -> bool:
	var index := 0
	while index + 1 < values.size():
		if values[index] == x and values[index + 1] == y:
			return true
		index += 2
	return false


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
			int(from_info["x"]), int(from_info["y"]), int(info["x"]), int(info["y"])
		)
		if best.is_empty() or distance < best_distance \
				or (distance == best_distance and int(info["id"]) < int(best["id"])):
			best = info
			best_distance = distance
	return best


func _best_step_tile(
	battle: Object, unit_id: int, from_info: Dictionary, target: Dictionary
) -> Vector2i:
	var reachable: PackedInt32Array = battle.reachable(unit_id)
	var weapon := int(from_info.get("weapon", 0))
	# 弓 / 弩想拉开到 4..8 的距离输出，近战贴脸 1 格（与武器表大类对应）。
	var desired := 1
	if weapon >= 19 and weapon <= 25:
		desired = 5
	var target_x := int(target["x"])
	var target_y := int(target["y"])
	var best := Vector2i(int(from_info["x"]), int(from_info["y"]))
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


func _observe_preview(preview: Dictionary) -> void:
	if _preview_seen or not bool(preview.get("valid", false)):
		return
	var damage_min := int(preview.get("damage_min", 0))
	var damage_max := int(preview.get("damage_max", 0))
	if not _check(damage_max >= damage_min, 40, "skill_preview damage_min > damage_max"):
		return
	if not _check(damage_min > 0, 41, "skill_preview valid but damage_min <= 0"):
		return
	_preview_seen = true
	print("PREVIEW_OK hit=%d damage=%d-%d element=%d reason=%s" % [
		int(preview.get("hit_chance", 0)),
		damage_min,
		damage_max,
		int(preview.get("element", 0)),
		String(preview.get("reason", "")),
	])


func _observe_skill_preview(
	battle: Object, unit_id: int, info: Dictionary, target_x: int, target_y: int
) -> void:
	# 战技预览比普攻更苛刻（AP / 冷却 / 射程），多试几次直到拿到一次 valid 样本。
	if _skill_preview_seen or _skill_preview_attempts >= 5:
		return
	_skill_preview_attempts += 1
	var skills: PackedInt32Array = info.get("skills", PackedInt32Array())
	if skills.size() <= 0:
		return
	# 技能预览分支（skill_id != 0）：取当前武器技能栏第一个战技在目标格试预览。
	var preview: Dictionary = battle.skill_preview(unit_id, int(skills[0]), target_x, target_y)
	if not bool(preview.get("valid", false)):
		print("SKILL_PREVIEW_SKIP skill=%d reason=%s" % [
			int(skills[0]), String(preview.get("reason", ""))
		])
		return
	_skill_preview_seen = true
	_check(int(preview.get("damage_max", 0)) >= int(preview.get("damage_min", 0)), 44,
			"skill_preview damage_min > damage_max")
	print("SKILL_PREVIEW_OK skill=%d hit=%d damage=%d-%d element=%d reason=%s" % [
		int(skills[0]),
		int(preview.get("hit_chance", 0)),
		int(preview.get("damage_min", 0)),
		int(preview.get("damage_max", 0)),
		int(preview.get("element", 0)),
		String(preview.get("reason", "")),
	])


func _observe_attack_events(events: Array, preview: Dictionary) -> void:
	if not _preview_seen:
		return
	var damage_min := int(preview.get("damage_min", 0))
	var damage_max := int(preview.get("damage_max", 0))
	for event in events:
		var entry: Dictionary = event
		if String(entry.get("action", "")) != "attack":
			continue
		var actual := int(entry.get("damage", 0))
		if actual <= 0:
			return
		# 实际伤害只能落在 [min, max]；击杀时受剩余 HP 截断可小于 min。
		if not _check(actual <= damage_max, 42, "attack damage exceeds preview max"):
			return
		if not _check(actual >= damage_min or bool(entry.get("killed", false)), 43,
				"attack damage below preview min without a kill"):
			return
		_damage_checks += 1
		print("DAMAGE_CHECK_OK preview=%d-%d actual=%d killed=%s" % [
			damage_min, damage_max, actual, str(bool(entry.get("killed", false)))
		])
		return


func _player_turn(battle: Object, unit_id: int, info: Dictionary) -> void:
	var target := _nearest_enemy(battle, info)
	if target.is_empty():
		return
	var target_x := int(target["x"])
	var target_y := int(target["y"])
	var in_range := _range_contains(battle.attack_range(unit_id), target_x, target_y)
	if in_range:
		var preview: Dictionary = battle.skill_preview(unit_id, 0, target_x, target_y)
		_observe_preview(preview)
		_observe_skill_preview(battle, unit_id, info, target_x, target_y)
		if int(battle.attack(unit_id, int(target["id"]))) == 0:
			_observe_attack_events(battle.events(), preview)
			battle.wait_unit(unit_id)
			return

	# 不在射程：挑一个最接近理想距离的可达格移动，再尝试攻击。
	var step := _best_step_tile(battle, unit_id, info, target)
	if step.x != int(info["x"]) or step.y != int(info["y"]):
		if int(battle.move(unit_id, step.x, step.y)) != 0:
			# 移动失败不致命：交给 ai_step 兜底（例如 AP 被 ZOC 耗光）。
			battle.ai_step()
			return

	var index := _unit_index_of(battle, unit_id)
	if index < 0:
		return # 借机攻击阵亡：本回合结束，时间轴已推进
	var moved_info: Dictionary = battle.unit_info(index)
	var moved_target := _nearest_enemy(battle, moved_info)
	if not moved_target.is_empty():
		var moved_x := int(moved_target["x"])
		var moved_y := int(moved_target["y"])
		if _range_contains(battle.attack_range(unit_id), moved_x, moved_y):
			var preview: Dictionary = battle.skill_preview(unit_id, 0, moved_x, moved_y)
			_observe_preview(preview)
			_observe_skill_preview(battle, unit_id, moved_info, moved_x, moved_y)
			if int(battle.attack(unit_id, int(moved_target["id"]))) == 0:
				_observe_attack_events(battle.events(), preview)
				battle.wait_unit(unit_id)
				return
	# 兜底：让 battle_ai 替这个单位执行一步（含 end_turn 口径）。
	battle.ai_step()


func _run() -> void:
	if not ClassDB.class_exists("DahuangBattle"):
		_failed = true
		printerr("BATTLE_BRIDGE_SMOKE_FAIL[1]: DahuangBattle class not registered (GDExtension not loaded?)")
		quit(1)
		return
	var battle: Object = _instantiate()
	if battle == null:
		_check(false, 2, "ClassDB.instantiate(\"DahuangBattle\") returned null")
		return

	# --- 0. 非法参数必须被拒绝且写 last_error（异常隔离 / 参数校验） ---
	if battle.create(SEED, 9, 0, 0):
		_check(false, 3, "create accepted out-of-range kind")
		return
	if String(battle.last_error()).is_empty():
		_check(false, 4, "last_error not set after rejected create")
		return
	print("INVALID_INPUT_OK last_error=%s" % String(battle.last_error()))

	# --- 1. 默认围猎建场 ---
	if not _check(bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)),
			5, "create failed: %s" % String(battle.last_error())):
		return
	var width := int(battle.width())
	var height := int(battle.height())
	var unit_count := int(battle.unit_count())
	var current := int(battle.current_unit_id())
	if not _check(width > 0 and height > 0, 6, "board size <= 0"):
		return
	if not _check(unit_count >= 6, 7, "unit_count < 6"):
		return
	if not _check(current >= 0, 8, "current_unit_id < 0"):
		return
	print("board=%dx%d units=%d current=%d" % [width, height, unit_count, current])

	# --- 2. 只读查询键 / 口径 ---
	var unit0: Dictionary = battle.unit_info(0)
	for key in ["id", "team", "x", "y", "hp", "hp_max", "weapon", "skills", "defending",
			"stunned", "extracted", "species", "body_size", "intelligence", "flying",
			"is_boss", "name"]:
		if not _check(unit0.has(key), 9, "unit_info missing key '%s'" % key):
			return
	if not _check(int(unit0["team"]) == 0, 10, "unit 0 should be player side"):
		return
	if not _check(unit0["skills"] is PackedInt32Array and (unit0["skills"] as PackedInt32Array).size() > 0,
			11, "unit_info.skills empty"):
		return
	if not _check(battle.unit_info(9999).is_empty(), 12, "unit_info out-of-range should be empty"):
		return
	var tile: Dictionary = battle.tile_info(int(unit0["x"]), int(unit0["y"]))
	for key in ["terrain", "height", "element", "blocks", "move_cost"]:
		if not _check(tile.has(key), 13, "tile_info missing key '%s'" % key):
			return
	if not _check(battle.tile_info(-1, -1).is_empty(), 14, "tile_info out-of-bounds should be empty"):
		return
	var timeline: PackedInt32Array = battle.timeline()
	if not _check(timeline.size() > 0 and timeline.size() % 2 == 0, 15,
			"timeline size=%d (expected even, >0)" % timeline.size()):
		return
	var reachable: PackedInt32Array = battle.reachable(current)
	if not _check(reachable.size() >= 2 and reachable.size() % 2 == 0, 16,
			"reachable(current) empty / odd size"):
		return
	var attack_range: PackedInt32Array = battle.attack_range(current)
	if not _check(attack_range.size() % 2 == 0, 17, "attack_range odd size"):
		return
	print("QUERY_OK timeline=%d reachable=%d attack_range=%d name=%s species=%d" % [
		timeline.size() / 2, reachable.size() / 2, attack_range.size() / 2,
		String(unit0["name"]), int(unit0["species"]),
	])

	# --- 2b. 指令返回码 / defend / swap_weapon / wait_unit ---
	var other_id := -1
	for index in range(unit_count):
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("id", -1)) != current:
			other_id = int(info.get("id", -1))
			break
	if not _check(other_id > 0, 70, "no non-current unit found"):
		return
	if not _check(int(battle.move(other_id, 0, 0)) == -2, 71,
			"move(non-current) should return -2"):
		return
	if not _check(int(battle.move(current, -5, -5)) == -1, 72,
			"move(out-of-bounds) should return -1"):
		return
	if not _check(int(battle.attack(current, 9999)) == -4, 73,
			"attack(missing target) should return -4"):
		return
	if not _check(int(battle.defend(current)) == 0, 74,
			"defend(current) failed: %s" % String(battle.last_error())):
		return
	var defend_events: Array = battle.events()
	var defend_entry: Dictionary = defend_events[0] if defend_events.size() > 0 else {}
	if not _check(String(defend_entry.get("action", "")) == "defend", 75,
			"defend event action mismatch"):
		return
	if not _check(int(battle.swap_weapon(current)) == 0, 76,
			"swap_weapon(current) failed: %s" % String(battle.last_error())):
		return
	if not _check(int(battle.wait_unit(current)) == 0, 77,
			"wait_unit(current) failed: %s" % String(battle.last_error())):
		return
	print("COMMAND_CODES_OK")

	# --- 3. 手动指挥：我方单位 move/attack/wait，敌方 ai_step，直到战斗结束 ---
	while not bool(battle.finished()) and _manual_steps < MAX_MANUAL_STEPS:
		_manual_steps += 1
		var current_id := int(battle.current_unit_id())
		if current_id < 0:
			break
		var index := _unit_index_of(battle, current_id)
		if index < 0:
			_check(false, 20, "current unit %d missing from unit_info" % current_id)
			return
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("team", 1)) == 0:
			_player_turn(battle, current_id, info)
		else:
			if int(battle.ai_step()) != 0:
				_check(false, 21, "ai_step failed: %s" % String(battle.last_error()))
				return
	if not _check(bool(battle.finished()), 22,
			"manual battle not finished in %d steps (turns=%d)" % [
				_manual_steps, int(battle.turns())]):
		return
	if not _check(int(battle.unit_count()) == unit_count, 23, "unit_count changed during manual battle"):
		return
	if not _check(_preview_seen, 24, "skill_preview never returned valid during manual battle"):
		return
	var manual_turns := int(battle.turns())
	var manual_winner := int(battle.winner())
	var manual_hash := int(battle.state_hash())
	if not _check(manual_winner == 0 or manual_winner == 1, 25, "manual winner out of range"):
		return
	print("MANUAL_BATTLE_OK turns=%d winner=%d hash=%d steps=%d damage_checks=%d" % [
		manual_turns, manual_winner, manual_hash, _manual_steps, _damage_checks
	])

	# --- 4. 自动战斗跑完整场 ---
	if not _check(bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)),
			30, "auto create failed: %s" % String(battle.last_error())):
		return
	var auto_steps := int(battle.auto_battle(MAX_AUTO_ACTIONS))
	var auto_events: Array = battle.events()
	if not _check(auto_steps > 0, 31, "auto_battle executed 0 actions"):
		return
	if not _check(bool(battle.finished()), 32,
			"auto_battle not finished after %d actions" % auto_steps):
		return
	var auto_winner := int(battle.winner())
	if not _check(auto_winner == 0 or auto_winner == 1, 33, "auto winner out of range"):
		return
	if not _check(auto_events.size() >= auto_steps, 34,
			"auto_battle events=%d < actions=%d" % [auto_events.size(), auto_steps]):
		return
	print("AUTO_BATTLE_OK steps=%d winner=%d turns=%d events=%d" % [
		auto_steps, auto_winner, int(battle.turns()), auto_events.size()
	])
	# 战斗日志摘要（证明 events() 的字段与 AI 执行口径；P4.5 HUD 可直接照抄口径）。
	var action_ledger := {}
	for event in auto_events:
		var entry: Dictionary = event
		var action := String(entry.get("action", "?"))
		action_ledger[action] = int(action_ledger.get(action, 0)) + 1
	var unit_state := ""
	for index in range(int(battle.unit_count())):
		var info: Dictionary = battle.unit_info(index)
		unit_state += "%s#%d(hp=%d/%d,ext=%s) " % [
			String(info.get("name", "?")), int(info.get("id", -1)),
			int(info.get("hp", 0)), int(info.get("hp_max", 0)),
			str(bool(info.get("extracted", false))),
		]
	print("AUTO_EVIDENCE actions=%s" % str(action_ledger))
	print("AUTO_UNITS %s" % unit_state)

	# --- 5. 整场 auto_battle 的确定性（额外证据：同 seed 两场逐位一致） ---
	if not _check(bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)),
			35, "auto determinism create #1 failed"):
		return
	var auto_steps_a := int(battle.auto_battle(MAX_AUTO_ACTIONS))
	var auto_hash_a := int(battle.state_hash())
	var auto_turns_a := int(battle.turns())
	var auto_winner_a := int(battle.winner())
	if not _check(bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)),
			36, "auto determinism create #2 failed"):
		return
	var auto_steps_b := int(battle.auto_battle(MAX_AUTO_ACTIONS))
	var auto_hash_b := int(battle.state_hash())
	var auto_turns_b := int(battle.turns())
	var auto_winner_b := int(battle.winner())
	if not _check(auto_steps_a == auto_steps_b and auto_turns_a == auto_turns_b
			and auto_winner_a == auto_winner_b and auto_hash_a == auto_hash_b,
			37, "auto_battle determinism mismatch: %d/%d hash %d/%d" % [
				auto_steps_a, auto_steps_b, auto_hash_a, auto_hash_b]):
		return
	print("AUTO_DETERMINISM_OK steps=%d hash=%d" % [auto_steps_a, auto_hash_a])

	# --- 6. 三次 ai_step 的确定性（验收要求逐位一致） ---
	if not _check(bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)),
			38, "determinism create #1 failed"):
		return
	for step in range(3):
		if int(battle.ai_step()) != 0:
			_check(false, 39, "determinism ai_step failed at %d: %s" % [
				step, String(battle.last_error())])
			return
	var hash_a := int(battle.state_hash())
	var timeline_a: PackedInt32Array = battle.timeline()
	var turns_a := int(battle.turns())

	if not _check(bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)),
			40, "determinism create #2 failed"):
		return
	for step in range(3):
		if int(battle.ai_step()) != 0:
			_check(false, 41, "determinism ai_step #2 failed at %d: %s" % [
				step, String(battle.last_error())])
			return
	var hash_b := int(battle.state_hash())
	var timeline_b: PackedInt32Array = battle.timeline()
	var turns_b := int(battle.turns())
	if not _check(hash_a == hash_b, 42,
			"determinism state_hash mismatch: %d != %d" % [hash_a, hash_b]):
		return
	if not _check(timeline_a == timeline_b and turns_a == turns_b, 43,
			"determinism timeline/turns mismatch"):
		return
	print("DETERMINISM_OK hash=%d turns=%d timeline=%d" % [
		hash_a, turns_a, timeline_a.size() / 2
	])

	# --- 7. configure_party 自定义阵容 ---
	var six := PackedInt32Array([0, 0, 0, 0, 0, 0])
	if not _check(bool(battle.configure_party(6, six)), 50,
			"configure_party(6, humans) failed: %s" % String(battle.last_error())):
		return
	if not _check(bool(battle.create(SEED + 1, KIND_HUNT, 0, 1)), 51,
			"create after configure_party failed: %s" % String(battle.last_error())):
		return
	if not _check(int(battle.unit_count()) == 9, 52,
			"configured 6 players + 3 enemies expected 9 units, got %d" % int(battle.unit_count())):
		return
	print("CONFIGURE_OK units=%d board=%dx%d" % [
		int(battle.unit_count()), int(battle.width()), int(battle.height())
	])
	if battle.configure_party(2, PackedInt32Array([0, 0, 0])):
		_check(false, 53, "configure_party accepted mismatched species array size")
		return
	if battle.configure_party(2, PackedInt32Array([0, 99])):
		_check(false, 54, "configure_party accepted invalid species entry")
		return
	# 异兽编码口径：1..24 = Species 枚举值 + 1（4 → Species 3 = 狡）。
	if not _check(bool(battle.configure_party(2, PackedInt32Array([4, 0]))), 55,
			"configure_party(2, [beast, human]) failed: %s" % String(battle.last_error())):
		return
	if not _check(bool(battle.create(SEED + 2, KIND_HUNT, 0, 2)), 56,
			"create with beast player failed: %s" % String(battle.last_error())):
		return
	if not _check(int(battle.unit_count()) == 5, 57,
			"configured 2 players + 3 enemies expected 5 units, got %d" % int(battle.unit_count())):
		return
	var beast_player: Dictionary = battle.unit_info(0)
	if not _check(int(beast_player.get("species", -1)) == 3, 58,
			"beast player species expected 3 (狡), got %d" % int(beast_player.get("species", -1))):
		return
	print("CONFIGURE_BEAST_OK species=%d name=%s" % [
		int(beast_player.get("species", -1)), String(beast_player.get("name", "?"))
	])
	if not _check(bool(battle.configure_party(0, PackedInt32Array())), 59,
			"configure_party(0) reset failed: %s" % String(battle.last_error())):
		return
	if not _check(bool(battle.create(SEED, KIND_HUNT, SIZE_MEDIUM, DOMAIN_FERTILE_PLAINS)),
			60, "create after party reset failed"):
		return
	if not _check(int(battle.unit_count()) == 7, 61,
			"default party reset expected 7 units, got %d" % int(battle.unit_count())):
		return

	# --- 8. domain=-1 随机域 / kind=Dungeon / Large 尺寸建场 ---
	if not _check(bool(battle.create(SEED + 3, KIND_HUNT, 2, -1)), 80,
			"create(domain=-1, Large) failed: %s" % String(battle.last_error())):
		return
	if not _check(int(battle.width()) == 21 and int(battle.height()) == 17, 81,
			"Large board expected 21x17, got %dx%d" % [int(battle.width()), int(battle.height())]):
		return
	print("RANDOM_DOMAIN_OK board=%dx%d units=%d" % [
		int(battle.width()), int(battle.height()), int(battle.unit_count())
	])
	if not _check(bool(battle.create(SEED + 4, 1, 0, 2)), 82,
			"create(kind=Dungeon) failed: %s" % String(battle.last_error())):
		return
	if not _check(int(battle.width()) == 13 and int(battle.height()) == 11, 83,
			"Dungeon Small board expected 13x11"):
		return
	print("DUNGEON_CREATE_OK board=%dx%d" % [
		int(battle.width()), int(battle.height())
	])

	if _failed:
		quit(1)
		return
	print("BATTLE_BRIDGE_SMOKE_OK")
	quit(0)
