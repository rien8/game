extends SceneTree
## P4.2 大地图渲染 headless 冒烟（不渲染像素，只验证数据 → 纹理 / MultiMesh / 相机）。
##
## 覆盖：
##   1) DahuangWorld.create_with_setup(31337, 3, 2, 1, 30, []) → world_map.tscn 实例化；
##   2) map_view.setup(world) + refresh()：地块纹理 192×192、QI/blight 场图、
##      人族 / 异兽 MultiMesh instance_count == snapshot 存活数、领土多边形数 == 聚落数、
##      迷雾纹理 192×192、相机夹取后落在玩家聚落（首都）上；
##   3) step(365) 后 refresh()：耗时 ≤ 50ms，且 MultiMesh 计数随快照更新；
##   4) 释放节点，打印 LEAK_CHECK_OK。
##
## 运行：
##   godot\Godot_v4.7.2-stable_win64_console.exe --headless --path game \
##       --script res://scripts/map_render_smoke.gd
## 成功打印 MAP_RENDER_OK / MAP_REFRESH_OK / LEAK_CHECK_OK 并 quit(0)。
## 失败打印 MAP_RENDER_FAIL[n]: ... 并 quit(1)。

const SEED := 31337
const DOMAIN := 3 # Domain::SpiritVein
const SCALE := 2 # Scale::MediumTribe
const DIFFICULTY := 1 # Difficulty::Standard
const POPULATION := 30
const STEP_DAYS := 365
const EXPECTED_MAP_SIZE := 192
const REFRESH_BUDGET_MS := 50.0
const CAMERA_EPSILON_PX := 1.5
const WATCHDOG_SECONDS := 60.0

var _checks := 0


func _init() -> void:
	_run()
	_watchdog()


## 防止脚本内运行时错误让 SceneTree 永远等不到 quit()。
func _watchdog() -> void:
	await create_timer(WATCHDOG_SECONDS).timeout
	printerr("MAP_RENDER_FAIL[99]: watchdog timeout after %.0fs" % WATCHDOG_SECONDS)
	quit(1)


func _fail(code: int, message: String) -> bool:
	printerr("MAP_RENDER_FAIL[%d]: %s" % [code, message])
	quit(1)
	return false


func _check(condition: bool, code: int, message: String) -> bool:
	if condition:
		_checks += 1
		return true
	return _fail(code, message)


func _alive_count(packed: PackedInt32Array, stride: int, alive_index: int) -> int:
	var alive := 0
	for index in range(0, packed.size(), stride):
		if packed[index + alive_index] == 1:
			alive += 1
	return alive


func _run() -> void:
	if not ClassDB.class_exists("DahuangWorld"):
		_fail(1, "DahuangWorld class not registered (GDExtension not loaded?)")
		return

	var world = ClassDB.instantiate("DahuangWorld")
	if not _check(world != null, 2, "ClassDB.instantiate(\"DahuangWorld\") returned null"):
		return
	if not _check(
		bool(world.create_with_setup(SEED, DOMAIN, SCALE, DIFFICULTY, POPULATION, PackedInt32Array())),
		3,
		"create_with_setup(%d, %d, %d, %d, %d) failed: %s"
			% [SEED, DOMAIN, SCALE, DIFFICULTY, POPULATION, String(world.last_error())]
	):
		return

	var map_scene: PackedScene = load("res://scenes/world_map.tscn")
	if not _check(map_scene != null, 4, "load(\"res://scenes/world_map.tscn\") returned null"):
		return
	var map_view = map_scene.instantiate()
	if not _check(map_view != null, 5, "world_map.tscn instantiate failed"):
		return
	root.add_child(map_view)
	await process_frame

	# --- setup + refresh（计时） -------------------------------------------------
	var t0 := Time.get_ticks_usec()
	var setup_info: Dictionary = map_view.setup(world)
	var first_refresh: Dictionary = map_view.refresh()
	var setup_refresh_ms := float(Time.get_ticks_usec() - t0) / 1000.0
	await process_frame

	var snapshot: Dictionary = world.snapshot()
	var width := int(snapshot.get("width", 0))
	var height := int(snapshot.get("height", 0))
	var settlement_count := int(snapshot.get("settlement_count", 0))
	var terrain: PackedInt32Array = snapshot.get("terrain", PackedInt32Array())
	var humans: PackedInt32Array = snapshot.get("humans", PackedInt32Array())
	var beasts: PackedInt32Array = snapshot.get("beasts", PackedInt32Array())
	var alive_humans := _alive_count(humans, 5, 4)
	var alive_beasts := _alive_count(beasts, 7, 6)

	if not _check(width == EXPECTED_MAP_SIZE and height == EXPECTED_MAP_SIZE, 10,
			"snapshot map size=%dx%d expected %dx%d" % [
				width, height, EXPECTED_MAP_SIZE, EXPECTED_MAP_SIZE]):
		return
	if not _check(terrain.size() == width * height, 11,
			"terrain.size()=%d expected %d" % [terrain.size(), width * height]):
		return

	# 地块纹理 192×192。
	var ground_texture: Texture2D = map_view.get_ground_texture()
	if not _check(ground_texture != null, 12, "ground texture is null"):
		return
	if not _check(
		ground_texture.get_width() == EXPECTED_MAP_SIZE
			and ground_texture.get_height() == EXPECTED_MAP_SIZE,
		13,
		"ground texture size=%dx%d expected %dx%d" % [
			ground_texture.get_width(), ground_texture.get_height(),
			EXPECTED_MAP_SIZE, EXPECTED_MAP_SIZE]
	):
		return
	var field_texture: Texture2D = map_view.get_field_texture()
	if not _check(
		field_texture != null
			and field_texture.get_width() == EXPECTED_MAP_SIZE
			and field_texture.get_height() == EXPECTED_MAP_SIZE,
		14,
		"qi/blight field texture missing or wrong size"
	):
		return

	# 实体 MultiMesh 计数 == 快照存活数。
	var human_multimesh: MultiMesh = map_view.get_human_multimesh()
	var beast_multimesh: MultiMesh = map_view.get_beast_multimesh()
	if not _check(human_multimesh != null and beast_multimesh != null, 15,
			"entity MultiMesh missing"):
		return
	if not _check(human_multimesh.instance_count == alive_humans, 16,
			"human instance_count=%d expected alive humans=%d"
				% [human_multimesh.instance_count, alive_humans]):
		return
	if not _check(human_multimesh.visible_instance_count == alive_humans, 17,
			"human visible_instance_count=%d expected %d"
				% [human_multimesh.visible_instance_count, alive_humans]):
		return
	if not _check(beast_multimesh.instance_count == alive_beasts, 18,
			"beast instance_count=%d expected alive beasts=%d"
				% [beast_multimesh.instance_count, alive_beasts]):
		return
	if not _check(beast_multimesh.visible_instance_count == alive_beasts, 19,
			"beast visible_instance_count=%d expected %d"
				% [beast_multimesh.visible_instance_count, alive_beasts]):
		return

	# 领土多边形数 == 聚落数。
	if not _check(settlement_count > 0, 20, "settlement_count=%d <= 0" % settlement_count):
		return
	var territory_count := int(map_view.get_territory_polygon_count())
	if not _check(territory_count == settlement_count, 21,
			"territory polygon count=%d expected settlement_count=%d"
				% [territory_count, settlement_count]):
		return

	# 迷雾纹理存在且为 192×192。
	var fog_texture: Texture2D = map_view.get_fog_texture()
	if not _check(fog_texture != null, 22, "fog texture is null"):
		return
	if not _check(
		fog_texture.get_width() == EXPECTED_MAP_SIZE
			and fog_texture.get_height() == EXPECTED_MAP_SIZE,
		23,
		"fog texture size=%dx%d expected %dx%d" % [
			fog_texture.get_width(), fog_texture.get_height(),
			EXPECTED_MAP_SIZE, EXPECTED_MAP_SIZE]
	):
		return

	# 相机：夹取边界后必须落在玩家首都（无玩家聚落时退回地图中心）。
	var camera: Camera2D = map_view.get_camera()
	if not _check(camera != null, 24, "map camera is null"):
		return
	var focus_px: Vector2 = map_view.get_player_focus_px()
	var expected_center: Vector2 = camera.clamp_to_bounds(focus_px)
	var camera_center := camera.position
	if not _check(camera_center.distance_to(expected_center) <= CAMERA_EPSILON_PX, 25,
			"camera position=%s expected clamped player focus=%s (raw focus=%s)"
				% [str(camera_center), str(expected_center), str(focus_px)]):
		return
	var in_bounds := (
		camera_center.x >= 0.0 and camera_center.x <= width * 8.0
		and camera_center.y >= 0.0 and camera_center.y <= height * 8.0
	)
	if not _check(in_bounds, 26, "camera position=%s outside map bounds" % str(camera_center)):
		return
	if not _check(absf(camera.get_zoom_level() - 0.5) < 0.001, 27,
			"camera default zoom=%.3f expected 0.5" % camera.get_zoom_level()):
		return
	# 默认 0.5× 时视口比地图还大，只能夹到地图中心；放大到 2× 后可验证真正居中到玩家聚落。
	camera.set_zoom_level(2.0)
	map_view.focus_player()
	await process_frame
	var zoomed_center := camera.position
	if not _check(zoomed_center.distance_to(focus_px) <= CAMERA_EPSILON_PX, 28,
			"camera at zoom 2.0 position=%s expected player focus=%s"
				% [str(zoomed_center), str(focus_px)]):
		return
	camera.set_zoom_level(0.5)
	map_view.focus_player()
	await process_frame

	print("MAP_RENDER_OK ground=192x192 humans=%d beasts=%d settlements=%d ms=%.1f" % [
		alive_humans, alive_beasts, settlement_count, setup_refresh_ms,
	])
	print("MAP_LAYERS_OK ground_ms=%.1f fog_ms=%.1f entity_ms=%.1f territory=%d fog=192x192 camera=(%.1f,%.1f) focus=(%.1f,%.1f) setup_ms=%.1f refresh_ms=%.1f" % [
		float(map_view.get_last_ground_ms()),
		float(map_view.get_last_fog_ms()),
		float(map_view.get_last_entity_ms()),
		territory_count,
		camera_center.x, camera_center.y,
		focus_px.x, focus_px.y,
		float(setup_info.get("setup_ms", 0.0)),
		float(map_view.get_last_refresh_ms()),
	])
	print("MAP_CAMERA_OK default_zoom=0.50 clamped_center=(%.1f,%.1f) zoom2_center=(%.1f,%.1f) player_focus=(%.1f,%.1f)" % [
		camera_center.x, camera_center.y,
		zoomed_center.x, zoomed_center.y,
		focus_px.x, focus_px.y,
	])

	# --- step(365) 后 refresh：耗时预算 50ms -------------------------------------
	var advanced: int = int(world.step(STEP_DAYS))
	if not _check(advanced == STEP_DAYS, 30,
			"step(%d) returned %d" % [STEP_DAYS, advanced]):
		return
	var t1 := Time.get_ticks_usec()
	var second_refresh: Dictionary = map_view.refresh()
	var refresh_ms := float(Time.get_ticks_usec() - t1) / 1000.0
	await process_frame

	var snapshot_after: Dictionary = world.snapshot()
	var humans_after: PackedInt32Array = snapshot_after.get("humans", PackedInt32Array())
	var beasts_after: PackedInt32Array = snapshot_after.get("beasts", PackedInt32Array())
	var alive_humans_after := _alive_count(humans_after, 5, 4)
	var alive_beasts_after := _alive_count(beasts_after, 7, 6)
	if not _check(refresh_ms <= REFRESH_BUDGET_MS, 31,
			"refresh after step(%d) took %.1fms > %.1fms budget"
				% [STEP_DAYS, refresh_ms, REFRESH_BUDGET_MS]):
		return
	if not _check(human_multimesh.instance_count == alive_humans_after, 32,
			"human instance_count=%d after step expected %d"
				% [human_multimesh.instance_count, alive_humans_after]):
		return
	if not _check(beast_multimesh.instance_count == alive_beasts_after, 33,
			"beast instance_count=%d after step expected %d"
				% [beast_multimesh.instance_count, alive_beasts_after]):
		return
	if not _check(int(second_refresh.get("settlements", -1)) == int(snapshot_after.get("settlement_count", -2)), 34,
			"territory polygon count mismatch after step"):
		return

	print("MAP_REFRESH_OK ms=%.1f humans=%d beasts=%d settlements=%d internal_ms=%.1f" % [
		refresh_ms, alive_humans_after, alive_beasts_after,
		int(snapshot_after.get("settlement_count", 0)),
		float(second_refresh.get("ms", 0.0)),
	])

	# --- 释放 -------------------------------------------------------------------
	root.remove_child(map_view)
	map_view.free()
	map_view = null
	world = null
	await process_frame
	print("LEAK_CHECK_OK checks=%d" % _checks)
	quit(0)
