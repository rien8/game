extends Control
## P4.3 首领政令坞：劳力配比 / 发展倾向 / 总督模式与指令 / 建造队列。
##
## 数据源（全部来自核心，GDScript 不镜像任何数值表）：
##   * world.catalogs()                     —— 建筑目录 / 五通道 / 五倾向 / 总督枚举中文名
##   * world.settlement_detail(capital_id)  —— 首都库存 / 劳力权重 / 建造队列 / 模式指令
##   * world.snapshot()                     —— 定位玩家首都（tribes / settlements 交错数组）
## 指令映射（kind 见 core/include/sim/commands.h）：
##   应用劳力   -> submit_command(0, {settlement, weights:PackedInt32Array(5)})
##   发展倾向   -> submit_command(5, {focus:int})
##   总督政令   -> submit_command(6, {settlement, mode, order})
##   入队建造   -> submit_command(1, {settlement, building})
##   取消建造   -> submit_command(2, {settlement, index})
## 每次指令都在底部「状态」行回显 成功 / 失败（错误码 N：中文），并展示 last_error()。

signal closed

const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const CINNABAR := Color("#C84B31")
const JADE := Color("#4EA88F")
const INK := Color("#121417")

## CmdError 负码 -> 中文（core/include/sim/commands.h 的 to_string 顺序）。
const ERROR_NAMES := {
	1: "参数非法",
	2: "目标不存在",
	3: "资源不足",
	4: "人口不足",
	5: "前置未满足",
	6: "目标非法",
	7: "暂不支持",
	8: "已存在",
	9: "容量超限",
}

const LABOR_COUNT := 5

var _world = null
var _catalogs: Dictionary = {}
var _capital := 0
var _detail: Dictionary = {}
var _player_tribe := 0

var _sliders: Array[HSlider] = []
var _labor_labels: Array[Label] = []
var _norm_label: Label = null
var _focus_buttons: Array[Button] = []
var _focus_label: Label = null
var _mode_option: OptionButton = null
var _order_option: OptionButton = null
var _governor_label: Label = null
var _stock_label: Label = null
var _queue_box: VBoxContainer = null
var _queue_rows: Array[Node] = []
var _building_option: OptionButton = null
var _building_ids: Array[int] = []
var _status_label: Label = null
var _error_label: Label = null
var _subtitle: Label = null
var _title_label: Label = null
var _focus_box: Control = null

var _sb_normal: StyleBoxFlat = null
var _sb_active: StyleBoxFlat = null
var _sb_panel: StyleBoxFlat = null
var _sb_focus: StyleBoxFlat = null

var _last_code := 0
var _last_action := ""
var _last_error_text := ""
var _status_text := "状态：等待指令"


func _ready() -> void:
	_install_theme()
	_make_styles()
	_build_ui()
	_refresh()
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null and _focus_box != null:
		mgr.register_target("btn_chieftain_focus", _focus_box)


func _exit_tree() -> void:
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null and _focus_box != null:
		mgr.unregister_target("btn_chieftain_focus", _focus_box)


## world_shell 打开面板时注入世界实例；独立运行（headless 冒烟）时同样支持先 setup 后入树。
func setup(world) -> void:
	_world = world
	_catalogs = _world.catalogs() if _world != null else {}
	if is_node_ready():
		_refresh()


func close_panel() -> void:
	closed.emit()


func refresh() -> void:
	_refresh()


func capital_id() -> int:
	return _capital


func current_detail() -> Dictionary:
	return _detail.duplicate(true)


func status_text() -> String:
	return _status_text


func last_result() -> Dictionary:
	return {"code": _last_code, "action": _last_action, "status": _status_text, "error": _last_error_text}


func _unhandled_key_input(event: InputEvent) -> void:
	if event.is_action_pressed("ui_cancel"):
		close_panel()


# ---------------------------------------------------------------------------
# 主题 / 样式
# ---------------------------------------------------------------------------

func _install_theme() -> void:
	var system_font := SystemFont.new()
	system_font.font_names = PackedStringArray([
		"Microsoft YaHei", "PingFang SC", "Noto Sans CJK SC", "SimHei", "SimSun", "sans-serif",
	])
	system_font.allow_system_fallback = true
	var theme := Theme.new()
	theme.default_font = system_font
	theme.default_font_size = 14
	self.theme = theme


func _make_styles() -> void:
	_sb_normal = _flat_style(Color(0.10, 0.115, 0.125, 0.96), Color(GOLD.r, GOLD.g, GOLD.b, 0.35), 12.0)
	_sb_active = _flat_style(Color(0.24, 0.19, 0.11, 0.98), GOLD, 12.0)
	_sb_panel = _flat_style(Color(0.075, 0.088, 0.10, 0.97), Color(GOLD.r, GOLD.g, GOLD.b, 0.55), 14.0)
	_sb_panel.set_corner_radius_all(6)
	_sb_focus = StyleBoxFlat.new()
	_sb_focus.bg_color = Color(0, 0, 0, 0)
	_sb_focus.border_color = GOLD
	_sb_focus.set_border_width_all(2)
	_sb_focus.set_corner_radius_all(4)


func _flat_style(fill: Color, border: Color, pad: float) -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	style.bg_color = fill
	style.border_color = border
	style.set_border_width_all(1)
	style.set_corner_radius_all(4)
	style.content_margin_left = pad
	style.content_margin_top = pad * 0.6
	style.content_margin_right = pad
	style.content_margin_bottom = pad * 0.6
	return style


func _apply_button_skin(button: Button, primary: bool = false) -> void:
	button.add_theme_stylebox_override("normal", _sb_active if primary else _sb_normal)
	button.add_theme_stylebox_override("hover", _sb_active)
	button.add_theme_stylebox_override("pressed", _sb_active)
	button.add_theme_stylebox_override("hover_pressed", _sb_active)
	button.add_theme_stylebox_override("disabled", _sb_normal)
	button.add_theme_stylebox_override("focus", _sb_focus)
	button.add_theme_color_override("font_color", PAPER)
	button.add_theme_color_override("font_hover_color", Color(1, 1, 1, 1))
	button.add_theme_color_override("font_pressed_color", Color(1, 1, 1, 1))
	button.add_theme_color_override("font_focus_color", PAPER)
	button.add_theme_color_override("font_disabled_color", SMOKE)
	button.add_theme_font_size_override("font_size", 14)


# ---------------------------------------------------------------------------
# 界面
# ---------------------------------------------------------------------------

func _build_ui() -> void:
	var margin := MarginContainer.new()
	margin.add_theme_constant_override("margin_left", 22)
	margin.add_theme_constant_override("margin_top", 18)
	margin.add_theme_constant_override("margin_right", 22)
	margin.add_theme_constant_override("margin_bottom", 16)
	($Center/Panel as PanelContainer).add_theme_stylebox_override("panel", _sb_panel)
	($Center/Panel as PanelContainer).add_child(margin)

	var root_box := VBoxContainer.new()
	root_box.add_theme_constant_override("separation", 12)
	margin.add_child(root_box)

	# --- 标题行 --------------------------------------------------------------
	var title_row := HBoxContainer.new()
	title_row.add_theme_constant_override("separation", 14)
	root_box.add_child(title_row)
	_title_label = _make_label("首领政令坞", GOLD, 24)
	title_row.add_child(_title_label)
	_subtitle = _make_label("第 1 天 · 首都 #–", SMOKE, 13)
	_subtitle.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	title_row.add_child(_subtitle)
	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title_row.add_child(spacer)
	var close_button := Button.new()
	close_button.text = "关闭（Esc）"
	close_button.custom_minimum_size = Vector2(130, 38)
	_apply_button_skin(close_button)
	close_button.pressed.connect(close_panel)
	title_row.add_child(close_button)

	# --- 主体两栏 ------------------------------------------------------------
	var body := HBoxContainer.new()
	body.size_flags_vertical = Control.SIZE_EXPAND_FILL
	body.add_theme_constant_override("separation", 14)
	root_box.add_child(body)

	var left := VBoxContainer.new()
	left.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	left.size_flags_stretch_ratio = 1.0
	left.add_theme_constant_override("separation", 12)
	body.add_child(left)

	var right := VBoxContainer.new()
	right.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	right.size_flags_stretch_ratio = 1.0
	right.add_theme_constant_override("separation", 12)
	body.add_child(right)

	_build_labor_section(left)
	_build_focus_section(left)
	_build_governor_section(left)
	_build_queue_section(right)
	_build_build_section(right)

	# --- 底部结果回显 --------------------------------------------------------
	var result_panel := PanelContainer.new()
	result_panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.06, 0.07, 0.08, 0.98), Color(GOLD.r, GOLD.g, GOLD.b, 0.4), 12.0)
	)
	root_box.add_child(result_panel)
	var result_box := VBoxContainer.new()
	result_box.add_theme_constant_override("separation", 2)
	result_panel.add_child(result_box)
	_status_label = _make_label(_status_text, PAPER, 15)
	result_box.add_child(_status_label)
	_error_label = _make_label("last_error()：（尚未下达指令）", SMOKE, 11)
	_error_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	result_box.add_child(_error_label)


func _section(parent: Control, title: String) -> VBoxContainer:
	var panel := PanelContainer.new()
	panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.055, 0.065, 0.075, 0.95), Color(GOLD.r, GOLD.g, GOLD.b, 0.35), 12.0)
	)
	parent.add_child(panel)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 8)
	panel.add_child(box)
	box.add_child(_make_label(title, GOLD, 16))
	return box


func _build_labor_section(parent: Control) -> void:
	var box := _section(parent, "劳力配比 · 五通道（0–100，自动归一化）")
	var grid := GridContainer.new()
	grid.columns = 3
	grid.add_theme_constant_override("h_separation", 10)
	grid.add_theme_constant_override("v_separation", 6)
	box.add_child(grid)

	var names: PackedStringArray = _catalog_names("labor_channels", ["采集", "生产", "科研", "守卫", "狩猎"])
	for index in range(LABOR_COUNT):
		var name_label := _make_label(String(names[index]) if index < names.size() else "通道%d" % index, PAPER, 14)
		name_label.custom_minimum_size = Vector2(58, 0)
		grid.add_child(name_label)
		var slider := HSlider.new()
		slider.min_value = 0
		slider.max_value = 100
		slider.step = 1
		slider.value = 20
		slider.custom_minimum_size = Vector2(230, 26)
		slider.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		slider.value_changed.connect(_on_labor_changed)
		grid.add_child(slider)
		var value_label := _make_label("20（20%）", SMOKE, 12)
		value_label.custom_minimum_size = Vector2(96, 0)
		grid.add_child(value_label)
		_sliders.append(slider)
		_labor_labels.append(value_label)

	_norm_label = _make_label("归一化：采集 20% · 生产 30% · 科研 20% · 守卫 20% · 狩猎 10%", SMOKE, 12)
	_norm_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	box.add_child(_norm_label)

	var apply_button := Button.new()
	apply_button.text = "应用劳力政令（submit kind 0）"
	apply_button.custom_minimum_size = Vector2(0, 36)
	_apply_button_skin(apply_button, true)
	apply_button.pressed.connect(_on_apply_labor_pressed)
	box.add_child(apply_button)


func _build_focus_section(parent: Control) -> void:
	var box := _section(parent, "发展倾向（单选即下达，submit kind 5）")
	_focus_box = box.get_parent() as Control
	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 8)
	box.add_child(row)
	var names: PackedStringArray = _catalog_names("foci", ["农耕", "工匠", "战技", "巫祝", "拓荒"])
	for index in range(names.size()):
		var button := Button.new()
		button.text = "○ %s" % String(names[index])
		button.custom_minimum_size = Vector2(104, 36)
		_apply_button_skin(button)
		var focus_index := index
		button.pressed.connect(func() -> void: apply_focus(focus_index))
		row.add_child(button)
		_focus_buttons.append(button)
	_focus_label = _make_label("当前倾向：–", SMOKE, 12)
	box.add_child(_focus_label)


func _build_governor_section(parent: Control) -> void:
	var box := _section(parent, "总督模式与宏观指令（submit kind 6）")
	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 10)
	box.add_child(row)
	row.add_child(_make_label("模式", PAPER, 14))
	_mode_option = OptionButton.new()
	_mode_option.custom_minimum_size = Vector2(150, 34)
	var modes: PackedStringArray = _catalog_names("governor_modes", ["直辖", "委任总督"])
	for index in range(modes.size()):
		_mode_option.add_item(String(modes[index]), index)
	row.add_child(_mode_option)
	row.add_child(_make_label("指令", PAPER, 14))
	_order_option = OptionButton.new()
	_order_option.custom_minimum_size = Vector2(180, 34)
	var orders: PackedStringArray = _catalog_names(
		"governor_orders", ["均衡发展", "全力产粮", "专注采矿", "全力防守", "经营拓荒"]
	)
	for index in range(orders.size()):
		_order_option.add_item(String(orders[index]), index)
	row.add_child(_order_option)
	var apply_button := Button.new()
	apply_button.text = "下达总督政令"
	apply_button.custom_minimum_size = Vector2(160, 36)
	_apply_button_skin(apply_button, true)
	apply_button.pressed.connect(_on_apply_governor_pressed)
	row.add_child(apply_button)
	_governor_label = _make_label("当前模式：– · 指令：–", SMOKE, 12)
	box.add_child(_governor_label)


func _build_queue_section(parent: Control) -> void:
	var box := _section(parent, "建造队列（首都，submit kind 2 取消）")
	_stock_label = _make_label("首都库存：–", SMOKE, 12)
	_stock_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	box.add_child(_stock_label)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.custom_minimum_size = Vector2(0, 220)
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	box.add_child(scroll)
	_queue_box = VBoxContainer.new()
	_queue_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_queue_box.add_theme_constant_override("separation", 6)
	scroll.add_child(_queue_box)


func _build_build_section(parent: Control) -> void:
	var box := _section(parent, "下达建造（submit kind 1）")
	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 10)
	box.add_child(row)
	_building_option = OptionButton.new()
	_building_option.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_building_option.custom_minimum_size = Vector2(0, 34)
	_building_option.fit_to_longest_item = false
	row.add_child(_building_option)
	var build_button := Button.new()
	build_button.text = "入队建造"
	build_button.custom_minimum_size = Vector2(130, 36)
	_apply_button_skin(build_button, true)
	build_button.pressed.connect(_on_queue_build_pressed)
	row.add_child(build_button)
	box.add_child(_make_label(
		"提示：时代/资源不足会被核心拒绝，错误码在下方回显。", SMOKE, 11
	))

	var refresh_button := Button.new()
	refresh_button.text = "刷新本面板"
	refresh_button.custom_minimum_size = Vector2(0, 32)
	_apply_button_skin(refresh_button)
	refresh_button.pressed.connect(_refresh)
	box.add_child(refresh_button)


# ---------------------------------------------------------------------------
# 数据刷新
# ---------------------------------------------------------------------------

func _refresh() -> void:
	if _world == null:
		_set_status("状态：失败（世界未创建）", CINNABAR, "last_error()：（无世界实例）")
		return
	if _catalogs.is_empty():
		_catalogs = _world.catalogs()
	if _capital == 0:
		_resolve_capital()
	if _capital == 0:
		_set_status("状态：失败（找不到玩家首都）", CINNABAR, "last_error()：（snapshot 中无 is_capital 的玩家聚落）")
		return
	_detail = _world.settlement_detail(_capital)
	if _detail.is_empty():
		_set_status("状态：失败（聚落详情读取失败）", CINNABAR, "last_error()：" + String(_world.last_error()))
		return

	var stats: Dictionary = _world.stats()
	var tick: int = int(stats.get("tick", 0))
	_subtitle.text = "第 %d 天 · 首都 #%d（%d, %d）· 人口 %d · 领土半径 %d" % [
		tick + 1, _capital, int(_detail.get("center_x", 0)), int(_detail.get("center_y", 0)),
		int(_detail.get("population", 0)), int(_detail.get("territory_radius", 0)),
	]
	_refresh_labor()
	_refresh_focus()
	_refresh_governor()
	_refresh_queue()
	_refresh_build_options()


func _resolve_capital() -> void:
	_player_tribe = 0
	var snapshot: Dictionary = _world.snapshot()
	var tribes: PackedInt32Array = snapshot.get("tribes", PackedInt32Array())
	for index in range(0, tribes.size() - 6, 7):
		if tribes[index + 6] == 1:
			_player_tribe = tribes[index]
			break
	var settlements: PackedInt32Array = snapshot.get("settlements", PackedInt32Array())
	for index in range(0, settlements.size() - 6, 7):
		if settlements[index + 1] == _player_tribe and settlements[index + 6] == 1:
			_capital = settlements[index]
			return
	# 没有 is_capital 标记时退而取玩家第一座聚落。
	for index in range(0, settlements.size() - 6, 7):
		if settlements[index + 1] == _player_tribe:
			_capital = settlements[index]
			return


func _refresh_labor() -> void:
	var labor: PackedInt32Array = _detail.get("labor", PackedInt32Array())
	for index in range(LABOR_COUNT):
		if index < _sliders.size():
			var value := int(labor[index]) if index < labor.size() else 0
			_sliders[index].set_value_no_signal(clampi(value, 0, 100))
	_on_labor_changed(0)


func _refresh_focus() -> void:
	var focus: int = int(_detail.get("focus", 0))
	var names: PackedStringArray = _catalog_names("foci", ["农耕", "工匠", "战技", "巫祝", "拓荒"])
	for index in range(_focus_buttons.size()):
		var button := _focus_buttons[index]
		if index < names.size():
			button.text = ("● %s" if index == focus else "○ %s") % String(names[index])
		else:
			button.text = "○ #%d" % index
		button.add_theme_stylebox_override("normal", _sb_active if index == focus else _sb_normal)
	_focus_label.text = "当前倾向：%s（focus=%d）" % [
		String(_detail.get("focus_name", "–")), focus,
	]


func _refresh_governor() -> void:
	var mode: int = int(_detail.get("mode", 0))
	var order: int = int(_detail.get("order", 0))
	if _mode_option != null and _mode_option.item_count > 0:
		_mode_option.select(clampi(mode, 0, _mode_option.item_count - 1))
	if _order_option != null and _order_option.item_count > 0:
		_order_option.select(clampi(order, 0, _order_option.item_count - 1))
	_governor_label.text = "当前模式：%s · 指令：%s" % [
		String(_detail.get("mode_name", "–")), String(_detail.get("order_name", "–")),
	]


func _refresh_queue() -> void:
	for row in _queue_rows:
		if is_instance_valid(row):
			_queue_box.remove_child(row)
			row.queue_free()
	_queue_rows.clear()

	var stock: PackedInt32Array = _detail.get("stock", PackedInt32Array())
	var resource_names: PackedStringArray = _catalog_names(
		"resources", ["粮", "木", "石", "矿", "灵石", "兽材"]
	)
	var stock_parts := PackedStringArray()
	for index in range(resource_names.size()):
		stock_parts.append("%s %d" % [
			String(resource_names[index]), int(stock[index]) if index < stock.size() else 0,
		])
	_stock_label.text = "首都库存：" + " · ".join(stock_parts)

	var queue: Array = _detail.get("build_queue", [])
	if queue.is_empty():
		var empty := _make_label("（队列为空：在下方选择建筑入队）", SMOKE, 12)
		_queue_box.add_child(empty)
		_queue_rows.append(empty)
		return
	for index in range(queue.size()):
		var entry: Dictionary = queue[index]
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 10)
		_queue_box.add_child(row)
		var work_days := int(entry.get("work_days_done", 0))
		var build_days := int(entry.get("build_days", 0))
		var percent := int(entry.get("progress_per_mille", 0)) / 10
		var label := _make_label(
			"第 %d 项 · %s · 工日 %d/%d（%d%%）" % [
				index + 1, String(entry.get("building_name", "建筑#%d" % int(entry.get("building", 0)))),
				work_days, build_days, percent,
			],
			PAPER, 13
		)
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		row.add_child(label)
		var cancel_button := Button.new()
		cancel_button.text = "取消"
		cancel_button.custom_minimum_size = Vector2(84, 30)
		_apply_button_skin(cancel_button)
		var queue_index := index
		cancel_button.pressed.connect(func() -> void: cancel_build(queue_index))
		row.add_child(cancel_button)
		_queue_rows.append(row)


func _refresh_build_options() -> void:
	if _building_option == null:
		return
	var buildings: Array = _catalogs.get("buildings", [])
	if _building_option.item_count == buildings.size() and not buildings.is_empty():
		return
	_building_option.clear()
	_building_ids.clear()
	for index in range(buildings.size()):
		var building: Dictionary = buildings[index]
		var id := int(building.get("id", index))
		var text := "%s · T%d · 粮%d 木%d 石%d 矿%d · %d天" % [
			String(building.get("name", "?")), int(building.get("tier", 0)),
			int(building.get("cost_grain", 0)), int(building.get("cost_wood", 0)),
			int(building.get("cost_stone", 0)), int(building.get("cost_ore", 0)),
			int(building.get("build_days", 0)),
		]
		_building_option.add_item(text)
		_building_option.set_item_metadata(_building_option.item_count - 1, id)
		_building_ids.append(id)
	if not _building_ids.is_empty():
		_building_option.select(0)


func _catalog_names(key: String, fallback: Array) -> PackedStringArray:
	var raw = _catalogs.get(key, null)
	if raw is PackedStringArray and not (raw as PackedStringArray).is_empty():
		return raw as PackedStringArray
	if raw is Array and not (raw as Array).is_empty():
		var converted := PackedStringArray()
		for item in raw as Array:
			converted.append(String(item))
		return converted
	var result := PackedStringArray()
	for item in fallback:
		result.append(String(item))
	return result


# ---------------------------------------------------------------------------
# 指令（UI 按钮与 headless 冒烟共用同一入口）
# ---------------------------------------------------------------------------

func apply_labor(weights: PackedInt32Array) -> int:
	if weights.size() != LABOR_COUNT:
		_set_status("状态：失败（本地参数非法：需要 5 个权重）", CINNABAR, "last_error()：（前端校验）")
		return -1
	_ensure_capital()
	var params := {"settlement": _capital, "weights": weights}
	return _submit(0, params, "应用劳力政令")


func apply_focus(focus: int) -> int:
	var code := _submit(5, {"focus": focus}, "设置发展倾向")
	if code == 0:
		var mgr := get_node_or_null("/root/TutorialManager")
		if mgr != null:
			mgr.notify_focus_selected()
	return code


func apply_governor(mode: int, order: int) -> int:
	_ensure_capital()
	return _submit(6, {"settlement": _capital, "mode": mode, "order": order}, "下达总督政令")


func queue_build(building: int) -> int:
	_ensure_capital()
	return _submit(1, {"settlement": _capital, "building": building}, "入队建造")


func cancel_build(index: int) -> int:
	_ensure_capital()
	return _submit(2, {"settlement": _capital, "index": index}, "取消建造")


## 指令参数里带 settlement 的方法必须先定位首都（_submit 里的兜底在参数构造之后，太晚）。
func _ensure_capital() -> void:
	if _capital == 0 and _world != null:
		_resolve_capital()


func _submit(kind: int, params: Dictionary, action: String) -> int:
	if _world == null:
		_set_status("状态：失败（世界未创建）", CINNABAR, "last_error()：（无世界实例）")
		return -1
	if _capital == 0:
		_resolve_capital()
	if _capital == 0:
		_set_status("状态：失败（找不到玩家首都）", CINNABAR, "last_error()：（snapshot 中无玩家聚落）")
		return -1
	var code := int(_world.submit_command(kind, params))
	_last_code = code
	_last_action = action
	_last_error_text = String(_world.last_error())
	if code == 0:
		_set_status("状态：成功 · %s 已受理" % action, JADE, _last_error_text)
	else:
		var error_name := String(ERROR_NAMES.get(-code, "未知错误"))
		_set_status("状态：失败（错误码 %d：%s）" % [-code, error_name], CINNABAR, _last_error_text)
	_refresh()
	return code


func _set_status(text: String, color: Color, error_text: String) -> void:
	_status_text = text
	if _status_label != null:
		_status_label.text = text
		_status_label.add_theme_color_override("font_color", color)
	if _error_label != null:
		_error_label.text = "last_error()：%s" % ("（空）" if error_text.is_empty() else error_text)


func _on_labor_changed(_value: float) -> void:
	var values: Array[int] = []
	var total := 0
	for slider in _sliders:
		var value := int(slider.value)
		values.append(value)
		total += value
	var names: PackedStringArray = _catalog_names("labor_channels", ["采集", "生产", "科研", "守卫", "狩猎"])
	var parts := PackedStringArray()
	for index in range(values.size()):
		var percent := 0 if total <= 0 else int(round(float(values[index]) * 100.0 / float(total)))
		if index < _labor_labels.size():
			_labor_labels[index].text = "%d（%d%%）" % [values[index], percent]
		parts.append("%s %d%%" % [String(names[index]) if index < names.size() else "通道%d" % index, percent])
	_norm_label.text = "归一化：" + " · ".join(parts)


func _on_apply_labor_pressed() -> void:
	var weights := PackedInt32Array()
	for slider in _sliders:
		weights.append(int(slider.value))
	apply_labor(weights)


func _on_apply_governor_pressed() -> void:
	var mode := _mode_option.selected if _mode_option != null else 0
	var order := _order_option.selected if _order_option != null else 0
	apply_governor(mode, order)


func _on_queue_build_pressed() -> void:
	if _building_option == null or _building_option.item_count == 0:
		return
	var id := int(_building_option.get_item_metadata(_building_option.selected))
	queue_build(id)


func _make_label(text: String, color: Color, size: int) -> Label:
	var label := Label.new()
	label.text = text
	label.add_theme_color_override("font_color", color)
	label.add_theme_font_size_override("font_size", size)
	return label
