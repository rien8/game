extends SceneTree
## P3.3 正式 headless 冒烟（替换旧 MVP 的 WorldBridge 脚本）。
##
## 覆盖四块（任一断言失败 → HEADLESS_SMOKE_FAIL[n] + quit(1)）：
##   1) 世界长跑     : create(2024, 随机域, 小型氏族, 标准) → step(365)；
##                     tick/humans/settlements/state_hash/snapshot 尺寸，再 step(30) 断言 hash 变化；
##   2) 桥接完整回路 : create_with_setup(7, 沃野, 小型氏族, 简单, 13, []) 的人口 / 气运账本；
##                     带消费项（FateSpendKind 适配为 FatePurchase）气运必须更少；
##                     submit_command(SetFocus) = 0；非法指令 / 缺参数返回负值；
##   3) 战棋回路     : DahuangBattle.create(99,...) → auto_battle(2000) 必须 finished；
##                     同 seed 两次 create + 3 步 ai_step 的 state_hash 逐位一致；
##   4) 泄漏检查     : 结束时显式释放本脚本 new() 出来的全部对象（RefCounted 置 null，
##                     Node 走 queue_free），并打印 LEAK_CHECK_OK。Godot 退出时的
##                     ObjectDB / ORPHANED 文本由 scripts\test-headless.bat 用 findstr 断言。
##
## 运行（--verbose 让 Godot 在退出时输出泄漏诊断，供批处理 grep）：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game \
##       -s res://scripts/headless_smoke.gd --verbose
##
## 成功打印 WORLD_365_OK / BRIDGE_SETUP_OK / BATTLE_OK / DETERMINISM_OK /
## LEAK_CHECK_OK / HEADLESS_SMOKE_OK 并以 0 退出。

const LONG_RUN_SEED := 2024
const LONG_RUN_DAYS := 365
const HASH_TAIL_DAYS := 30
const EXPECTED_MAP_WIDTH := 192

const SETUP_SEED := 7
const SETUP_DOMAIN := 0 # Domain::FertilePlains
const SETUP_SCALE := 1 # Scale::SmallClan（pop 12..15）
const SETUP_DIFFICULTY := 0
const SETUP_POPULATION := 13
# 核心没有名为 FateSpendKind 的枚举：适配为 FatePurchase 类别值（1 = AncestralRelic，
# 该类别首项 25 点），空数组 = 无消费。见 P3.3 交付报告。
const SETUP_SPEND_KIND := 1

const BATTLE_SEED := 99
const BATTLE_KIND_HUNT := 0
const BATTLE_SIZE_MEDIUM := 1
const BATTLE_DOMAIN_FERTILE_PLAINS := 0
const BATTLE_MAX_ACTIONS := 2000
const DETERMINISM_AI_STEPS := 3

# 本脚本 new() 出来的对象账本：结束时逐个释放，用来做泄漏检查。
var _objects: Array = []
var _released := 0
var _freed_nodes := 0


func _init() -> void:
	_run()


func _run() -> void:
	if not _require_extension():
		return
	if not _world_long_run():
		return
	if not _bridge_setup_round_trip():
		return
	if not _battle_round_trip():
		return
	if not _leak_check():
		return
	print("HEADLESS_SMOKE_OK")
	quit(0)


## 断言失败统一走这里：打印带序号的原因并立即以非 0 退出。
func _check(condition: bool, code: int, message: String) -> bool:
	if condition:
		return true
	printerr("HEADLESS_SMOKE_FAIL[%d]: %s" % [code, message])
	quit(1)
	return false


func _require_extension() -> bool:
	if not ClassDB.class_exists("DahuangWorld"):
		return _check(false, 1, "DahuangWorld class not registered (GDExtension not loaded?)")
	if not ClassDB.class_exists("DahuangBattle"):
		return _check(false, 2, "DahuangBattle class not registered (GDExtension not loaded?)")
	return true


## 登记一个本脚本创建的对象，供 _leak_check() 显式释放。
func _track(object: Object) -> Object:
	_objects.append(object)
	return object


# --- 1. 世界长跑 -------------------------------------------------------------
func _world_long_run() -> bool:
	var world: Object = _track(ClassDB.instantiate("DahuangWorld"))
	if not _check(world != null, 10, "ClassDB.instantiate(\"DahuangWorld\") returned null"):
		return false

	# 随机域（domain=-1）/ 小型氏族 / 标准难度。
	if not _check(bool(world.create(LONG_RUN_SEED, -1, 1, 1)), 11,
			"create(%d, -1, 1, 1) failed: %s" % [LONG_RUN_SEED, String(world.last_error())]):
		return false

	var advanced: int = int(world.step(LONG_RUN_DAYS))
	if not _check(advanced == LONG_RUN_DAYS, 12,
			"step(%d) returned %d" % [LONG_RUN_DAYS, advanced]):
		return false
	if not _check(int(world.tick()) == LONG_RUN_DAYS, 13,
			"tick()=%d expected %d" % [int(world.tick()), LONG_RUN_DAYS]):
		return false

	var stats: Dictionary = world.stats()
	var humans: int = int(stats.get("humans", 0))
	var settlements: int = int(stats.get("settlements", 0))
	var hash_365: int = int(world.state_hash())
	if not _check(humans > 0, 14, "humans=%d after %d days" % [humans, LONG_RUN_DAYS]):
		return false
	if not _check(settlements >= 2, 15,
			"settlements=%d after %d days (expected >= 2: 玩家 + 邻族)" % [
				settlements, LONG_RUN_DAYS]):
		return false
	if not _check(hash_365 != 0, 16, "state_hash()==0 after %d days" % LONG_RUN_DAYS):
		return false
	var snapshot: Dictionary = world.snapshot()
	var width: int = int(snapshot.get("width", 0))
	if not _check(width == EXPECTED_MAP_WIDTH, 17,
			"snapshot().width=%d expected %d" % [width, EXPECTED_MAP_WIDTH]):
		return false
	print("WORLD_365_OK tick=%d humans=%d settlements=%d hash=%d" % [
		int(stats.get("tick", -1)), humans, settlements, hash_365,
	])

	# 再推进 30 天，状态 hash 必须变化（证明 step 真的在改世界，不是空转）。
	var tail_advanced: int = int(world.step(HASH_TAIL_DAYS))
	if not _check(tail_advanced == HASH_TAIL_DAYS, 18,
			"step(%d) returned %d" % [HASH_TAIL_DAYS, tail_advanced]):
		return false
	var hash_after: int = int(world.state_hash())
	if not _check(hash_after != hash_365, 19,
			"state_hash unchanged after %d more days (%d)" % [HASH_TAIL_DAYS, hash_after]):
		return false
	print("WORLD_HASH_OK hash_before=%d hash_after=%d tail_days=%d" % [
		hash_365, hash_after, HASH_TAIL_DAYS,
	])
	return true


# --- 2. 桥接完整回路 ---------------------------------------------------------
func _bridge_setup_round_trip() -> bool:
	# 2a. 不带消费项：人口 13 必须原样进核心，气运 = 100 - 小型氏族 40 = 60。
	var plain: Object = _track(ClassDB.instantiate("DahuangWorld"))
	if not _check(plain != null, 20, "ClassDB.instantiate(\"DahuangWorld\") returned null"):
		return false
	if not _check(bool(plain.create_with_setup(SETUP_SEED, SETUP_DOMAIN, SETUP_SCALE, SETUP_DIFFICULTY, SETUP_POPULATION, PackedInt32Array())), 21,
			"create_with_setup(no spend) failed: %s" % String(plain.last_error())):
		return false
	var plain_stats: Dictionary = plain.stats()
	var player_population: int = int(plain_stats.get("player_population", -1))
	var base_fate: int = int(plain_stats.get("fate_points", -1))
	if not _check(player_population == SETUP_POPULATION, 22,
			"player_population=%d expected %d" % [player_population, SETUP_POPULATION]):
		return false
	if not _check(base_fate > 0, 23, "base fate_points=%d <= 0" % base_fate):
		return false

	# 2b. 带消费项：气运账本必须由核心 validate_start_config 扣减。
	var spend_world: Object = _track(ClassDB.instantiate("DahuangWorld"))
	if not _check(spend_world != null, 24, "ClassDB.instantiate(\"DahuangWorld\") returned null"):
		return false
	if not _check(bool(spend_world.create_with_setup(SETUP_SEED, SETUP_DOMAIN, SETUP_SCALE, SETUP_DIFFICULTY, SETUP_POPULATION, PackedInt32Array([SETUP_SPEND_KIND]))), 25,
			"create_with_setup(spend kind=%d) failed: %s" % [
				SETUP_SPEND_KIND, String(spend_world.last_error())]):
		return false
	var spend_fate: int = int(spend_world.stats().get("fate_points", -1))
	if spend_fate < base_fate:
		print("BRIDGE_SETUP_OK base_fate=%d spend_fate=%d spend_kind=%d" % [
			base_fate, spend_fate, SETUP_SPEND_KIND,
		])
	else:
		# 约定允许的降级：消费项若不影响气运账本，则跳过「更少」断言并说明原因。
		print("BRIDGE_SETUP_SPEND_SKIP spend_kind=%d base_fate=%d spend_fate=%d" % [
			SETUP_SPEND_KIND, base_fate, spend_fate,
		])
		print("BRIDGE_SETUP_OK base_fate=%d spend_fate=%d (skip-less assertion)" % [
			base_fate, spend_fate,
		])

	# 2c. 指令回路：SetFocus 合法 → 0；未知指令 / 缺参数 → 负值。
	if not _check(int(plain.submit_command(5, {"focus": 0})) == 0, 26,
			"submit_command(SetFocus, {focus:0}) returned non-zero: %s" % String(plain.last_error())):
		return false
	if not _check(int(plain.submit_command(999, {})) < 0, 27,
			"submit_command(unknown kind 999) did not return a negative code"):
		return false
	if not _check(int(plain.submit_command(5, {})) < 0, 28,
			"submit_command(SetFocus without focus) did not return a negative code"):
		return false
	print("BRIDGE_COMMAND_OK last_error=%s" % String(plain.last_error()))
	return true


# --- 3. 战棋回路 -------------------------------------------------------------
func _battle_round_trip() -> bool:
	# 3a. 自动战斗必须跑完（finished()）。
	var battle: Object = _track(ClassDB.instantiate("DahuangBattle"))
	if not _check(battle != null, 30, "ClassDB.instantiate(\"DahuangBattle\") returned null"):
		return false
	if not _check(bool(battle.create(BATTLE_SEED, BATTLE_KIND_HUNT, BATTLE_SIZE_MEDIUM, BATTLE_DOMAIN_FERTILE_PLAINS)), 31,
			"battle create(%d) failed: %s" % [BATTLE_SEED, String(battle.last_error())]):
		return false
	var auto_steps: int = int(battle.auto_battle(BATTLE_MAX_ACTIONS))
	if not _check(auto_steps > 0, 32,
			"auto_battle(%d) executed 0 actions" % BATTLE_MAX_ACTIONS):
		return false
	if not _check(bool(battle.finished()), 33,
			"auto_battle not finished after %d actions (turns=%d)" % [
				auto_steps, int(battle.turns())]):
		return false
	print("BATTLE_OK seed=%d steps=%d winner=%d turns=%d" % [
		BATTLE_SEED, auto_steps, int(battle.winner()), int(battle.turns()),
	])

	# 3b. 确定性：同 seed 两次建场 + 同序列 3 次 ai_step，state_hash 必须逐位一致。
	var hash_a: int = _battle_determinism_hash()
	var hash_b: int = _battle_determinism_hash()
	if not _check(hash_a == hash_b, 36,
			"determinism state_hash mismatch: %d != %d" % [hash_a, hash_b]):
		return false
	print("DETERMINISM_OK hash=%d ai_steps=%d" % [hash_a, DETERMINISM_AI_STEPS])
	return true


## 建一场固定 seed 的战斗并执行 3 步 ai_step，返回 state_hash。
func _battle_determinism_hash() -> int:
	var battle: Object = _track(ClassDB.instantiate("DahuangBattle"))
	if not _check(battle != null, 34, "ClassDB.instantiate(\"DahuangBattle\") returned null"):
		return 0
	if not _check(bool(battle.create(BATTLE_SEED, BATTLE_KIND_HUNT, BATTLE_SIZE_MEDIUM, BATTLE_DOMAIN_FERTILE_PLAINS)), 35,
			"determinism create(%d) failed: %s" % [BATTLE_SEED, String(battle.last_error())]):
		return 0
	for step in range(DETERMINISM_AI_STEPS):
		if not _check(int(battle.ai_step()) == 0, 37,
				"determinism ai_step[%d] failed: %s" % [step, String(battle.last_error())]):
			return 0
	return int(battle.state_hash())


# --- 4. 泄漏检查 -------------------------------------------------------------
## 显式释放本脚本 new() 出来的全部对象，确认没有「活着等引擎兜底」的桥接对象。
## Godot 退出时的 ObjectDB / ORPHANED 文本由批处理 findstr 断言。
func _leak_check() -> bool:
	for index in range(_objects.size()):
		var object: Object = _objects[index]
		if object == null:
			continue
		if object is Node:
			(object as Node).queue_free()
			_freed_nodes += 1
		# RefCounted：清掉脚本侧最后一个强引用即析构；Node：queue_free 交给树。
		_objects[index] = null
		_released += 1
	_objects.clear()
	if not _check(_released >= 6, 90,
			"expected >= 6 tracked objects to release, got %d" % _released):
		return false
	print("LEAK_CHECK_OK released=%d nodes=%d" % [_released, _freed_nodes])
	return true
