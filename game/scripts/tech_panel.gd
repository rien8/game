extends Control
## P4.3 科技树：四主干 × 四时代共 18 项。
##
## 数据源：
##   * world.catalogs().techs        —— 名称 / 分支 / 时代 / 成本 / 前置掩码（单一真相源 C++ 表）
##   * world.snapshot().tribes       —— 玩家部落 tech_mask_lo/hi（交错 7 字段，字段 2/3）
##   * world.settlement_detail(cap)  —— 当前在研科技 / 进度 / 成本（核心 Tribe.researching）
## 指令映射：点击科技 -> submit_command(4, {tech:int})（kind 4 = SetResearch）。
## 底部统一回显 成功 / 失败（错误码 N：中文）+ last_error()。

signal closed

const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const CINNABAR := Color("#C84B31")
const JADE := Color("#4EA88F")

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

const BRANCH_COUNT := 4
const ERA_NAMES_FALLBACK := ["蒙昧纪", "薪火纪", "戮妖纪", "神话纪"]

var _world = null
var _catalogs: Dictionary = {}
var _capital := 0
var _player_tribe := 0
var _detail: Dictionary = {}
var _lit_mask := 0

var _buttons: Array[Button] = []
var _button_by_tech: Dictionary = {}
var _tech_body: HBoxContainer = null
var _research_label: Label = null
var _progress_bar: ProgressBar = null
var _era_label: Label = null
var _status_label: Label = null
var _error_label: Label = null

var _sb_normal: StyleBoxFlat = null
var _sb_active: StyleBoxFlat = null
var _sb_lit: StyleBoxFlat = null
var _sb_ready: StyleBoxFlat = null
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


func setup(world) -> void:
	_world = world
	_catalogs = _world.catalogs() if _world != null else {}
	if is_node_ready():
		_refresh()


func close_panel() -> void:
	closed.emit()


func refresh() -> void:
	_refresh()


func lit_mask() -> int:
	return _lit_mask


func researching() -> int:
	return int(_detail.get("researching", -1))


func tech_count() -> int:
	return (_catalogs.get("techs", []) as Array).size()


func status_text() -> String:
	return _status_text


func last_result() -> Dictionary:
	return {
		"code": _last_code,
		"action": _last_action,
		"status": _status_text,
		"error": _last_error_text,
	}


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
	_sb_normal = _flat_style(Color(0.10, 0.115, 0.125, 0.96), Color(GOLD.r, GOLD.g, GOLD.b, 0.30))
	_sb_active = _flat_style(Color(0.24, 0.19, 0.11, 0.98), GOLD)
	_sb_lit = _flat_style(Color(0.10, 0.20, 0.17, 0.98), Color(JADE.r, JADE.g, JADE.b, 0.9))
	_sb_ready = _flat_style(Color(0.13, 0.115, 0.085, 0.98), Color(GOLD.r, GOLD.g, GOLD.b, 0.65))
	_sb_panel = _flat_style(Color(0.075, 0.088, 0.10, 0.97), Color(GOLD.r, GOLD.g, GOLD.b, 0.55))
	_sb_panel.set_corner_radius_all(6)
	_sb_focus = StyleBoxFlat.new()
	_sb_focus.bg_color = Color(0, 0, 0, 0)
	_sb_focus.border_color = GOLD
	_sb_focus.set_border_width_all(2)
	_sb_focus.set_corner_radius_all(4)


func _flat_style(fill: Color, border: Color) -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	style.bg_color = fill
	style.border_color = border
	style.set_border_width_all(1)
	style.set_corner_radius_all(4)
	style.content_margin_left = 10.0
	style.content_margin_top = 6.0
	style.content_margin_right = 10.0
	style.content_margin_bottom = 6.0
	return style


func _apply_button_skin(button: Button, style: StyleBoxFlat = null) -> void:
	var normal: StyleBoxFlat = style if style != null else _sb_normal
	button.add_theme_stylebox_override("normal", normal)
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
	button.add_theme_font_size_override("font_size", 13)


# ---------------------------------------------------------------------------
# 界面（静态骨架；科技按钮的文本/颜色在 _refresh 中按状态刷新）
# ---------------------------------------------------------------------------

func _build_ui() -> void:
	var margin := MarginContainer.new()
	margin.add_theme_constant_override("margin_left", 22)
	margin.add_theme_constant_override("margin_top", 16)
	margin.add_theme_constant_override("margin_right", 22)
	margin.add_theme_constant_override("margin_bottom", 14)
	($Center/Panel as PanelContainer).add_theme_stylebox_override("panel", _sb_panel)
	($Center/Panel as PanelContainer).add_child(margin)

	var root_box := VBoxContainer.new()
	root_box.add_theme_constant_override("separation", 10)
	margin.add_child(root_box)

	var title_row := HBoxContainer.new()
	title_row.add_theme_constant_override("separation", 14)
	root_box.add_child(title_row)
	title_row.add_child(_make_label("科技树 · 四主干 × 四时代", GOLD, 24))
	_era_label = _make_label("当前时代：–", SMOKE, 13)
	_era_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	title_row.add_child(_era_label)
	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title_row.add_child(spacer)
	var close_button := Button.new()
	close_button.text = "关闭（Esc）"
	close_button.custom_minimum_size = Vector2(130, 36)
	_apply_button_skin(close_button)
	close_button.pressed.connect(close_panel)
	title_row.add_child(close_button)

	# --- 在研进度条 ----------------------------------------------------------
	var research_panel := PanelContainer.new()
	research_panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.055, 0.065, 0.075, 0.95), Color(GOLD.r, GOLD.g, GOLD.b, 0.35))
	)
	root_box.add_child(research_panel)
	var research_box := VBoxContainer.new()
	research_box.add_theme_constant_override("separation", 4)
	research_panel.add_child(research_box)
	_research_label = _make_label("在研：–", PAPER, 15)
	research_box.add_child(_research_label)
	_progress_bar = ProgressBar.new()
	_progress_bar.max_value = 100
	_progress_bar.value = 0
	_progress_bar.show_percentage = false
	_progress_bar.custom_minimum_size = Vector2(0, 12)
	var bg := StyleBoxFlat.new()
	bg.bg_color = Color(0.05, 0.06, 0.07, 1.0)
	bg.border_color = Color(GOLD.r, GOLD.g, GOLD.b, 0.5)
	bg.set_border_width_all(1)
	bg.set_corner_radius_all(3)
	var fill := StyleBoxFlat.new()
	fill.bg_color = Color(JADE.r, JADE.g, JADE.b, 0.85)
	fill.set_corner_radius_all(3)
	_progress_bar.add_theme_stylebox_override("background", bg)
	_progress_bar.add_theme_stylebox_override("fill", fill)
	research_box.add_child(_progress_bar)

	# --- 四主干列（延后到 catalogs 可用时再建，见 _ensure_tech_columns）------
	_tech_body = HBoxContainer.new()
	_tech_body.size_flags_vertical = Control.SIZE_EXPAND_FILL
	_tech_body.add_theme_constant_override("separation", 10)
	root_box.add_child(_tech_body)

	# --- 底部结果回显 --------------------------------------------------------
	var result_panel := PanelContainer.new()
	result_panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.06, 0.07, 0.08, 0.98), Color(GOLD.r, GOLD.g, GOLD.b, 0.4))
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


func _make_label(text: String, color: Color, size: int) -> Label:
	var label := Label.new()
	label.text = text
	label.add_theme_color_override("font_color", color)
	label.add_theme_font_size_override("font_size", size)
	return label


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
		_set_status("状态：失败（找不到玩家首都）", CINNABAR, "last_error()：（snapshot 中无玩家聚落）")
		return

	# 已点亮科技：解码 snapshot().tribes 的 tech_mask_lo / tech_mask_hi（字段 2 / 3）。
	var snapshot: Dictionary = _world.snapshot()
	var tribes: PackedInt32Array = snapshot.get("tribes", PackedInt32Array())
	_lit_mask = 0
	for index in range(0, tribes.size() - 6, 7):
		if tribes[index + 6] != 1:
			continue
		var low := int(tribes[index + 2]) & 0xFFFFFFFF
		var high := int(tribes[index + 3]) & 0xFFFFFFFF
		_lit_mask = low | (high << 32)
		break

	_detail = _world.settlement_detail(_capital)
	var techs: Array = _catalogs.get("techs", [])
	var eras: PackedStringArray = _catalog_names("eras", ERA_NAMES_FALLBACK)
	var researching := int(_detail.get("researching", int(techs.size())))
	var progress := int(_detail.get("research_progress", 0))
	var cost := int(_detail.get("research_cost", 0))
	var lit_count := 0
	var era_index := 0
	for index in range(techs.size()):
		if ((_lit_mask >> index) & 1) != 0:
			lit_count += 1
			era_index = maxi(era_index, int((techs[index] as Dictionary).get("era", 0)))
	if era_index >= eras.size():
		era_index = eras.size() - 1
	_era_label.text = "当前时代：%s · 已点亮 %d/%d 项" % [
		String(eras[era_index]), lit_count, techs.size(),
	]
	if researching >= 0 and researching < techs.size() and cost > 0:
		var research_tech: Dictionary = techs[researching]
		_research_label.text = "在研：%s（%d / %d 文明点，%.0f%%）" % [
			String(research_tech.get("name", "科技#%d" % researching)), progress, cost,
			clampf(float(progress) * 100.0 / float(cost), 0.0, 100.0),
		]
		_progress_bar.max_value = maxi(1, cost)
		_progress_bar.value = progress
	else:
		_research_label.text = "在研：无（点击任一科技开始研究）"
		_progress_bar.max_value = 100
		_progress_bar.value = 0

	_ensure_tech_columns()
	for index in range(techs.size()):
		var tech: Dictionary = techs[index]
		var tech_id := int(tech.get("id", index))
		if not _button_by_tech.has(tech_id):
			continue
		var button: Button = _button_by_tech[tech_id]
		var lit := ((_lit_mask >> tech_id) & 1) != 0
		var in_progress := researching == tech_id
		var prereq_mask := int(tech.get("prereq_mask", 0))
		var prereq_ready := (prereq_mask == 0) or ((_lit_mask & prereq_mask) == prereq_mask)
		var prereqs: PackedInt32Array = tech.get("prereqs", PackedInt32Array())
		var prereq_text := "无"
		if prereqs.size() > 0:
			var names := PackedStringArray()
			for id in prereqs:
				if id >= 0 and id < techs.size():
					names.append(String((techs[id] as Dictionary).get("name", "科技#%d" % id)))
			prereq_text = " / ".join(names)
		var status := "可研究"
		var status_color := GOLD
		var style := _sb_ready
		if lit:
			status = "已点亮"
			status_color = JADE
			style = _sb_lit
		elif in_progress:
			status = "在研"
			status_color = Color(1.0, 0.86, 0.55, 1.0)
			style = _sb_active
		elif not prereq_ready:
			status = "前置未满足"
			status_color = SMOKE
			style = _sb_normal
		button.text = "%s · %s（%d 点）\n前置：%s\n%s" % [
			String(tech.get("era_name", "")), String(tech.get("name", "")),
			int(tech.get("cost", 0)), prereq_text, status,
		]
		_apply_button_skin(button, style)
		button.add_theme_color_override("font_color", status_color)


## catalogs 在 _ready 时可能还没注入（setup 晚于入树），科技按钮改到首次刷新时构建。
func _ensure_tech_columns() -> void:
	if not _buttons.is_empty() or _tech_body == null:
		return
	var techs: Array = _catalogs.get("techs", [])
	if techs.is_empty():
		return
	var branch_names: PackedStringArray = _catalog_names(
		"tech_branches", ["百工冶炼", "神农百草", "巫祝图腾", "城防开拓"]
	)
	var era_names: PackedStringArray = _catalog_names("eras", ERA_NAMES_FALLBACK)
	var branch_total: int = maxi(BRANCH_COUNT, branch_names.size())
	for branch in range(branch_total):
		var column := VBoxContainer.new()
		column.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		column.add_theme_constant_override("separation", 5)
		_tech_body.add_child(column)
		column.add_child(_make_label(
			String(branch_names[branch]) if branch < branch_names.size() else "主干%d" % branch,
			GOLD, 16
		))
		var last_era := -1
		for index in range(techs.size()):
			var tech: Dictionary = techs[index]
			if int(tech.get("branch", -1)) != branch:
				continue
			var era := int(tech.get("era", 0))
			if era != last_era:
				last_era = era
				column.add_child(_make_label(
					String(era_names[era]) if era < era_names.size() else "时代%d" % era, SMOKE, 11
				))
			var button := Button.new()
			button.custom_minimum_size = Vector2(0, 60)
			button.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			button.alignment = HORIZONTAL_ALIGNMENT_LEFT
			button.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
			_apply_button_skin(button)
			var tech_id := int(tech.get("id", index))
			button.pressed.connect(func() -> void: set_research(tech_id))
			column.add_child(button)
			_buttons.append(button)
			_button_by_tech[tech_id] = button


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
	for index in range(0, settlements.size() - 6, 7):
		if settlements[index + 1] == _player_tribe:
			_capital = settlements[index]
			return


func _set_status(text: String, color: Color, error_text: String) -> void:
	_status_text = text
	if _status_label != null:
		_status_label.text = text
		_status_label.add_theme_color_override("font_color", color)
	if _error_label != null:
		_error_label.text = "last_error()：%s" % ("（空）" if error_text.is_empty() else error_text)


# ---------------------------------------------------------------------------
# 指令（按钮与 headless 冒烟共用）
# ---------------------------------------------------------------------------

func set_research(tech: int) -> int:
	if _world == null:
		_set_status("状态：失败（世界未创建）", CINNABAR, "last_error()：（无世界实例）")
		return -1
	if _capital == 0:
		_resolve_capital()
	var code := int(_world.submit_command(4, {"tech": tech}))
	_last_code = code
	_last_action = "设置研究·科技#%d" % tech
	var error_text := String(_world.last_error())
	_last_error_text = error_text
	if code == 0:
		_set_status("状态：成功 · 已开始研究科技 #%d" % tech, JADE, error_text)
	else:
		_set_status("状态：失败（错误码 %d：%s）" % [
			-code, String(ERROR_NAMES.get(-code, "未知错误")),
		], CINNABAR, error_text)
	_refresh()
	return code
