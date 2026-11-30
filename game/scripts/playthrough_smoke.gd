extends SceneTree
## P4.6 五域通关验收（headless 端到端可玩性 gate）。
##
## 目标：用「玩家能做到的全部手段」——只走 DahuangWorld.submit_command 的 13 条首领指令
## 与只读查询——在五个域各跑一局「小型氏族 / 标准难度 / 人口 15」的开局，直到出现第 2 座
## 聚落；再用 DahuangBattle 的独立沙盒战斗跑「妖王围猎（穷奇）」与「副本」各一场。
##
## 流程（每域）：
##   1) create_with_setup(seed, domain, 1, 1, 15, [])；
##   2) 首领策略循环（GDScript 简化版机器人，只调 submit_command）：
##      * 每 10 天：SetLaborPolicy({采集 30, 生产 25, 科研 15, 守卫 10, 狩猎 20})、
##                  SetFocus（按域映射）、SetResearch（按域优先表；前置未点亮先点前置，
##                  失败就换下一个可选，全都失败时按目录顺序兜底）；
##      * 每 20 天：QueueBuild（按域优先级的 5 类一级建筑；已建/在造达到复制上限、
##                  资源不够或时代不够时跳过，换下一个）；
##      * 每 20 天：人口 >= 15、玩家聚落 == 1、交通科技（木轮推车 / 独木舟）已点亮、
##                  资源够（粮 200 / 木 100 / 石 50）→ FormVanguard（成员取首都岗位表
##                  前 5 个活人，目标 = 首都 8 格内的可通行陆地）；
##      * 每天 step(1)；先遣队抵达后 SettleVanguard 定居（行军卡住时 MoveVanguard
##                  把目标改成当前格兜底，避免口粮耗尽）；
##      * 最多 1825 天或 player_settlements >= 2 停止；
##   3) 妖王围猎：DahuangBattle.new() → configure_enemies([穷奇 14]) → create(seed, Hunt,
##              Large, domain) → auto_battle(3000)，记录 winner/finished/turns；
##   4) 副本：DahuangBattle.new() → create(seed, Dungeon, Medium, domain) → auto_battle(3000)；
##   5) 打印 PLAYTHROUGH_DOMAIN（每域）/ PLAYTHROUGH_SUMMARY（汇总）/
##      PLAYTHROUGH_OK（全绿）或 PLAYTHROUGH_FAIL 原因，并写
##      doc/chieftain/reports/p46_playthrough.md。
##
## 断言（硬性）：
##   * 5/5 域达到 >= 2 聚落；
##   * 妖王围猎与副本各至少 3/5 胜利（>= 一半；不要求全胜）；
##   * configure_enemies 契约：越界物种 / 超过 8 只必须 false；空数组恢复默认。
##
## 运行（仓库根目录）：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game \
##       --script res://scripts/playthrough_smoke.gd
##
## 说明（Q35）：本脚本的沙盒战斗不回写世界状态，妖王围猎 / 副本只用于验证「战斗核
## 在五域任何战场都能打完一局」，战果不改变上面的世界运营结论。

const DOMAIN_COUNT := 5
const DOMAIN_NAMES: Array[String] = ["沃野平原", "苍莽山林", "天堑大泽", "先天灵脉", "荒原瘴渊"]

# 与 sim_cli matrix 的 A2 种子族同口径：1000 + domain*131 + scale*17 + difficulty*3。
const SEED_BASE := 1000
const SEED_DOMAIN_STRIDE := 131
const SCALE_SMALL_CLAN := 1
const DIFFICULTY_STANDARD := 1
const START_POPULATION := 15
const MAX_DAYS := 1825
const TARGET_SETTLEMENTS := 2

# 首领策略参数（plan §4.10 保底解口径）。
const LABOR_WEIGHTS: Array[int] = [30, 25, 15, 10, 20] # 采集/生产/科研/守卫/狩猎
const FOCUS_BY_DOMAIN: Array[int] = [0, 2, 0, 3, 1] # DevFocus：0 农耕 / 2 战技 / 3 巫祝 / 1 工匠
const POLICY_INTERVAL_DAYS := 10
const BUILD_INTERVAL_DAYS := 20
const FORM_INTERVAL_DAYS := 20
const SETTLE_CHECK_INTERVAL_DAYS := 3
const VANGUARD_MIN_POPULATION := 15
const VANGUARD_COST_GRAIN := 200
const VANGUARD_COST_WOOD := 100
const VANGUARD_COST_STONE := 50
const VANGUARD_STALL_DAYS := 20
const SETTLE_RING_MAX := 8
const SETTLE_RING_MIN := 3

# 科技优先级用中文名（catalogs 是唯一真相源，不硬编码枚举值）。
const TECH_PRIORITY: Array = [
	["采集辨毒", "木轮推车", "刀耕火种", "简易木栅"], # 沃野平原：农耕爆铺
	["燧石打制", "木轮推车", "简易木栅", "兽骨剥制"], # 苍莽山林：地形卡位
	["采集辨毒", "独木舟", "刀耕火种", "木轮推车"], # 天堑大泽：水战与舟运
	["篝火祭祀", "木轮推车", "采集辨毒", "灵植培育"], # 先天灵脉：速点灵气
	["燧石打制", "木轮推车", "简易木栅", "兽骨剥制"], # 荒原瘴渊：轻装重武器
]
# 建筑优先级用中文名；只列任务要求的 5 类一级建筑（技能/时代/资源不够就跳过）。
const BUILD_PRIORITY: Array = [
	["伐木场", "采石场", "猎人营地", "茅草屋", "木栅栏"], # 沃野平原
	["伐木场", "采石场", "猎人营地", "茅草屋", "木栅栏"], # 苍莽山林
	["伐木场", "采石场", "猎人营地", "木栅栏", "茅草屋"], # 天堑大泽：水网低产，先补粮
	["伐木场", "采石场", "猎人营地", "茅草屋", "木栅栏"], # 先天灵脉
	["伐木场", "采石场", "猎人营地", "茅草屋", "木栅栏"], # 荒原瘴渊
]
# 同类建筑复制上限：够用即停，不把粮木石从先遣队预算里挤走。
# 这 5 类一级建筑都不消耗粮（只花木/石），而 20 天一次的营建节奏只够排 ~8 座，
# 因此上限按「1 伐木 + 1 采石 + 3 猎人营地（粮）+ 2 茅草屋 + 1 木栅栏」的保底解布置。
const BUILD_COPY_CAP := {
	"伐木场": 1,
	"采石场": 1,
	"猎人营地": 3,
	"茅草屋": 2,
	"木栅栏": 1,
}

# 战斗段参数。
const BATTLE_KIND_HUNT := 0
const BATTLE_KIND_DUNGEON := 1
const BATTLE_SIZE_MEDIUM := 1
const BATTLE_SIZE_LARGE := 2
const BOSS_SPECIES_QIONGQI := 14
const BATTLE_ACTION_LIMIT := 3000
const HALF_WIN_THRESHOLD := 3 # 5 域里至少 3 胜（>= 一半）

var _catalogs: Dictionary = {}
var _catalog_world: Object = null
var _report_path := ""


func _init() -> void:
	_run()


func _run() -> void:
	if not _require_extension():
		return
	_catalogs = _load_catalogs()
	if _catalogs.is_empty():
		_fail(1, "catalogs() is empty (GDExtension catalog table unavailable)")
		return
	if not _check_enemy_contract():
		return

	var started := Time.get_ticks_msec()
	var rows: Array = []
	var boss_rows: Array = []
	var dungeon_rows: Array = []
	for domain in range(DOMAIN_COUNT):
		var row: Dictionary = _run_domain(domain)
		rows.append(row)
		print(
			"PLAYTHROUGH_WORLD domain=%d settlements=%d days=%d pop=%d grain=%d tech=%d builds=%d research=%d formed=%d settled=%d elapsed_ms=%d"
			% [
				int(row.domain), int(row.settlements), int(row.days), int(row.pop),
				int(row.grain), int(row.tech_count), int(row.builds_queued),
				int(row.research_started), int(row.vanguards_formed),
				int(row.vanguards_settled), int(row.elapsed_ms),
			]
		)
		if not bool(row.ok):
			_fail(2, "domain %d world run failed: %s" % [domain, String(row.last_error)])
			return
		var boss: Dictionary = _run_boss_battle(domain, int(row.seed))
		boss_rows.append(boss)
		var dungeon: Dictionary = _run_dungeon_battle(domain, int(row.seed))
		dungeon_rows.append(dungeon)
		print(
			"PLAYTHROUGH_DOMAIN domain=%d settlements=%d days=%d pop=%d boss_win=%s dungeon_win=%s"
			% [
				domain, int(row.settlements), int(row.days), int(row.pop),
				str(bool(boss.win)), str(bool(dungeon.win)),
			]
		)
		print(
			"PLAYTHROUGH_BATTLE domain=%d boss(species=%d is_boss=%s enemies=%d finished=%s winner=%d turns=%d actions=%d) dungeon(finished=%s winner=%d turns=%d actions=%d)"
			% [
				domain, int(boss.boss_species), str(bool(boss.boss_flag)),
				int(boss.enemy_count), str(bool(boss.finished)), int(boss.winner),
				int(boss.turns), int(boss.actions), str(bool(dungeon.finished)),
				int(dungeon.winner), int(dungeon.turns), int(dungeon.actions),
			]
		)

	var summary: Dictionary = _summarize(rows, boss_rows, dungeon_rows)
	print(
		"PLAYTHROUGH_SUMMARY domains=%d sub_settlements=%d/%d boss_wins=%d/%d dungeon_wins=%d/%d elapsed_ms=%d"
		% [
			DOMAIN_COUNT, int(summary.sub_settlements), DOMAIN_COUNT,
			int(summary.boss_wins), DOMAIN_COUNT, int(summary.dungeon_wins),
			DOMAIN_COUNT, int(Time.get_ticks_msec() - started),
		]
	)

	if _report_path.is_empty():
		_report_path = _resolve_report_path()
	_write_report(rows, boss_rows, dungeon_rows, summary)

	var reasons: Array[String] = []
	if int(summary.sub_settlements) < DOMAIN_COUNT:
		reasons.append(
			"only %d/%d domains reached %d settlements"
			% [int(summary.sub_settlements), DOMAIN_COUNT, TARGET_SETTLEMENTS]
		)
	if int(summary.boss_wins) < HALF_WIN_THRESHOLD:
		reasons.append(
			"boss wins %d/%d below half (need >= %d)"
			% [int(summary.boss_wins), DOMAIN_COUNT, HALF_WIN_THRESHOLD]
		)
	if int(summary.dungeon_wins) < HALF_WIN_THRESHOLD:
		reasons.append(
			"dungeon wins %d/%d below half (need >= %d)"
			% [int(summary.dungeon_wins), DOMAIN_COUNT, HALF_WIN_THRESHOLD]
		)
	if not reasons.is_empty():
		_fail(3, "; ".join(reasons))
		return
	_release_catalog_world()
	print("PLAYTHROUGH_OK report=%s" % _report_path)
	quit(0)


# --- 前置检查 ---------------------------------------------------------------

func _require_extension() -> bool:
	if not ClassDB.class_exists("DahuangWorld"):
		_fail(10, "DahuangWorld class not registered (GDExtension not loaded?)")
		return false
	if not ClassDB.class_exists("DahuangBattle"):
		_fail(11, "DahuangBattle class not registered (GDExtension not loaded?)")
		return false
	# 任务 A 的前置：bind 必须已只增 configure_enemies / enemy_count；
	# 缺方法时报错并说明，不伪造妖王围猎结果。
	var battle_methods: Array = ClassDB.class_get_method_list("DahuangBattle")
	var has_configure_enemies := false
	var has_enemy_count := false
	for method in battle_methods:
		match String(method.get("name", "")):
			"configure_enemies":
				has_configure_enemies = true
			"enemy_count":
				has_enemy_count = true
	if not has_configure_enemies or not has_enemy_count:
		_fail(
			12,
			"bind does not expose configure_enemies/enemy_count (battle bridge not rebuilt?)"
		)
		return false
	return true


## 只读目录表（catalogs 未建世界也返回静态表）。
func _load_catalogs() -> Dictionary:
	_catalog_world = ClassDB.instantiate("DahuangWorld")
	if _catalog_world == null:
		return {}
	return _catalog_world.catalogs()


## configure_enemies 契约自检（越界物种 / 超过 8 只拒绝、空数组恢复默认）。
func _check_enemy_contract() -> bool:
	var battle: Object = ClassDB.instantiate("DahuangBattle")
	if battle == null:
		_fail(13, "ClassDB.instantiate(\"DahuangBattle\") returned null")
		return false
	if int(battle.enemy_count()) != 3:
		_fail(14, "enemy_count() before configure should be default 3, got %d" % int(battle.enemy_count()))
		return false
	var invalid_species := PackedInt32Array([24])
	if bool(battle.configure_enemies(invalid_species)):
		_fail(15, "configure_enemies accepted species 24 (out of 0..23)")
		return false
	var too_many := PackedInt32Array([0, 1, 2, 3, 4, 5, 6, 7, 8])
	if bool(battle.configure_enemies(too_many)):
		_fail(16, "configure_enemies accepted 9 enemies (capacity is 8)")
		return false
	var one_boss := PackedInt32Array([BOSS_SPECIES_QIONGQI])
	if not bool(battle.configure_enemies(one_boss)):
		_fail(17, "configure_enemies rejected 穷奇: %s" % String(battle.last_error()))
		return false
	if int(battle.enemy_count()) != 1:
		_fail(18, "enemy_count() after configure([14]) should be 1, got %d" % int(battle.enemy_count()))
		return false
	if not bool(battle.configure_enemies(PackedInt32Array())):
		_fail(19, "configure_enemies(empty) should restore default: %s" % String(battle.last_error()))
		return false
	if int(battle.enemy_count()) != 3:
		_fail(20, "enemy_count() after reset should be 3, got %d" % int(battle.enemy_count()))
		return false
	battle = null
	print("PLAYTHROUGH_BIND_OK configure_enemies contract verified")
	return true


func _fail(code: int, message: String) -> void:
	printerr("PLAYTHROUGH_FAIL[%d]: %s" % [code, message])
	quit(1)


func _release_catalog_world() -> void:
	_catalog_world = null


# --- 单域世界运营 -----------------------------------------------------------

func _run_domain(domain: int) -> Dictionary:
	var started := Time.get_ticks_msec()
	var seed := SEED_BASE + domain * SEED_DOMAIN_STRIDE \
			+ SCALE_SMALL_CLAN * 17 + DIFFICULTY_STANDARD * 3
	var row := {
		"domain": domain,
		"domain_name": DOMAIN_NAMES[domain],
		"seed": seed,
		"ok": false,
		"settlements": 0,
		"days": -1,
		"pop": 0,
		"grain": 0,
		"tech_count": 0,
		"builds_queued": 0,
		"research_started": 0,
		"vanguards_formed": 0,
		"vanguards_settled": 0,
		"capital_pop_at_settle": 0,
		"settle_target": "-",
		"timed_out": false,
		"last_error": "",
	}
	var world: Object = ClassDB.instantiate("DahuangWorld")
	if world == null:
		row.last_error = "ClassDB.instantiate(\"DahuangWorld\") returned null"
		row.elapsed_ms = 0
		return row
	if not bool(world.create_with_setup(
			seed, domain, SCALE_SMALL_CLAN, DIFFICULTY_STANDARD,
			START_POPULATION, PackedInt32Array()
		)):
		row.last_error = "create_with_setup failed: %s" % String(world.last_error())
		row.elapsed_ms = int(Time.get_ticks_msec() - started)
		world = null
		return row

	var capital: Dictionary = _find_capital(world)
	if capital.is_empty():
		row.last_error = "player capital not found in snapshot"
		row.elapsed_ms = int(Time.get_ticks_msec() - started)
		world = null
		return row

	var vanguard: Dictionary = {} # 当前在途先遣队：id/formed_day/last_x/last_y/last_move_day/retargeted
	for day in range(0, MAX_DAYS):
		if day % POLICY_INTERVAL_DAYS == 0:
			_apply_policy(world, domain, capital, row)
		if day % BUILD_INTERVAL_DAYS == 0:
			var stats: Dictionary = world.stats()
			_try_build(world, domain, capital, stats, day, row)
			_try_form_vanguard(world, domain, capital, stats, day, row, vanguard)
		if not vanguard.is_empty() and day % SETTLE_CHECK_INTERVAL_DAYS == 0:
			_tick_vanguard(world, vanguard, day, row)
		world.step(1)
		# 结算检测：先遣队成立后才会新增聚落；每天确认一次停止条件。
		if not vanguard.is_empty():
			var settlements := int(world.stats().get("player_settlements", 0))
			if settlements >= TARGET_SETTLEMENTS:
				row.days = day + 1
				break
		if day % 5 == 0 and int(world.stats().get("player_population", 0)) == 0:
			row.last_error = "player tribe wiped out at day %d" % (day + 1)
			break

	var stats_final: Dictionary = world.stats()
	row.settlements = int(stats_final.get("player_settlements", 0))
	row.pop = int(stats_final.get("player_population", 0))
	row.tech_count = int(stats_final.get("tech_count", 0))
	if int(row.days) < 0:
		row.days = int(stats_final.get("tick", MAX_DAYS))
		row.timed_out = int(row.settlements) < TARGET_SETTLEMENTS
	var detail: Dictionary = world.settlement_detail(int(capital.id))
	if not detail.is_empty():
		var stock: PackedInt32Array = detail.get("stock", PackedInt32Array())
		if stock.size() >= 1:
			row.grain = int(stock[0])
		if int(row.capital_pop_at_settle) == 0:
			row.capital_pop_at_settle = int(detail.get("population", 0))
	row.ok = int(row.settlements) >= TARGET_SETTLEMENTS
	if not bool(row.ok) and String(row.last_error).is_empty():
		row.last_error = "timed out after %d days with %d settlement(s)" % [
			int(row.days), int(row.settlements),
		]
	row.elapsed_ms = int(Time.get_ticks_msec() - started)
	world = null
	return row


func _player_tribe_id(snapshot: Dictionary) -> int:
	var tribes: PackedInt32Array = snapshot.get("tribes", PackedInt32Array())
	var index := 0
	while index + 6 < tribes.size():
		if tribes[index + 6] == 1:
			return int(tribes[index])
		index += 7
	return -1


func _find_capital(world: Object) -> Dictionary:
	var snapshot: Dictionary = world.snapshot()
	if snapshot.is_empty():
		return {}
	var player_tribe := _player_tribe_id(snapshot)
	if player_tribe <= 0:
		return {}
	var settlements: PackedInt32Array = snapshot.get("settlements", PackedInt32Array())
	var index := 0
	while index + 6 < settlements.size():
		if settlements[index + 1] == player_tribe and settlements[index + 6] == 1:
			return {
				"id": int(settlements[index]),
				"owner": player_tribe,
				"x": int(settlements[index + 2]),
				"y": int(settlements[index + 3]),
			}
		index += 7
	# 兜底：没有 is_capital 标记时取玩家第一座聚落。
	index = 0
	while index + 6 < settlements.size():
		if settlements[index + 1] == player_tribe:
			return {
				"id": int(settlements[index]),
				"owner": player_tribe,
				"x": int(settlements[index + 2]),
				"y": int(settlements[index + 3]),
			}
		index += 7
	return {}


## 每 10 天：劳动配比 + 发展倾向 + 科研。
func _apply_policy(world: Object, domain: int, capital: Dictionary, row: Dictionary) -> void:
	var labor_rc := int(world.submit_command(
		0, {"settlement": int(capital.id), "weights": PackedInt32Array(LABOR_WEIGHTS)}
	))
	var focus_rc := int(world.submit_command(5, {"focus": FOCUS_BY_DOMAIN[domain]}))
	if labor_rc != 0 or focus_rc != 0:
		row.last_error = "policy rc(labor=%d focus=%d): %s" % [
			labor_rc, focus_rc, String(world.last_error()),
		]
	_choose_research(world, domain, capital, row)


func _choose_research(world: Object, domain: int, capital: Dictionary, row: Dictionary) -> bool:
	var detail: Dictionary = world.settlement_detail(int(capital.id))
	if detail.is_empty():
		return false
	var techs: Array = _catalogs.get("techs", [])
	var tech_count := techs.size()
	if int(detail.get("researching", tech_count)) != tech_count:
		return false # 有在研项，不打断（单进度槽换目标会丢进度）
	var mask_lo := int(detail.get("tech_mask_lo", 0))
	# 1) 域优先表：前置未点亮时先点缺失前置（一层层回溯）。
	var priority: Array = TECH_PRIORITY[domain]
	for tech_name in priority:
		var tech := _catalog_index(techs, String(tech_name))
		if tech < 0 or _has_tech(mask_lo, tech):
			continue
		var target := _resolve_prereq(techs, mask_lo, tech)
		if target < 0:
			continue
		if int(world.submit_command(4, {"tech": target})) == 0:
			row.research_started = int(row.research_started) + 1
			return true
	# 2) 兜底：按目录顺序找第一个可研究的（「失败就换下一个可选」）。
	for item in techs:
		var tech := int(item.get("id", -1))
		if tech < 0 or _has_tech(mask_lo, tech):
			continue
		var target := _resolve_prereq(techs, mask_lo, tech)
		if target < 0:
			continue
		if int(world.submit_command(4, {"tech": target})) == 0:
			row.research_started = int(row.research_started) + 1
			return true
	return false


## 目标科技的前置没齐时，返回最深一层缺失前置；齐了返回目标本身；解析失败返回 -1。
func _resolve_prereq(techs: Array, mask_lo: int, tech_id: int) -> int:
	var target := tech_id
	for _depth in range(techs.size()):
		if target < 0 or target >= techs.size():
			return -1
		var prereqs: PackedInt32Array = techs[target].get("prereqs", PackedInt32Array())
		var missing := -1
		for prereq in prereqs:
			if not _has_tech(mask_lo, int(prereq)):
				missing = int(prereq)
				break
		if missing < 0:
			return target
		target = missing
	return -1


func _has_tech(mask_lo: int, tech_id: int) -> bool:
	if tech_id < 0 or tech_id >= 32:
		return false
	return ((mask_lo >> tech_id) & 1) == 1


## 每 20 天：按域优先级入队建造（复制上限 / 队列 / 资源 / 时代不够就跳过）。
func _try_build(
	world: Object, domain: int, capital: Dictionary, stats: Dictionary, day: int, row: Dictionary
) -> void:
	var detail: Dictionary = world.settlement_detail(int(capital.id))
	if detail.is_empty():
		return
	var queue: Array = detail.get("build_queue", [])
	if queue.size() >= 2:
		return
	var buildings: Array = _catalogs.get("buildings", [])
	var names: Array = BUILD_PRIORITY[domain]
	for name_variant in names:
		var name := String(name_variant)
		var building := _catalog_index(buildings, name)
		if building < 0:
			continue
		if _count_building(detail, building) >= int(BUILD_COPY_CAP.get(name, 1)):
			continue
		var rc := int(world.submit_command(1, {"settlement": int(capital.id), "building": building}))
		if rc == 0:
			row.builds_queued = int(row.builds_queued) + 1
			return
		# 失败（时代 / 资源不足）：跳过，换下一个可选建筑。


## 已建成 + 在造的同类建筑数（settlement_detail 的 improvements / build_queue）。
func _count_building(detail: Dictionary, building: int) -> int:
	var total := 0
	var improvements: PackedInt32Array = detail.get("improvements", PackedInt32Array())
	for value in improvements:
		if int(value) == building:
			total += 1
	var queue: Array = detail.get("build_queue", [])
	for order_variant in queue:
		var order: Dictionary = order_variant
		if int(order.get("building", -1)) == building and not bool(order.get("completed", false)):
			total += 1
	return total


## 每 20 天：满足条件就组建先遣队（成员 = 首都岗位表前 5 个活人）。
func _try_form_vanguard(
	world: Object, domain: int, capital: Dictionary, stats: Dictionary, day: int,
	row: Dictionary, vanguard: Dictionary
) -> void:
	if not vanguard.is_empty():
		return
	if int(stats.get("player_settlements", 0)) != 1:
		return
	var detail: Dictionary = world.settlement_detail(int(capital.id))
	if detail.is_empty():
		return
	if int(detail.get("population", 0)) < VANGUARD_MIN_POPULATION:
		return
	var mask_lo := int(detail.get("tech_mask_lo", 0))
	var wheelbarrow := _catalog_index(_catalogs.get("techs", []), "木轮推车")
	var dugout := _catalog_index(_catalogs.get("techs", []), "独木舟")
	if not _has_tech(mask_lo, wheelbarrow) and not _has_tech(mask_lo, dugout):
		return
	var stock: PackedInt32Array = detail.get("stock", PackedInt32Array())
	if stock.size() < 3:
		return
	if int(stock[0]) < VANGUARD_COST_GRAIN \
			or int(stock[1]) < VANGUARD_COST_WOOD \
			or int(stock[2]) < VANGUARD_COST_STONE:
		return
	var jobs: PackedInt32Array = detail.get("jobs", PackedInt32Array())
	var members := PackedInt32Array()
	var index := 0
	while index + 1 < jobs.size() and members.size() < 5:
		members.append(int(jobs[index]))
		index += 2
	if members.size() < 5:
		return
	var target: Vector2i = _pick_settle_target(world, int(capital.x), int(capital.y))
	if target.x < 0:
		return
	var rc := int(world.submit_command(7, {
		"origin": int(capital.id),
		"human_ids": members,
		"target_x": target.x,
		"target_y": target.y,
	}))
	if rc != 0:
		row.last_error = "FormVanguard rc=%d: %s" % [rc, String(world.last_error())]
		return
	row.vanguards_formed = int(row.vanguards_formed) + 1
	row.settle_target = "(%d,%d)" % [target.x, target.y]
	row.capital_pop_at_settle = int(detail.get("population", 0))
	var formed_id := _latest_active_vanguard_id(world)
	if formed_id <= 0:
		row.last_error = "FormVanguard accepted but no active vanguard found in snapshot"
		return
	vanguard.clear()
	vanguard.merge({
		"id": formed_id,
		"formed_day": day,
		"last_x": int(capital.x),
		"last_y": int(capital.y),
		"last_move_day": day,
		"retargeted": false,
	})


## 首都附近 SETTLE_RING_MIN..SETTLE_RING_MAX 格环带上的可通行陆地（跳过水域 / 已有聚落 / 地图边）。
func _pick_settle_target(world: Object, center_x: int, center_y: int) -> Vector2i:
	var snapshot: Dictionary = world.snapshot()
	if snapshot.is_empty():
		return Vector2i(-1, -1)
	var width := int(snapshot.get("width", 0))
	var height := int(snapshot.get("height", 0))
	var terrain: PackedInt32Array = snapshot.get("terrain", PackedInt32Array())
	var settlements: PackedInt32Array = snapshot.get("settlements", PackedInt32Array())
	if width <= 4 or height <= 4 or terrain.size() != width * height:
		return Vector2i(-1, -1)
	var occupied := {}
	var index := 0
	while index + 6 < settlements.size():
		occupied[Vector2i(int(settlements[index + 2]), int(settlements[index + 3]))] = true
		index += 7
	for radius in range(SETTLE_RING_MAX, SETTLE_RING_MIN - 1, -1):
		for dy in range(-radius, radius + 1):
			for dx in range(-radius, radius + 1):
				if maxi(absi(dx), absi(dy)) != radius:
					continue
				var x := center_x + dx
				var y := center_y + dy
				if x < 2 or y < 2 or x >= width - 2 or y >= height - 2:
					continue
				if terrain[y * width + x] == 0:
					continue # Biome::Water = 0（不可通行）
				if occupied.has(Vector2i(x, y)):
					continue
				return Vector2i(x, y)
	return Vector2i(-1, -1)


func _latest_active_vanguard_id(world: Object) -> int:
	var snapshot: Dictionary = world.snapshot()
	var vanguards: PackedInt32Array = snapshot.get("vanguards", PackedInt32Array())
	var best := 0
	var index := 0
	while index + 7 < vanguards.size():
		var alive := vanguards[index + 7] == 1
		var settled := vanguards[index + 6] == 1
		if alive and not settled and int(vanguards[index]) > best:
			best = int(vanguards[index])
		index += 8
	return best


## 每 3 天：先遣队抵达 → 定居；行军卡住 → 把目标改成当前格兜底，避免口粮耗尽。
func _tick_vanguard(world: Object, vanguard: Dictionary, day: int, row: Dictionary) -> void:
	var snapshot: Dictionary = world.snapshot()
	var vanguards: PackedInt32Array = snapshot.get("vanguards", PackedInt32Array())
	var wanted := int(vanguard.id)
	var index := 0
	while index + 7 < vanguards.size():
		var vid := int(vanguards[index])
		if vid == wanted:
			var x := int(vanguards[index + 1])
			var y := int(vanguards[index + 2])
			var arrived := vanguards[index + 5] == 1
			var settled := vanguards[index + 6] == 1
			var alive := vanguards[index + 7] == 1
			if not alive:
				row.last_error = "vanguard %d died in march at day %d" % [vid, day + 1]
				vanguard.clear()
				return
			if settled:
				vanguard.clear()
				return
			if arrived:
				var rc := int(world.submit_command(9, {"vanguard": vid}))
				if rc == 0:
					row.vanguards_settled = int(row.vanguards_settled) + 1
				elif rc != 0:
					row.last_error = "SettleVanguard rc=%d: %s" % [
						rc, String(world.last_error()),
					]
				return
			# 行军停滞检测：位置连续 VANGUARD_STALL_DAYS 天不变 → 改目标为当前格立即抵达。
			if x == int(vanguard.last_x) and y == int(vanguard.last_y):
				if day - int(vanguard.last_move_day) >= VANGUARD_STALL_DAYS \
						and not bool(vanguard.retargeted):
					var move_rc := int(world.submit_command(
						8, {"vanguard": vid, "target_x": x, "target_y": y}
					))
					if move_rc == 0:
						vanguard.retargeted = true
						row.settle_target = "(%d,%d) [stalled-retarget]" % [x, y]
			else:
				vanguard.last_x = x
				vanguard.last_y = y
				vanguard.last_move_day = day
			return
		index += 8
	# 快照里找不到：可能已被清理，清空追踪避免死等。
	vanguard.clear()


# --- 战斗段 -----------------------------------------------------------------

func _run_boss_battle(domain: int, seed: int) -> Dictionary:
	var row := {
		"domain": domain, "seed": seed, "configured": false, "created": false,
		"enemy_count": 0, "boss_species": -1, "boss_flag": false,
		"finished": false, "winner": -1, "turns": 0, "actions": 0,
		"win": false, "error": "",
	}
	var battle: Object = ClassDB.instantiate("DahuangBattle")
	if battle == null:
		row.error = "instantiate failed"
		return row
	if not bool(battle.configure_enemies(PackedInt32Array([BOSS_SPECIES_QIONGQI]))):
		row.error = "configure_enemies rejected: %s" % String(battle.last_error())
		return row
	row.configured = true
	if not bool(battle.create(seed, BATTLE_KIND_HUNT, BATTLE_SIZE_LARGE, domain)):
		row.error = "create failed: %s" % String(battle.last_error())
		return row
	row.created = true
	row.enemy_count = int(battle.enemy_count())
	# 校验敌方阵容确实是穷奇（证明 configure_enemies 真正生效，而不是默认阵容）。
	var unit_count := int(battle.unit_count())
	for index in range(unit_count):
		var info: Dictionary = battle.unit_info(index)
		if int(info.get("team", 0)) == 1:
			row.boss_species = int(info.get("species", -1))
			row.boss_flag = bool(info.get("is_boss", false))
			break
	if int(row.enemy_count) != 1 or int(row.boss_species) != BOSS_SPECIES_QIONGQI \
			or not bool(row.boss_flag):
		row.error = "enemy lineup mismatch (enemies=%d species=%d is_boss=%s)" % [
			int(row.enemy_count), int(row.boss_species), str(bool(row.boss_flag)),
		]
		return row
	row.actions = int(battle.auto_battle(BATTLE_ACTION_LIMIT))
	row.finished = bool(battle.finished())
	row.winner = int(battle.winner())
	row.turns = int(battle.turns())
	row.win = bool(row.finished) and int(row.winner) == 0
	battle = null
	return row


func _run_dungeon_battle(domain: int, seed: int) -> Dictionary:
	var row := {
		"domain": domain, "seed": seed, "created": false, "finished": false,
		"winner": -1, "turns": 0, "actions": 0, "win": false, "error": "",
	}
	var battle: Object = ClassDB.instantiate("DahuangBattle")
	if battle == null:
		row.error = "instantiate failed"
		return row
	if not bool(battle.create(seed, BATTLE_KIND_DUNGEON, BATTLE_SIZE_MEDIUM, domain)):
		row.error = "create failed: %s" % String(battle.last_error())
		return row
	row.created = true
	row.actions = int(battle.auto_battle(BATTLE_ACTION_LIMIT))
	row.finished = bool(battle.finished())
	row.winner = int(battle.winner())
	row.turns = int(battle.turns())
	row.win = bool(row.finished) and int(row.winner) == 0
	battle = null
	return row


# --- 汇总 / 报告 ------------------------------------------------------------

func _summarize(rows: Array, boss_rows: Array, dungeon_rows: Array) -> Dictionary:
	var settled := 0
	var boss_wins := 0
	var dungeon_wins := 0
	for row_variant in rows:
		var row: Dictionary = row_variant
		if int(row.settlements) >= TARGET_SETTLEMENTS:
			settled += 1
	for row_variant in boss_rows:
		var row: Dictionary = row_variant
		if bool(row.win):
			boss_wins += 1
	for row_variant in dungeon_rows:
		var row: Dictionary = row_variant
		if bool(row.win):
			dungeon_wins += 1
	return {
		"sub_settlements": settled,
		"boss_wins": boss_wins,
		"dungeon_wins": dungeon_wins,
	}


func _resolve_report_path() -> String:
	# res:// 是 game/；globalize 后可能带尾斜杠，先剥掉再上跳一层到仓库根目录。
	var game_dir := ProjectSettings.globalize_path("res://").rstrip("/\\")
	var repo_root := game_dir.get_base_dir()
	return repo_root.path_join("doc/chieftain/reports/p46_playthrough.md")


func _catalog_index(items: Array, name: String) -> int:
	for item_variant in items:
		var item: Dictionary = item_variant
		if String(item.get("name", "")) == name:
			return int(item.get("id", -1))
	return -1


func _write_report(
	rows: Array, boss_rows: Array, dungeon_rows: Array, summary: Dictionary
) -> void:
	var report_path := _report_path
	if report_path.is_empty():
		report_path = _resolve_report_path()
	var dir_path := report_path.get_base_dir()
	if not DirAccess.dir_exists_absolute(dir_path):
		DirAccess.make_dir_recursive_absolute(dir_path)
	var version := ""
	if _catalog_world != null:
		version = String(_catalog_world.core_version())
	var godot_version := String(Engine.get_version_info().get("string", ""))
	var now := Time.get_datetime_string_from_system(false, true)

	var lines: Array[String] = []
	lines.append("# P4.6 五域通关验收报告（端到端可玩性）")
	lines.append("")
	lines.append("- 日期：%s" % now)
	lines.append("- 引擎：Godot %s（headless）" % godot_version)
	lines.append("- 核心 / 桥接版本：%s" % version)
	lines.append("- 脚本：`game/scripts/playthrough_smoke.gd`（`extends SceneTree`，headless）")
	lines.append("- 开局口径：`create_with_setup(seed, domain, 1, 1, 15, [])`（小型氏族 / 标准难度 / 人口 15）")
	lines.append("- 时长上限：%d 天；达到 %d 座玩家聚落即停。" % [MAX_DAYS, TARGET_SETTLEMENTS])
	lines.append("")
	lines.append("## 1. 世界运营：五域分聚落")
	lines.append("")
	lines.append("| 域 | seed | 分聚落天数 | 玩家聚落 | 人口 | 首都粮 | 科技 | 入队建筑 | 科研启动 | 先遣队(组建/定居) | 结果 |")
	lines.append("| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |")
	for row_variant in rows:
		var row: Dictionary = row_variant
		lines.append("| %s | %d | %d | %d | %d | %d | %d | %d | %d | %d/%d | %s |" % [
			String(row.domain_name), int(row.seed), int(row.days), int(row.settlements),
			int(row.pop), int(row.grain), int(row.tech_count), int(row.builds_queued),
			int(row.research_started), int(row.vanguards_formed), int(row.vanguards_settled),
			"PASS" if bool(row.ok) else "FAIL",
		])
	lines.append("")
	lines.append("- 汇总：%d/%d 域在 %d 天内达到 >= %d 座玩家聚落。" % [
		int(summary.sub_settlements), DOMAIN_COUNT, MAX_DAYS, TARGET_SETTLEMENTS,
	])
	lines.append("- 策略口径：只调 `submit_command` 的 13 条首领指令（SetLaborPolicy/SetFocus/SetResearch/")
	lines.append("  QueueBuild/FormVanguard/SettleVanguard/MoveVanguard）；目标是首都 8 格内的可通行陆地。")
	lines.append("")
	lines.append("## 2. 妖王围猎（configure_enemies 指定穷奇）")
	lines.append("")
	lines.append("| 域 | seed | configure_enemies | 敌方数 | 敌方物种 | is_boss | finished | winner | turns | actions | 结果 |")
	lines.append("| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |")
	for row_variant in boss_rows:
		var row: Dictionary = row_variant
		lines.append("| %s | %d | %s | %d | %s | %s | %s | %d | %d | %d | %s |" % [
			DOMAIN_NAMES[int(row.domain)], int(row.seed),
			"OK" if bool(row.configured) else "FAIL", int(row.enemy_count),
			"%d %s" % [int(row.boss_species), "穷奇" if int(row.boss_species) == BOSS_SPECIES_QIONGQI else "?"],
			str(bool(row.boss_flag)), str(bool(row.finished)), int(row.winner),
			int(row.turns), int(row.actions), "WIN" if bool(row.win) else "LOSS/未结束",
		])
	lines.append("")
	lines.append("- 妖王胜场：%d/%d（`DahuangBattle.create(seed, Hunt=0, Large=2, domain)` + `auto_battle(%d)`）。" % [
		int(summary.boss_wins), DOMAIN_COUNT, BATTLE_ACTION_LIMIT,
	])
	lines.append("")
	lines.append("## 3. 副本战斗")
	lines.append("")
	lines.append("| 域 | seed | finished | winner | turns | actions | 结果 |")
	lines.append("| --- | --- | --- | --- | --- | --- | --- |")
	for row_variant in dungeon_rows:
		var row: Dictionary = row_variant
		lines.append("| %s | %d | %s | %d | %d | %d | %s |" % [
			DOMAIN_NAMES[int(row.domain)], int(row.seed), str(bool(row.finished)),
			int(row.winner), int(row.turns), int(row.actions),
			"WIN" if bool(row.win) else "LOSS/未结束",
		])
	lines.append("")
	lines.append("- 副本胜场：%d/%d（`create(seed, Dungeon=1, Medium=1, domain)`）。" % [
		int(summary.dungeon_wins), DOMAIN_COUNT,
	])
	lines.append("")
	lines.append("## 4. 结论")
	lines.append("")
	lines.append("- 五域分聚落：%d/%d %s" % [
		int(summary.sub_settlements), DOMAIN_COUNT,
		"PASS" if int(summary.sub_settlements) == DOMAIN_COUNT else "FAIL",
	])
	lines.append("- 妖王围猎胜场：%d/%d（断言 >= %d/5）%s" % [
		int(summary.boss_wins), DOMAIN_COUNT, HALF_WIN_THRESHOLD,
		"PASS" if int(summary.boss_wins) >= HALF_WIN_THRESHOLD else "FAIL",
	])
	lines.append("- 副本胜场：%d/%d（断言 >= %d/5）%s" % [
		int(summary.dungeon_wins), DOMAIN_COUNT, HALF_WIN_THRESHOLD,
		"PASS" if int(summary.dungeon_wins) >= HALF_WIN_THRESHOLD else "FAIL",
	])
	lines.append("- 命令面：全部世界操作用 `DahuangWorld.submit_command` 的 13 条首领指令完成，")
	lines.append("  未出现任何「启迪 / 天道权柄」入口（A9 口径）。")
	lines.append("")
	lines.append("## 5. 已知边界（不伪造结论）")
	lines.append("")
	lines.append("1. **沙盒战斗不回写世界（Q35）**：妖王围猎 / 副本走 `DahuangBattle` 独立沙盒，")
	lines.append("   与 P2.8 世界内自动结算（`sim::resolve_tactical_battle`）是平行路径；本报告的战斗结果")
	lines.append("   只证明战斗核在五域任何战场上都能完整跑完一局，不回写世界资源 / 人口 / 战果。")
	lines.append("2. **Q38 锻造指令缺失**：`submit_command` 仍为 13 条，核心没有 `ForgeItem` kind；")
	lines.append("   P4.3 炼器坊维持「12 配方条件预览 + 可否锻造判定」，本阶段未评估新增 kind 13")
	lines.append("   （会改 `core/include/sim/**` 冻结头，不在 P4.6 改动边界内）。")
	lines.append("3. **A2 口径不含火种流亡者**：`Scale::EmberExiles`（3~5 人）无法跨过先遣队 15 人门槛，")
	lines.append("   本验收固定「小型氏族 / 人口 15」，与 P1.9 的 A2 分聚落统计口径一致（Q27）。")
	lines.append("4. **个体沙盒战的僵持**：`auto_battle(%d)` 在个别 seed/域可能到达动作上限仍未分胜负" % BATTLE_ACTION_LIMIT)
	lines.append("   （winner = -1），本报告按「未胜利」如实记录；世界内围猎由 P2.8 的回合上限判负，不受影响。")
	lines.append("5. **先遣队行军兜底**：若先遣队被水/地形卡住超过 %d 天，策略用 `MoveVanguard`" % VANGUARD_STALL_DAYS)
	lines.append("   把目标改成当前格使其抵达后立即定居（仍是 13 条公开指令之内，不碰内部状态）。")
	lines.append("")

	var text := "\n".join(lines)
	var file := FileAccess.open(report_path, FileAccess.WRITE)
	if file == null:
		_fail(30, "cannot write report %s (FileAccess error %d)" % [
			report_path, FileAccess.get_open_error(),
		])
		return
	file.store_string(text)
	file.close()
	print("PLAYTHROUGH_REPORT_OK path=%s lines=%d" % [report_path, lines.size()])
