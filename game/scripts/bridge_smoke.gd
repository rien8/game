extends SceneTree
## P3.1 GDExtension 世界桥最小冒烟脚本（P3.3 会替换成正式 headless_smoke.gd）。
##
## 覆盖：DahuangWorld 类注册 / create() / step(30) / stats() / snapshot() / events() / state_hash()。
## 运行：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game --script res://scripts/bridge_smoke.gd
## 成功时打印一行 BRIDGE_SMOKE_OK 并以 0 退出；任何断言失败走 BRIDGE_SMOKE_FAIL + 非零退出码。

const SEED := 12345
const DOMAIN_FERTILE_PLAINS := 0
const SCALE_SMALL_CLAN := 1
const DIFFICULTY_STANDARD := 1
const STEP_DAYS := 30


func _init() -> void:
	if not ClassDB.class_exists("DahuangWorld"):
		printerr("BRIDGE_SMOKE_FAIL: DahuangWorld class not registered (GDExtension not loaded?)")
		quit(1)
		return

	var world: Object = ClassDB.instantiate("DahuangWorld")
	if world == null:
		printerr("BRIDGE_SMOKE_FAIL: ClassDB.instantiate(\"DahuangWorld\") returned null")
		quit(2)
		return

	if not world.core_version().begins_with("dahuang-bridge/"):
		printerr("BRIDGE_SMOKE_FAIL: unexpected core_version: ", world.core_version())
		quit(3)
		return

	if not world.create(SEED, DOMAIN_FERTILE_PLAINS, SCALE_SMALL_CLAN, DIFFICULTY_STANDARD):
		printerr("BRIDGE_SMOKE_FAIL: create failed: ", world.last_error())
		quit(4)
		return

	if world.create(SEED, 9, 0, 0):
		printerr("BRIDGE_SMOKE_FAIL: create accepted out-of-range domain")
		quit(5)
		return
	if world.last_error().is_empty():
		printerr("BRIDGE_SMOKE_FAIL: last_error not set after rejected create")
		quit(6)
		return
	# 非法 create 会清空世界，重新建一次用于推进。
	if not world.create(SEED, DOMAIN_FERTILE_PLAINS, SCALE_SMALL_CLAN, DIFFICULTY_STANDARD):
		printerr("BRIDGE_SMOKE_FAIL: recreate failed: ", world.last_error())
		quit(7)
		return

	var advanced: int = world.step(STEP_DAYS)
	if advanced != STEP_DAYS:
		printerr("BRIDGE_SMOKE_FAIL: step returned ", advanced, " expected ", STEP_DAYS)
		quit(8)
		return

	var stats: Dictionary = world.stats()
	var snapshot: Dictionary = world.snapshot()
	var events: Array = world.events()
	var hash_value: int = world.state_hash()

	var humans: int = int(stats.get("humans", 0))
	var tick: int = int(stats.get("tick", -1))
	var width: int = int(snapshot.get("width", 0))
	var height: int = int(snapshot.get("height", 0))
	var human_count: int = int(snapshot.get("human_count", 0))
	var terrain: PackedInt32Array = snapshot.get("terrain", PackedInt32Array())
	var humans_data: PackedInt32Array = snapshot.get("humans", PackedInt32Array())

	if humans <= 0:
		printerr("BRIDGE_SMOKE_FAIL: humans <= 0 after 30 days")
		quit(9)
		return
	if hash_value == 0:
		printerr("BRIDGE_SMOKE_FAIL: state_hash == 0")
		quit(10)
		return
	if width <= 0 or height <= 0:
		printerr("BRIDGE_SMOKE_FAIL: map size <= 0: ", width, "x", height)
		quit(11)
		return
	if tick != advanced:
		printerr("BRIDGE_SMOKE_FAIL: stats.tick=", tick, " expected ", advanced)
		quit(12)
		return
	if terrain.size() != width * height:
		printerr("BRIDGE_SMOKE_FAIL: terrain.size()=", terrain.size(), " expected ", width * height)
		quit(13)
		return
	if human_count <= 0 or humans_data.size() != human_count * 5:
		printerr("BRIDGE_SMOKE_FAIL: humans packed array size mismatch: count=", human_count,
			" size=", humans_data.size())
		quit(14)
		return
	if not (events is Array) or not (snapshot is Dictionary):
		printerr("BRIDGE_SMOKE_FAIL: events()/snapshot() returned unexpected Variant types")
		quit(15)
		return

	if not stats.has("year") or not stats.has("max_generation") or not stats.has("faith_total") or not stats.has("faith_player"):
		printerr("BRIDGE_SMOKE_FAIL: stats missing Phase 1/2 fields (year/max_generation/faith)")
		quit(16)
		return
	var world_stats: Dictionary = world.get_world_stats()
	if int(world_stats.get("tick", -1)) != tick:
		printerr("BRIDGE_SMOKE_FAIL: get_world_stats() tick mismatch")
		quit(17)
		return
	var overlay: PackedByteArray = world.get_map_overlay_bytes()
	if overlay.size() != width * height * 4:
		printerr("BRIDGE_SMOKE_FAIL: get_map_overlay_bytes() size=", overlay.size(), " expected ", width * height * 4)
		quit(18)
		return
	var render_buf: PackedFloat32Array = world.get_entity_render_data()
	if render_buf.size() <= 0 or render_buf.size() % 4 != 0:
		printerr("BRIDGE_SMOKE_FAIL: get_entity_render_data() invalid size=", render_buf.size())
		quit(19)
		return
	var hit: Dictionary = world.query_entity_or_tribe_at(0.0, 0.0)
	if not hit.has("kind"):
		printerr("BRIDGE_SMOKE_FAIL: query_entity_or_tribe_at() missing kind")
		quit(20)
		return
	if not world.set_tribe_focus(1, 0):
		printerr("BRIDGE_SMOKE_FAIL: set_tribe_focus(1, 0) failed: ", world.last_error())
		quit(21)
		return
	var logs: Array = world.pop_event_logs()
	if not (logs is Array):
		printerr("BRIDGE_SMOKE_FAIL: pop_event_logs() did not return Array")
		quit(22)
		return

	print("BRIDGE_SMOKE_OK tick=%d humans=%d state_hash=%d width=%d height=%d events=%d render_floats=%d" % [
		tick, humans, hash_value, width, height, events.size(), render_buf.size()
	])
	quit(0)
