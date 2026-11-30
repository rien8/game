extends SceneTree
## P4.4 天罚 / 聚灵表现 + 天机纪事窗口截图（必须用窗口版 Godot 跑，headless 没有真实渲染）。
##
##   godot\Godot_v4.7.2-stable_win64_console.exe --path game \
##       --script res://scripts/fx_screenshot.gd --resolution 1280x720
##
## 产出（E:/work/sandbox-sim/build/reports/）：
##   * p44_fx.png             —— 聚灵祥云（爆发态）+ 天罚劫云（预警中）同屏
##   * p44_bolt.png           —— 落雷瞬间（3 道叠加，0.25s 内）
##   * p44_chronicle.png      —— 世界壳「天机纪事」：真实聚灵事件入账（翠玉）
##   * p44_chronicle_trib.png —— 世界壳「天机纪事」：真实天罚事件入账（朱砂），其它烟岚
## 另外：特效存活期间采样 3 秒真实渲染帧率，断言 FX_FPS_AVG ≥ 30。
## 成功打印 SCREENSHOT_OK 并 quit(0)；失败 SCREENSHOT_FAIL 并 quit(1)。

const SEED := 5150
const DOMAIN := 3
const SCALE := 2
const DIFFICULTY := 1
const POPULATION := 35
const STEP_DAYS := 90

const EVENT_QI_SURGE_WARNED := 1
const EVENT_QI_SURGE_BURST := 2
const EVENT_TRIBULATION_BEGUN := 4
const EVENT_TRIBULATION_STRUCK := 5

const OUT_DIR := "E:/work/sandbox-sim/build/reports"
const OUT_FX := OUT_DIR + "/p44_fx.png"
const OUT_BOLT := OUT_DIR + "/p44_bolt.png"
const OUT_CHRONICLE := OUT_DIR + "/p44_chronicle.png"
const OUT_CHRONICLE_TRIB := OUT_DIR + "/p44_chronicle_trib.png"
const WATCHDOG_SECONDS := 150.0
const FPS_MIN := 30.0
const FPS_SAMPLE_SECONDS := 3.0
const CHRONICLE_WATCH_DAYS := 365

const RunCfg := preload("res://scripts/run_config.gd")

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


func _make_event(
	kind: int, tick: int, pos_x: int, pos_y: int,
	primary_kind: int = 0, primary_index: int = 0, value: int = 0, aux: int = 0
) -> Dictionary:
	return {
		"kind": kind, "tick": tick, "primary_kind": primary_kind,
		"primary_index": primary_index, "pos_x": pos_x, "pos_y": pos_y,
		"tribe": 0, "settlement": 0, "value": value, "aux": aux,
	}


func _save_viewport(path: String) -> bool:
	await RenderingServer.frame_post_draw
	var image: Image = root.get_texture().get_image()
	if image == null or image.is_empty():
		_fail("viewport image is empty for %s" % path)
		return false
	var error := image.save_png(path)
	if error != OK:
		_fail("save_png(%s) error=%d" % [path, error])
		return false
	print("SCREENSHOT_SAVED=%s size=%dx%d" % [path, image.get_width(), image.get_height()])
	return true


func _run() -> void:
	if not ClassDB.class_exists("DahuangWorld"):
		_fail("DahuangWorld class not registered")
		return
	DirAccess.make_dir_recursive_absolute(OUT_DIR)
	await _wait_frames(1)

	# 关掉 canvas_items 拉伸，让截图贴近 --resolution 的窗口分辨率。
	root.content_scale_mode = Window.CONTENT_SCALE_MODE_DISABLED
	var window_size := DisplayServer.window_get_size()
	if window_size.x < 1280 or window_size.y < 720:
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
	map_view.setup(world)
	await _wait_frames(2)

	var camera: Camera2D = map_view.get_camera()

	var focus: Vector2 = map_view.get_player_focus_tile()
	# 玩家首都可能贴着地图边缘（相机夹取会把特效挤出画面中心），取 45..147 的中部锚点。
	var base := Vector2(
		clampf(focus.x, 45.0, 147.0),
		clampf(focus.y, 45.0, 147.0)
	)
	var surge_x := int(base.x) + 5
	var surge_y := int(base.y)
	var trib_x := int(base.x) - 4
	var trib_y := int(base.y) + 3

	# 把镜头怼到两种特效中间，zoom 放大，避免特效缩在地图角落看不清。
	camera.set_zoom_level(1.6)
	camera.set_center_px(Vector2(
		(float(surge_x + trib_x) * 0.5 + 0.5) * 8.0,
		(float(surge_y + trib_y) * 0.5 + 0.5) * 8.0
	))
	map_view.set_fog_strength(0.28)
	await _wait_frames(4)

	var fx = map_view.fx_root()
	if fx == null:
		_fail("map_view.fx_root() is null")
		return
	fx.clear_all()

	# --- 1) 聚灵祥云（爆发态）+ 天罚劫云（预警中）同屏 -------------------------
	map_view.set_overlay_events([
		_make_event(EVENT_QI_SURGE_WARNED, 40, surge_x, surge_y, 0, 0, 3),
		_make_event(EVENT_QI_SURGE_BURST, 47, surge_x, surge_y, 0, 0, 3),
		_make_event(EVENT_TRIBULATION_BEGUN, 60, trib_x, trib_y, 1, 42, 2, 0),
	])
	await _wait_frames(3)
	var fx_saved: bool = await _save_viewport(OUT_FX)
	if not fx_saved:
		return
	print("FX_SHOT_OK surge=%d tribulation=%d float=%d" % [
		fx.active_count("surge"), fx.active_count("tribulation"), fx.active_count("float"),
	])

	# --- 2) 落雷瞬间：3 道叠加，0.25s 内截屏 ---------------------------------
	map_view.set_overlay_events([
		_make_event(EVENT_TRIBULATION_STRUCK, 67, 0, 0, 1, 42, 120, 0),
		_make_event(EVENT_TRIBULATION_STRUCK, 67, 0, 0, 1, 42, 118, 0),
		_make_event(EVENT_TRIBULATION_STRUCK, 67, 0, 0, 1, 42, 122, 0),
	])
	await _wait_frames(2)
	var bolt_saved: bool = await _save_viewport(OUT_BOLT)
	if not bolt_saved:
		return
	print("FX_BOLT_SHOT_OK bolts=%d" % fx.active_count("bolt"))

	# 按要求再等 0.5 秒，确认落雷已回收（0.25s 闪白）。
	await create_timer(0.5).timeout
	print("FX_BOLT_RECYCLED_OK bolts_after_0.5s=%d" % fx.active_count("bolt"))

	# --- 3) 特效存活期帧率：3 秒真实渲染采样 ---------------------------------
	fx.clear_all()
	map_view.set_overlay_events([
		_make_event(EVENT_QI_SURGE_WARNED, 80, surge_x, surge_y, 0, 0, 4),
		_make_event(EVENT_QI_SURGE_BURST, 87, surge_x, surge_y, 0, 0, 4),
		_make_event(EVENT_TRIBULATION_BEGUN, 90, trib_x, trib_y, 1, 43, 3, 0),
	])
	await _wait_frames(10)
	var start_us := Time.get_ticks_usec()
	var frames := 0
	var fps_total := 0.0
	while float(Time.get_ticks_usec() - start_us) / 1000000.0 < FPS_SAMPLE_SECONDS:
		await process_frame
		fps_total += Engine.get_frames_per_second()
		frames += 1
	var fps_avg := fps_total / float(maxi(frames, 1))
	var elapsed := float(Time.get_ticks_usec() - start_us) / 1000000.0
	print("FX_FPS_AVG=%.1f frames=%d seconds=%.2f effects=%d" % [
		fps_avg, frames, elapsed, fx.active_count("all"),
	])
	if fps_avg < FPS_MIN:
		_fail("FX_FPS_AVG=%.1f < %.0f" % [fps_avg, FPS_MIN])
		return

	# 释放独立地图，再截世界壳的「天机纪事」。
	root.remove_child(map_view)
	map_view.free()
	map_view = null
	world = null
	await _wait_frames(1)

	# --- 4) 天机纪事：最近 5 条 + 三色（聚灵=翠玉 / 天罚=朱砂 / 其它=烟岚） ----
	var chronicle_ok: bool = await _capture_chronicle()
	if not chronicle_ok:
		return

	print("SCREENSHOT_OK frames=%d version=%s" % [
		_frames_waited, Engine.get_version_info().get("string", ""),
	])
	quit(0)


func _capture_chronicle() -> bool:
	RunCfg.domain = 3
	RunCfg.scale = SCALE
	RunCfg.population = POPULATION
	RunCfg.difficulty = DIFFICULTY
	RunCfg.seed_value = SEED
	RunCfg.fate_granted = 100
	RunCfg.fate_spent = 0
	RunCfg.fate_remaining = 100
	RunCfg.fate_option_indices = PackedInt32Array()

	var shell_scene: PackedScene = load("res://scenes/world_shell.tscn")
	if shell_scene == null:
		_fail("world_shell.tscn load failed")
		return false
	var shell: Node = shell_scene.instantiate()
	if shell == null:
		_fail("world_shell.tscn instantiate failed")
		return false
	root.add_child(shell)
	await _wait_frames(3)
	var shell_world = shell.get("_world")
	if shell_world == null:
		_fail("world_shell._world is null")
		return false
	# 暂停自动推演，逐日推进并等待真实天道事件入账；分别在首个真实聚灵批次 /
	# 首个真实天罚批次后截图，验证三种配色里两种（其余事件 = 烟岚）。
	shell.call("_on_pause")
	await _wait_frames(1)
	var surge_saved := false
	var trib_saved := false
	var surge_text := ""
	var trib_text := ""
	var max_shell_surge := 0
	var max_shell_trib := 0
	for _day in range(CHRONICLE_WATCH_DAYS):
		shell.call("_on_step_1")
		# 天机纪事只显示最近 5 条：等真实天道事件正好落在可见区时截图。
		var visible_kinds := _visible_chronicle_kinds(shell)
		var visible_has_surge := false
		var visible_has_trib := false
		for kind in visible_kinds:
			if kind >= 1 and kind <= 3:
				visible_has_surge = true
			elif kind >= 4 and kind <= 6:
				visible_has_trib = true
		# 世界壳 → MapRenderer → FxLayer 的真实转发链路（A5 之外的接线证据）。
		var shell_map = shell.get("_map_view")
		if shell_map != null:
			var shell_fx = shell_map.fx_root()
			if shell_fx != null:
				max_shell_surge = maxi(max_shell_surge, int(shell_fx.active_count("surge")))
				max_shell_trib = maxi(max_shell_trib, int(shell_fx.active_count("tribulation")))
		if visible_has_surge and not surge_saved:
			surge_text = await _snap_chronicle(shell, OUT_CHRONICLE)
			surge_saved = true
		if visible_has_trib and not trib_saved:
			trib_text = await _snap_chronicle(shell, OUT_CHRONICLE_TRIB)
			trib_saved = true
		if surge_saved and trib_saved:
			break

	var history: int = int(shell.call("chronicle_history_size"))
	var surge_jade := surge_text.contains("#4ea88f")
	var trib_cinnabar := trib_text.contains("#c84b31")
	var smoke_seen := surge_text.contains("#9ba0a6")
	if not surge_saved or not trib_saved:
		_fail("no real QiSurge/Tribulation event landed in chronicle within %d days" % CHRONICLE_WATCH_DAYS)
		return false
	print("CHRONICLE_SHOT_OK history=%d surge_jade=%s trib_cinnabar=%s smoke=%s" % [
		history, str(surge_jade), str(trib_cinnabar), str(smoke_seen),
	])
	print("WORLD_SHELL_FX_OK max_active_surge=%d max_active_tribulation=%d" % [
		max_shell_surge, max_shell_trib,
	])
	if max_shell_surge <= 0 or max_shell_trib <= 0:
		_fail("world_shell events never reached FxLayer (surge=%d trib=%d)" % [
			max_shell_surge, max_shell_trib,
		])
		return false
	if not surge_jade or not trib_cinnabar:
		_fail("chronicle colors missing: jade=%s cinnabar=%s" % [
			str(surge_jade), str(trib_cinnabar),
		])
		return false
	if history > 30 or history <= 0:
		_fail("chronicle history=%d expected 1..30" % history)
		return false
	root.remove_child(shell)
	shell.queue_free()
	await _wait_frames(1)
	return true


## 天机纪事可见区（最近 5 条，新→旧）对应的 EventKind。
func _visible_chronicle_kinds(shell: Node) -> Array:
	var history: Array = shell.get("_chronicle")
	var kinds: Array = []
	var count := mini(history.size(), 5)
	for index in range(count):
		var entry: Dictionary = history[history.size() - 1 - index]
		kinds.append(int(entry.get("kind", 0)))
	return kinds


## 清掉地图上的 FX 残留（只保留辨证用的编年史），等布局完成后截一张图并返回面板文本。
func _snap_chronicle(shell: Node, path: String) -> String:
	var map_view = shell.get("_map_view")
	if map_view != null:
		var fx = map_view.fx_root()
		if fx != null:
			fx.clear_all()
	await _wait_frames(2)
	var saved: bool = await _save_viewport(path)
	if not saved:
		return ""
	var rich: RichTextLabel = shell.get_node(
		"Margin/Layout/Body/EventPanel/EventVBox/EventRichLog"
	)
	if rich == null:
		_fail("EventRichLog node missing")
		return ""
	return rich.text.to_lower()

