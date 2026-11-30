extends SceneTree
## P4.4 天罚 / 聚灵表现 + 编年史播报 headless 冒烟。
##
## 覆盖：
##   1) DahuangWorld.create_with_setup(5150, 3, 2, 1, 35, []) → world_map.tscn 实例化 → setup；
##   2) 合成聚灵事件链（QiSurgeWarned / Burst / Faded）经
##      map_view.set_overlay_events() → MapRenderer → FxLayer 转发：
##      active_count("surge") 1 → 1 → 渐出后 0，打印 FX_SURGE_OK；
##   3) 合成天罚事件链（TribulationBegun / Struck / Resolved）：
##      劫云 / 落雷出现后消失；Struck 的 pos=(0,0) 哨兵回落到 Begun 记录的锚点；
##      同时断言喂入前后 snapshot() 的人族 / 异兽位置逐字节一致 → A5_VISUAL_OK；
##   4) 真实事件：world.step(90)（覆盖至少一次聚灵）；因为 WorldSim 事件日志每 tick
##      清空（core/src/sim/world_sim.cpp step_once 开头 m_events.clear()），一次
##      step(90) 只剩最后一天事件，所以另建同参数 replay world 逐日推进 90 天采集
##      真实事件批次，按 world_shell 的方式逐批喂给 map_view.set_overlay_events()，
##      断言真实聚灵事件确实驱动了 FX（last_event_count > 0）→ FX_REAL_OK；
##   5) 释放节点 → LEAK_CHECK_OK / FX_SMOKE_OK，quit(0)。
##
## 运行：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game \
##       --script res://scripts/fx_smoke.gd
## 失败打印 FX_SMOKE_FAIL[n]: ... 并 quit(1)。

const SEED := 5150
const DOMAIN := 3
const SCALE := 2
const DIFFICULTY := 1
const POPULATION := 35
const STEP_DAYS := 90
const TILE_PX := 8.0
const POS_EPSILON := 0.01
const WATCHDOG_SECONDS := 90.0

const EVENT_QI_SURGE_WARNED := 1
const EVENT_QI_SURGE_BURST := 2
const EVENT_QI_SURGE_FADED := 3
const EVENT_TRIBULATION_BEGUN := 4
const EVENT_TRIBULATION_STRUCK := 5
const EVENT_TRIBULATION_RESOLVED := 6

# 合成天罚事件的目标标识（与真实 sim 一样用 primary_kind/index 关联 Begun/Struck/Resolved）。
const HUMAN_KIND := 1
const TARGET_INDEX := 42

var _checks := 0


func _init() -> void:
	_run()
	_watchdog()


func _watchdog() -> void:
	await create_timer(WATCHDOG_SECONDS).timeout
	printerr("FX_SMOKE_FAIL[99]: watchdog timeout after %.0fs" % WATCHDOG_SECONDS)
	quit(1)


func _fail(code: int, message: String) -> bool:
	printerr("FX_SMOKE_FAIL[%d]: %s" % [code, message])
	quit(1)
	return false


func _check(condition: bool, code: int, message: String) -> bool:
	if condition:
		_checks += 1
		return true
	return _fail(code, message)


func _make_world():
	if not ClassDB.class_exists("DahuangWorld"):
		return null
	var world = ClassDB.instantiate("DahuangWorld")
	if world == null:
		return null
	if not bool(world.create_with_setup(
		SEED, DOMAIN, SCALE, DIFFICULTY, POPULATION, PackedInt32Array()
	)):
		return null
	return world


func _make_event(
	kind: int,
	tick: int,
	pos_x: int,
	pos_y: int,
	primary_kind: int = 0,
	primary_index: int = 0,
	value: int = 0,
	aux: int = 0
) -> Dictionary:
	return {
		"kind": kind,
		"tick": tick,
		"primary_kind": primary_kind,
		"primary_index": primary_index,
		"pos_x": pos_x,
		"pos_y": pos_y,
		"tribe": 0,
		"settlement": 0,
		"value": value,
		"aux": aux,
	}


func _alive_count(packed: PackedInt32Array, stride: int, alive_index: int) -> int:
	var alive := 0
	for index in range(0, packed.size(), stride):
		if packed[index + alive_index] == 1:
			alive += 1
	return alive


func _tile_center_px(tile_x: int, tile_y: int) -> Vector2:
	return Vector2((float(tile_x) + 0.5) * TILE_PX, (float(tile_y) + 0.5) * TILE_PX)


func _run() -> void:
	var world = _make_world()
	if not _check(world != null, 1, "DahuangWorld create_with_setup(%d,...) failed" % SEED):
		return

	var map_scene: PackedScene = load("res://scenes/world_map.tscn")
	if not _check(map_scene != null, 2, "load(res://scenes/world_map.tscn) failed"):
		return
	var map_view = map_scene.instantiate()
	if not _check(map_view != null, 3, "world_map.tscn instantiate failed"):
		return
	root.add_child(map_view)
	await process_frame

	var setup_info: Dictionary = map_view.setup(world)
	await process_frame
	var fx = map_view.fx_root()
	if not _check(fx != null, 4, "map_view.fx_root() is null"):
		return
	if not _check(fx.camera() == map_view.get_camera(), 5,
			"fx.camera() != map_view.get_camera()"):
		return
	if not _check(int(setup_info.get("humans", -1)) >= 0, 6, "setup info missing humans"):
		return

	var focus: Vector2 = map_view.get_player_focus_tile()
	var surge_x := clampi(int(focus.x) + 3, 1, 190)
	var surge_y := clampi(int(focus.y) + 1, 1, 190)

	# ------------------------------------------------------------------
	# 1) 合成聚灵事件链：Warned → Burst → Faded（经 MapRenderer 转发）
	# ------------------------------------------------------------------
	fx.clear_all()
	var surge_events: Array = [
		_make_event(EVENT_QI_SURGE_WARNED, 40, surge_x, surge_y, 0, 0, 3),
		_make_event(EVENT_QI_SURGE_BURST, 47, surge_x, surge_y, 0, 0, 3),
		_make_event(EVENT_QI_SURGE_FADED, 53, surge_x, surge_y, 0, 0, 3),
	]
	map_view.set_overlay_events([surge_events[0]])
	if not _check(fx.active_count("surge") == 1, 10,
			"after QiSurgeWarned active_count(surge)=%d expected 1"
				% fx.active_count("surge")):
		return
	var warned_pos: Vector2 = fx.surge_positions()[0]
	if not _check(warned_pos.distance_to(_tile_center_px(surge_x, surge_y)) <= POS_EPSILON, 11,
			"surge pos=%s expected event pos=%s"
				% [str(warned_pos), str(_tile_center_px(surge_x, surge_y))]):
		return
	map_view.set_overlay_events([surge_events[1]])
	if not _check(fx.active_count("surge") == 1, 12,
			"after QiSurgeBurst active_count(surge)=%d expected 1 (same node reused)"
				% fx.active_count("surge")):
		return
	map_view.set_overlay_events([surge_events[2]])
	await create_timer(0.35).timeout
	var mid_fade: int = int(fx.active_count("surge"))
	if not _check(mid_fade == 1, 13,
			"surge should still be fading at 0.35s, active_count=%d" % mid_fade):
		return
	await create_timer(0.9).timeout
	if not _check(fx.active_count("surge") == 0, 14,
			"after QiSurgeFaded active_count(surge)=%d expected 0"
				% fx.active_count("surge")):
		return
	print("FX_SURGE_OK warned=1 burst=1 fade_mid=%d fade_end=%d pos=(%.1f,%.1f) reused=true" % [
		mid_fade, fx.active_count("surge"), warned_pos.x, warned_pos.y,
	])

	# ------------------------------------------------------------------
	# 2) 合成天罚事件链 + A5 视觉不误伤
	# ------------------------------------------------------------------
	var snapshot_before: Dictionary = world.snapshot()
	var humans_before: PackedInt32Array = snapshot_before.get("humans", PackedInt32Array())
	var beasts_before: PackedInt32Array = snapshot_before.get("beasts", PackedInt32Array())
	var hash_before := int(world.stats().get("state_hash", 0))
	var tick_before := int(world.stats().get("tick", -1))

	var trib_x := clampi(int(focus.x) - 3, 1, 190)
	var trib_y := clampi(int(focus.y) + 3, 1, 190)
	var trib_pos := _tile_center_px(trib_x, trib_y)

	fx.clear_all()
	map_view.set_overlay_events([
		_make_event(EVENT_TRIBULATION_BEGUN, 60, trib_x, trib_y, HUMAN_KIND, TARGET_INDEX, 2, 0),
	])
	if not _check(fx.active_count("tribulation") == 1, 20,
			"after TribulationBegun active_count(tribulation)=%d expected 1"
				% fx.active_count("tribulation")):
		return
	var cloud_pos: Vector2 = fx.tribulation_positions()[0]
	if not _check(cloud_pos.distance_to(trib_pos) <= POS_EPSILON, 21,
			"tribulation cloud pos=%s expected event pos=%s" % [str(cloud_pos), str(trib_pos)]):
		return

	# Struck 的 pos=(0,0) 是真实 sim 的哨兵（见 world_sim.cpp step_heaven），
	# FX 必须回落到 Begun 记录的锚点，绝不读实体位置。
	map_view.set_overlay_events([
		_make_event(EVENT_TRIBULATION_STRUCK, 67, 0, 0, HUMAN_KIND, TARGET_INDEX, 120, 0),
	])
	if not _check(fx.active_count("bolt") == 1, 22,
			"after TribulationStruck active_count(bolt)=%d expected 1"
				% fx.active_count("bolt")):
		return
	var bolt_pos: Vector2 = fx.bolt_positions()[0]
	if not _check(bolt_pos.distance_to(trib_pos) <= POS_EPSILON, 23,
			"bolt pos=%s expected tribulation anchor=%s (never entity pos)"
				% [str(bolt_pos), str(trib_pos)]):
		return

	# 显式 pos 的 Struck：可叠加第二道，仍只落在事件 pos。
	var strike_x := clampi(trib_x + 2, 1, 190)
	map_view.set_overlay_events([
		_make_event(EVENT_TRIBULATION_STRUCK, 67, strike_x, trib_y, 2, 7, 66, 0),
	])
	if not _check(fx.active_count("bolt") == 2, 24,
			"stacked bolts=%d expected 2" % fx.active_count("bolt")):
		return
	var explicit_pos: Vector2 = fx.bolt_positions()[1]
	if not _check(explicit_pos.distance_to(_tile_center_px(strike_x, trib_y)) <= POS_EPSILON, 25,
			"explicit-pos bolt=%s expected event pos=%s"
				% [str(explicit_pos), str(_tile_center_px(strike_x, trib_y))]):
		return

	await create_timer(0.55).timeout
	if not _check(fx.active_count("bolt") == 0, 26,
			"bolts should vanish after %.2fs, active_count(bolt)=%d"
				% [0.25, fx.active_count("bolt")]):
		return

	map_view.set_overlay_events([
		_make_event(EVENT_TRIBULATION_RESOLVED, 74, 0, 0, HUMAN_KIND, TARGET_INDEX, 1, 90),
	])
	await create_timer(0.4).timeout
	var trib_mid: int = int(fx.active_count("tribulation"))
	if not _check(trib_mid == 1, 27,
			"tribulation cloud should fade out, active_count=%d at 0.4s" % trib_mid):
		return
	await create_timer(1.2).timeout
	if not _check(fx.active_count("tribulation") == 0, 28,
			"after TribulationResolved active_count(tribulation)=%d expected 0"
				% fx.active_count("tribulation")):
		return

	# A5：喂入天罚事件前后，world.snapshot() 的人族 / 异兽位置必须逐条相同。
	var snapshot_after: Dictionary = world.snapshot()
	var humans_after: PackedInt32Array = snapshot_after.get("humans", PackedInt32Array())
	var beasts_after: PackedInt32Array = snapshot_after.get("beasts", PackedInt32Array())
	var hash_after := int(world.stats().get("state_hash", 0))
	var tick_after := int(world.stats().get("tick", -1))
	if not _check(humans_before == humans_after, 29,
			"A5: humans snapshot changed after feeding tribulation events"):
		return
	if not _check(beasts_before == beasts_after, 30,
			"A5: beasts snapshot changed after feeding tribulation events"):
		return
	if not _check(hash_before == hash_after and tick_before == tick_after, 31,
			"A5: state_hash/tick changed after feeding tribulation events"):
		return
	print("FX_TRIBULATION_OK cloud=1 bolts=2 bolt_anchor=(%.1f,%.1f) explicit=(%.1f,%.1f) cloud_end=%d" % [
		bolt_pos.x, bolt_pos.y, explicit_pos.x, explicit_pos.y, fx.active_count("tribulation"),
	])
	print("A5_VISUAL_OK snapshot_identical=true humans=%d beasts=%d tick=%d state_hash=%d" % [
		_alive_count(humans_after, 5, 4), _alive_count(beasts_after, 7, 6),
		tick_after, hash_after,
	])

	# ------------------------------------------------------------------
	# 3) 真实事件：step(90) 覆盖聚灵；逐日 replay 采集真实事件并喂给 FX
	# ------------------------------------------------------------------
	var advanced: int = int(world.step(STEP_DAYS))
	if not _check(advanced == STEP_DAYS, 40,
			"world.step(%d) returned %d" % [STEP_DAYS, advanced]):
		return
	var step90_events := int(world.events().size())

	var replay = _make_world()
	if not _check(replay != null, 41, "replay world create_with_setup failed"):
		return
	var batches: Array = []
	var real_surge_events := 0
	var real_event_total := 0
	for day in range(STEP_DAYS):
		var stepped: int = int(replay.step(1))
		if stepped != 1:
			_fail(42, "replay.step(1) returned %d at day %d" % [stepped, day])
			return
		var batch: Array = replay.events()
		if batch.is_empty():
			continue
		batches.append(batch)
		real_event_total += batch.size()
		for raw in batch:
			if raw is Dictionary:
				var kind := int((raw as Dictionary).get("kind", 0))
				if kind == EVENT_QI_SURGE_WARNED or kind == EVENT_QI_SURGE_BURST \
						or kind == EVENT_QI_SURGE_FADED:
					real_surge_events += 1
	if not _check(real_surge_events > 0, 43,
			"replay 90 days produced 0 QiSurge events (expected >=1)"):
		return

	# 按 world_shell 的方式逐批转发（同一通道：MapRenderer → FxLayer）。
	fx.clear_all()
	var max_active_surge := 0
	for batch in batches:
		map_view.set_overlay_events(batch)
		max_active_surge = maxi(max_active_surge, fx.active_count("surge"))
	var last_event_count: int = fx.last_event_count()
	if not _check(last_event_count > 0, 44,
			"real events forwarded but fx.last_event_count=%d" % last_event_count):
		return
	if not _check(int(fx.stats().get("surge_events", 0)) >= real_surge_events, 45,
			"fx surge_events=%d < real surge events=%d"
				% [int(fx.stats().get("surge_events", 0)), real_surge_events]):
		return
	if not _check(max_active_surge > 0, 46,
			"real QiSurge events reached FX but no active surge ever appeared"):
		return
	print("FX_REAL_OK step90_events=%d replay_batches=%d surges=%d events=%d last_event_count=%d max_active_surge=%d" % [
		step90_events, batches.size(), real_surge_events, real_event_total,
		last_event_count, max_active_surge,
	])

	# ------------------------------------------------------------------
	# 4) 释放 / 泄漏检查
	# ------------------------------------------------------------------
	fx.clear_all()
	await process_frame
	if not _check(fx.active_count("all") == 0, 50,
			"clear_all() left %d active effects" % fx.active_count("all")):
		return
	root.remove_child(map_view)
	map_view.free()
	map_view = null
	fx = null
	world = null
	replay = null
	await process_frame
	print("LEAK_CHECK_OK checks=%d" % _checks)
	print("FX_SMOKE_OK checks=%d seed=%d" % [_checks, SEED])
	quit(0)
