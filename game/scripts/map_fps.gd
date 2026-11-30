extends SceneTree
## P4.2 大地图帧率验证（必须用窗口版 Godot 跑 3 秒真实渲染）。
##
##   godot\Godot_v4.7.2-stable_win64_console.exe --path game \
##       --script res://scripts/map_fps.gd --resolution 1280x720
##
## 1) 真实世界（seed 31337 / 先天灵脉 / 中型部族 / 标准 / 人口 30，推进 365 天）：
##    预热 60 帧后统计 180 帧，取最后 120 帧的 Engine.get_frames_per_second() 均值 → FPS_AVG。
## 2) 压力场景：把异兽 MultiMesh 临时扩到 2500 实例（≥2000 实体），同样测 120 帧均值
##    → FPS_STRESS_2500，验证 MultiMesh 单 draw call 不随实体数掉帧。
## FPS_AVG < 30 时打印 MAP_FPS_FAIL 并 quit(1)。

const SEED := 31337
const DOMAIN := 3
const SCALE := 2
const DIFFICULTY := 1
const POPULATION := 30
const STEP_DAYS := 365

const WATCHDOG_SECONDS := 120.0
const FPS_MIN := 30.0
const WARMUP_FRAMES := 60
const SAMPLE_FRAMES := 180
const FPS_AVG_WINDOW := 120
const STRESS_INSTANCES := 2500
const STRESS_WARMUP := 30


func _init() -> void:
	_run()
	_watchdog()


func _watchdog() -> void:
	await create_timer(WATCHDOG_SECONDS).timeout
	printerr("MAP_FPS_FAIL: watchdog timeout after %.0fs" % WATCHDOG_SECONDS)
	quit(1)


func _fail(message: String) -> void:
	printerr("MAP_FPS_FAIL: " + message)
	quit(1)


## 等待 frames 帧并返回最后 window 帧的 Engine.get_frames_per_second() 均值。
func _sample_fps(frames: int, window: int) -> float:
	var total := 0.0
	var samples := 0
	for index in range(frames):
		await process_frame
		if index >= frames - window:
			total += Engine.get_frames_per_second()
			samples += 1
	if samples <= 0:
		return 0.0
	return total / float(samples)


func _run() -> void:
	if not ClassDB.class_exists("DahuangWorld"):
		_fail("DahuangWorld class not registered")
		return
	root.content_scale_mode = Window.CONTENT_SCALE_MODE_DISABLED
	var window_size := DisplayServer.window_get_size()
	if window_size.x < 640 or window_size.y < 360:
		DisplayServer.window_set_size(Vector2i(1280, 720))

	var world = ClassDB.instantiate("DahuangWorld")
	if world == null:
		_fail("DahuangWorld instantiate failed")
		return
	if not bool(world.create_with_setup(
		SEED, DOMAIN, SCALE, DIFFICULTY, POPULATION, PackedInt32Array()
	)):
		_fail("create_with_setup failed: " + String(world.last_error()))
		return
	var advanced: int = int(world.step(STEP_DAYS))
	if advanced != STEP_DAYS:
		_fail("step(%d) returned %d" % [STEP_DAYS, advanced])
		return

	var map_scene: PackedScene = load("res://scenes/world_map.tscn")
	if map_scene == null:
		_fail("world_map.tscn load failed")
		return
	var map_view = map_scene.instantiate()
	if map_view == null:
		_fail("world_map.tscn instantiate failed")
		return
	root.add_child(map_view)
	await process_frame
	var info: Dictionary = map_view.setup(world)
	var camera: Camera2D = map_view.get_camera()
	camera.set_zoom_level(1.0)
	map_view.focus_player()

	# --- 1) 真实世界帧率 ---------------------------------------------------------
	await _sample_fps(WARMUP_FRAMES, 1)
	var fps_avg := await _sample_fps(SAMPLE_FRAMES, FPS_AVG_WINDOW)
	print("FPS_AVG=%.1f" % fps_avg)
	print("FPS_SAMPLE_OK frames=%d window=%d humans=%d beasts=%d settlements=%d viewport=%s" % [
		SAMPLE_FRAMES, FPS_AVG_WINDOW,
		int(info.get("humans", 0)), int(info.get("beasts", 0)),
		int(info.get("settlements", 0)), str(root.size),
	])
	if fps_avg < FPS_MIN:
		_fail("FPS_AVG=%.1f < %.0f" % [fps_avg, FPS_MIN])
		return

	# --- 2) 2500 实体压力场景 ----------------------------------------------------
	var beast_multimesh: MultiMesh = map_view.get_beast_multimesh()
	beast_multimesh.instance_count = STRESS_INSTANCES
	var map_px := 1536.0
	for index in range(STRESS_INSTANCES):
		var tile_x := float((index * 37) % 192)
		var tile_y := float((index * 61) % 192)
		var scale := 0.5 + float(index % 5) * 0.2
		beast_multimesh.set_instance_transform_2d(
			index,
			Transform2D(0.0, Vector2(scale, scale), 0.0,
				Vector2(tile_x * 8.0 + 4.0, tile_y * 8.0 + 4.0))
		)
		beast_multimesh.set_instance_color(index, Color(0.45, 0.38, 0.34, 1.0))
	beast_multimesh.visible_instance_count = STRESS_INSTANCES
	await _sample_fps(STRESS_WARMUP, 1)
	var fps_stress := await _sample_fps(SAMPLE_FRAMES, FPS_AVG_WINDOW)
	print("FPS_STRESS_2500=%.1f instances=%d map_px=%.0f" % [
		fps_stress, STRESS_INSTANCES, map_px,
	])
	if fps_stress < FPS_MIN:
		_fail("FPS_STRESS_2500=%.1f < %.0f" % [fps_stress, FPS_MIN])
		return

	print("MAP_FPS_OK fps_avg=%.1f fps_stress_2500=%.1f min=%.0f" % [
		fps_avg, fps_stress, FPS_MIN,
	])
	root.remove_child(map_view)
	map_view.free()
	map_view = null
	world = null
	await process_frame
	quit(0)
