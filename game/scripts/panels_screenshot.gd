extends SceneTree
## P4.3 五面板截图（窗口版 Godot；headless 没有真实渲染）。
##
##   godot\Godot_v4.7.2-stable_win64.exe --path game \
##       --script res://scripts/panels_screenshot.gd --resolution 1440x900
##
## 流程：打开 world_shell（中型部族 30 人档）→ 依次点开 5 个首领面板 →
##       对每个面板触发一条真实指令（政令坞 focus+建造 / 科技树 set_research /
##       先遣队 form_vanguard 回显拒绝）→ viewport.get_image().save_png()。
## 产出（E:/work/sandbox-sim/build/reports/）：
##   p43_panel_command.png / p43_panel_tech.png / p43_panel_forge.png /
##   p43_panel_bestiary.png / p43_panel_vanguard.png
## 成功打印 SCREENSHOT_OK 并 quit(0)；失败 SCREENSHOT_FAIL 并 quit(1)。

const OUT_DIR := "E:/work/sandbox-sim/build/reports"
const RunCfg := preload("res://scripts/run_config.gd")
const PANEL_IDS := ["command", "tech", "forge", "bestiary", "vanguard"]
const PANEL_NAMES := {
	"command": "政令坞",
	"tech": "科技树",
	"forge": "炼器坊",
	"bestiary": "异兽志",
	"vanguard": "先遣队",
}
const WATCHDOG_SECONDS := 150.0

var _frames_waited := 0
var _shell: Node = null
var _saved := 0


func _init() -> void:
	_run()
	_watchdog()


func _watchdog() -> void:
	await create_timer(WATCHDOG_SECONDS).timeout
	printerr("SCREENSHOT_FAIL: watchdog timeout after %.0fs (saved=%d)" % [
		WATCHDOG_SECONDS, _saved,
	])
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

	# 关掉 canvas_items 拉伸，让截图贴近 --resolution 的分辨率（窗口模式 _init 里改会被覆盖）。
	root.content_scale_mode = Window.CONTENT_SCALE_MODE_DISABLED
	var window_size := DisplayServer.window_get_size()
	if window_size.x < 1280 or window_size.y < 800:
		DisplayServer.window_set_size(Vector2i(1440, 900))
	await _wait_frames(2)

	# 让 world_shell 以中型部族（人口上界 30+）开局，面板数据更丰富；RunConfig 是静态类。
	RunCfg.domain = 0
	RunCfg.scale = 2
	RunCfg.population = 30
	RunCfg.difficulty = 1
	RunCfg.seed_value = 8080
	RunCfg.fate_granted = 100
	RunCfg.fate_spent = 0
	RunCfg.fate_remaining = 100
	RunCfg.fate_option_indices = PackedInt32Array()

	var shell_scene: PackedScene = load("res://scenes/world_shell.tscn")
	if shell_scene == null:
		_fail("world_shell.tscn load failed")
		return
	_shell = shell_scene.instantiate()
	if _shell == null:
		_fail("world_shell.tscn instantiate failed")
		return
	root.add_child(_shell)
	await _wait_frames(3)

	var world: Object = _shell.get("_world")
	if world == null:
		_fail("world_shell._world is null (_ready 未完成或建世界失败)")
		return
	# 暂停自动推演，保证截图期间数字稳定（面板打开本来也会暂停）。
	_shell.call("_on_pause")
	await _wait_frames(2)

	# 先验证「点世界壳按钮 → 弹出面板」这条真实交互路径（而不是只调 open_panel）。
	var dock_button: Button = _shell.get_node("Margin/Layout/PanelBar/CommandDockButton")
	dock_button.emit_signal("pressed")
	await _wait_frames(3)
	if _shell.get("_panel") == null:
		_fail("点「政令坞」按钮后面板未打开（world_shell 按钮绑定失效）")
		return
	print("PANEL_BUTTON_WIRING_OK button=政令坞 panel=%s" % String(
		(_shell.get("_panel") as Node).get_script().resource_path
	))
	_shell.call("close_panel")
	await _wait_frames(2)
	if _shell.get("_panel") != null:
		_fail("close_panel 后 world_shell._panel 仍非空")
		return
	print("PANEL_CLOSE_OK 面板关闭回世界壳")

	for id in PANEL_IDS:
		await _capture_panel(id)

	print("SCREENSHOT_OK saved=%d frames=%d world_tick=%d world_pop=%d" % [
		_saved, _frames_waited, int(world.stats().get("tick", -1)),
		int(world.stats().get("player_population", 0)),
	])
	_shell.queue_free()
	_shell = null
	await _wait_frames(1)
	quit(0)


func _capture_panel(id: String) -> void:
	var opened: bool = bool(_shell.call("open_panel", id))
	if not opened:
		_fail("open_panel(%s) returned false" % id)
		return
	await _wait_frames(3)

	var panel: Node = _shell.get("_panel")
	if panel == null:
		_fail("world_shell._panel is null after open_panel(%s)" % id)
		return
	# 每个面板触发一条真实指令，让截图里的状态行是「已下达 + 回显」而不是初始空态。
	match id:
		"command":
			panel.call("apply_focus", 1)
			panel.call("queue_build", 0)  # Building::TotemPole（与下拉框默认项一致，T1 可负担）
		"tech":
			panel.call("set_research", 0)  # Tech::FlintKnapping（T1 无前置）
		"forge":
			panel.call("refresh")
		"bestiary":
			panel.call("refresh")
		"vanguard":
			var world: Object = _shell.get("_world")
			if world != null:
				var snap: Dictionary = world.snapshot()
				var settlements: PackedInt32Array = snap.get("settlements", PackedInt32Array())
				var center_x := 0
				var center_y := 0
				for index in range(0, settlements.size() - 6, 7):
					if settlements[index + 6] == 1:
						center_x = settlements[index + 2]
						center_y = settlements[index + 3]
						break
				# 新开局无交通科技 → 核心拒绝（错误码 5），截图展示真实失败回显。
				panel.call("form_vanguard", center_x + 2, center_y + 2, 3)
			else:
				_fail("world null in vanguard capture")
				return
	await _wait_frames(3)
	await RenderingServer.frame_post_draw

	var image: Image = root.get_texture().get_image()
	if image == null or image.is_empty():
		_fail("%s viewport image empty" % id)
		return
	var path := "%s/p43_panel_%s.png" % [OUT_DIR, id]
	var error := image.save_png(path)
	if error != OK:
		_fail("save_png(%s) error=%d" % [path, error])
		return
	_saved += 1
	print("SCREENSHOT_SAVED=%s panel=%s size=%dx%d status=%s" % [
		path, String(PANEL_NAMES.get(id, id)), image.get_width(), image.get_height(),
		String(panel.call("status_text")),
	])

	_shell.call("close_panel")
	await _wait_frames(2)
