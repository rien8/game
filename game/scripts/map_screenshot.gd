extends SceneTree
## P4.2 大地图截图（必须用窗口版 Godot 跑，headless 没有真实渲染）。
##
##   godot\Godot_v4.7.2-stable_win64_console.exe --path game \
##       --script res://scripts/map_screenshot.gd --resolution 1280x720
##
## 产出（E:/work/sandbox-sim/build/reports/）：
##   * p42_world.png          —— 全图俯瞰（zoom 0.5×，迷雾 55% 浓淡，可看清地块/实体/领土）
##   * p42_world_closeup.png  —— 玩家首都近景（zoom 1.5×，默认迷雾，验证迷雾边界/领土/实体）
## 成功打印 SCREENSHOT_OK 并 quit(0)；失败 SCREENSHOT_FAIL 并 quit(1)。

const SEED := 31337
const DOMAIN := 3
const SCALE := 2
const DIFFICULTY := 1
const POPULATION := 30
const STEP_DAYS := 365

const OUT_DIR := "E:/work/sandbox-sim/build/reports"
const OUT_OVERVIEW := OUT_DIR + "/p42_world.png"
const OUT_CLOSEUP := OUT_DIR + "/p42_world_closeup.png"
const WATCHDOG_SECONDS := 90.0

var _frames_waited := 0


func _init() -> void:
	_run()
	_watchdog()


func _watchdog() -> void:
	await create_timer(WATCHDOG_SECONDS).timeout
	printerr("SCREENSHOT_FAIL: watchdog timeout after %.0fs" % WATCHDOG_SECONDS)
	quit(1)


func _fail(message: String) -> void:
	printerr("SCREENSHOT_FAIL: " + message)
	quit(1)


func _wait_frames(count: int) -> void:
	for _index in range(count):
		await process_frame
		_frames_waited += 1


func _run() -> void:
	if not ClassDB.class_exists("DahuangWorld"):
		_fail("DahuangWorld class not registered")
		return
	DirAccess.make_dir_recursive_absolute(OUT_DIR)
	await _wait_frames(1)

	# 关掉 canvas_items 拉伸，让截图尽量贴近 --resolution 的 1280×720（窗口模式下 _init 里
	# 改会被项目设置覆盖，所以放到首帧之后）。
	root.content_scale_mode = Window.CONTENT_SCALE_MODE_DISABLED
	var window_size := DisplayServer.window_get_size()
	if window_size.x < 640 or window_size.y < 360:
		DisplayServer.window_set_size(Vector2i(1280, 720))
	await _wait_frames(2)

	var world = ClassDB.instantiate("DahuangWorld")
	if world == null:
		_fail("DahuangWorld instantiate failed")
		return
	if not bool(world.create_with_setup(
		SEED, DOMAIN, SCALE, DIFFICULTY, POPULATION, PackedInt32Array()
	)):
		_fail("create_with_setup failed: " + String(world.last_error()))
		return
	# 推进一年，让聚落领土 / 迷雾半径成长到可观察的规模。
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
	await _wait_frames(2)
	var info: Dictionary = map_view.setup(world)
	var camera: Camera2D = map_view.get_camera()

	# --- 全图俯瞰 ----------------------------------------------------------------
	camera.set_zoom_level(0.5)
	map_view.focus_player()
	map_view.set_fog_strength(0.45)
	await _wait_frames(4)
	await RenderingServer.frame_post_draw
	var overview: Image = root.get_texture().get_image()
	if overview == null or overview.is_empty():
		_fail("overview viewport image is empty")
		return
	var overview_error := overview.save_png(OUT_OVERVIEW)
	if overview_error != OK:
		_fail("save_png(%s) error=%d" % [OUT_OVERVIEW, overview_error])
		return
	print("SCREENSHOT_SAVED=%s size=%dx%d" % [
		OUT_OVERVIEW, overview.get_width(), overview.get_height(),
	])

	# --- 玩家首都近景 -------------------------------------------------------------
	camera.set_zoom_level(1.5)
	map_view.focus_player()
	map_view.set_fog_strength(1.0)
	await _wait_frames(4)
	await RenderingServer.frame_post_draw
	var closeup: Image = root.get_texture().get_image()
	if closeup == null or closeup.is_empty():
		_fail("closeup viewport image is empty")
		return
	var closeup_error := closeup.save_png(OUT_CLOSEUP)
	if closeup_error != OK:
		_fail("save_png(%s) error=%d" % [OUT_CLOSEUP, closeup_error])
		return
	print("SCREENSHOT_SAVED=%s size=%dx%d" % [
		OUT_CLOSEUP, closeup.get_width(), closeup.get_height(),
	])

	print("SCREENSHOT_OK humans=%d beasts=%d settlements=%d frames=%d zoom=%.2f focus=(%.1f,%.1f) viewport=%s" % [
		int(info.get("humans", 0)),
		int(info.get("beasts", 0)),
		int(info.get("settlements", 0)),
		_frames_waited,
		float(camera.get_zoom_level()),
		map_view.get_player_focus_px().x,
		map_view.get_player_focus_px().y,
		str(root.get_texture().get_size()),
	])
	root.remove_child(map_view)
	map_view.free()
	map_view = null
	world = null
	await _wait_frames(1)
	quit(0)
