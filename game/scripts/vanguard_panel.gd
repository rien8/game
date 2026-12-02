extends Control
## P4.3 先遣队：组建表单 + 现有队伍列表 + 移动 / 定居。
##
## 指令映射（kind 见 core/include/sim/commands.h）：
##   组建 -> submit_command(7, {origin: 首都id, human_ids: [...], member_count: 1..5,
##                              target_x, target_y})   // 成员必须属于首都且存活
##   移动 -> submit_command(8, {vanguard: id, target_x, target_y})
##   定居 -> submit_command(9, {vanguard: id})
## 数据源：snapshot().vanguards（交错 [id,x,y,member_count,supplies,arrived,settled,alive]）、
##         snapshot().humans（选成员）、snapshot().width/height（目标坐标范围）。
## 注意：验收清单里 FormVanguard 的参数表漏了 human_ids；bind 层 read_party_members 要求
## 成员 id 列表，本面板从 snapshot().humans 里按「属于首都 + alive」筛选，见汇报。

signal closed

const Glossary := preload("res://scripts/tutorial/glossary_data.gd")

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

const VANGUARD_STRIDE := 8
const HUMAN_STRIDE := 5
const MAX_MEMBERS := 5

var _world = null
var _catalogs: Dictionary = {}
var _capital := 0
var _player_tribe := 0
var _snapshot: Dictionary = {}
var _teams: Array = []
var _available_humans: PackedInt32Array = PackedInt32Array()

var _spin_x: SpinBox = null
var _spin_y: SpinBox = null
var _member_slider: HSlider = null
var _member_label: Label = null
var _humans_label: Label = null
var _form_hint: Label = null
var _team_box: VBoxContainer = null
var _team_rows: Array[Node] = []
var _team_count_label: Label = null
var _subtitle: Label = null
var _status_label: Label = null
var _error_label: Label = null
var _form_button: Button = null

var _sb_normal: StyleBoxFlat = null
var _sb_active: StyleBoxFlat = null
var _sb_panel: StyleBoxFlat = null
var _sb_focus: StyleBoxFlat = null

var _spins_initialized := false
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
	if mgr != null and _form_button != null:
		mgr.register_target("btn_dispatch_vanguard", _form_button)


func _exit_tree() -> void:
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null and _form_button != null:
		mgr.unregister_target("btn_dispatch_vanguard", _form_button)


func setup(world) -> void:
	_world = world
	_catalogs = _world.catalogs() if _world != null else {}
	if is_node_ready():
		_refresh()


func close_panel() -> void:
	closed.emit()


func refresh() -> void:
	_refresh()


func team_count() -> int:
	return _teams.size()


func available_humans() -> int:
	return _available_humans.size()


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
	_sb_normal = _flat_style(Color(0.10, 0.115, 0.125, 0.96), Color(GOLD.r, GOLD.g, GOLD.b, 0.35))
	_sb_active = _flat_style(Color(0.24, 0.19, 0.11, 0.98), GOLD)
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
	style.content_margin_left = 12.0
	style.content_margin_top = 6.0
	style.content_margin_right = 12.0
	style.content_margin_bottom = 6.0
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
	title_row.add_child(_make_label("先遣队 · 组建 / 行军 / 定居", GOLD, 24))
	_subtitle = _make_label("第 1 天 · 首都 #–", SMOKE, 13)
	_subtitle.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	title_row.add_child(_subtitle)
	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title_row.add_child(spacer)
	var close_button := Button.new()
	close_button.text = "关闭（Esc）"
	close_button.custom_minimum_size = Vector2(130, 36)
	_apply_button_skin(close_button)
	close_button.pressed.connect(close_panel)
	title_row.add_child(close_button)

	var body := HBoxContainer.new()
	body.size_flags_vertical = Control.SIZE_EXPAND_FILL
	body.add_theme_constant_override("separation", 14)
	root_box.add_child(body)

	var left := VBoxContainer.new()
	left.custom_minimum_size = Vector2(440, 0)
	left.add_theme_constant_override("separation", 10)
	body.add_child(left)
	var right := VBoxContainer.new()
	right.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	right.add_theme_constant_override("separation", 10)
	body.add_child(right)

	_build_form(left)
	_build_teams(right)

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


func _build_form(parent: Control) -> void:
	var panel := PanelContainer.new()
	panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.055, 0.065, 0.075, 0.95), Color(GOLD.r, GOLD.g, GOLD.b, 0.35))
	)
	parent.add_child(panel)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 9)
	panel.add_child(box)
	box.add_child(_make_label("组建先遣队（submit kind 7）", GOLD, 16))
	box.add_child(_make_label(
		"核心门槛：主城人口 ≥ 15 · 粮 200 / 木 100 / 石 50 · 科技【木轮推车】或【独木舟】。",
		SMOKE, 11
	))

	var target_row := HBoxContainer.new()
	target_row.add_theme_constant_override("separation", 10)
	box.add_child(target_row)
	target_row.add_child(_make_label("目标 X", PAPER, 14))
	_spin_x = SpinBox.new()
	_spin_x.min_value = 0
	_spin_x.max_value = 191
	_spin_x.step = 1
	_spin_x.custom_minimum_size = Vector2(110, 34)
	target_row.add_child(_spin_x)
	target_row.add_child(_make_label("目标 Y", PAPER, 14))
	_spin_y = SpinBox.new()
	_spin_y.min_value = 0
	_spin_y.max_value = 191
	_spin_y.step = 1
	_spin_y.custom_minimum_size = Vector2(110, 34)
	target_row.add_child(_spin_y)

	var member_row := HBoxContainer.new()
	member_row.add_theme_constant_override("separation", 10)
	box.add_child(member_row)
	member_row.add_child(_make_label("成员数", PAPER, 14))
	_member_slider = HSlider.new()
	_member_slider.min_value = 1
	_member_slider.max_value = MAX_MEMBERS
	_member_slider.step = 1
	_member_slider.value = 1
	_member_slider.custom_minimum_size = Vector2(200, 28)
	_member_slider.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	_member_slider.value_changed.connect(_on_member_changed)
	member_row.add_child(_member_slider)
	_member_label = _make_label("1 人", SMOKE, 13)
	member_row.add_child(_member_label)

	_humans_label = _make_label("首都可用族人：–", SMOKE, 12)
	box.add_child(_humans_label)

	var form_button := Button.new()
	form_button.text = "组建先遣队"
	form_button.custom_minimum_size = Vector2(0, 38)
	Glossary.attach_text(form_button, Glossary.get_definition("先遣者"))
	_apply_button_skin(form_button, true)
	form_button.pressed.connect(_on_form_pressed)
	box.add_child(form_button)
	_form_button = form_button

	_form_hint = _make_label(
		"成员自动从首都存活族人中挑选（snapshot().humans，settlement==首都）。", SMOKE, 11
	)
	_form_hint.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	box.add_child(_form_hint)


func _build_teams(parent: Control) -> void:
	var panel := PanelContainer.new()
	panel.size_flags_vertical = Control.SIZE_EXPAND_FILL
	panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.055, 0.065, 0.075, 0.95), Color(GOLD.r, GOLD.g, GOLD.b, 0.35))
	)
	parent.add_child(panel)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 8)
	panel.add_child(box)

	var head := HBoxContainer.new()
	head.add_theme_constant_override("separation", 10)
	box.add_child(head)
	head.add_child(_make_label("现有队伍（snapshot().vanguards）", GOLD, 16))
	_team_count_label = _make_label("0 支", SMOKE, 12)
	_team_count_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	head.add_child(_team_count_label)
	var gap := Control.new()
	gap.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	head.add_child(gap)
	var refresh_button := Button.new()
	refresh_button.text = "刷新"
	refresh_button.custom_minimum_size = Vector2(100, 32)
	_apply_button_skin(refresh_button)
	refresh_button.pressed.connect(_refresh)
	head.add_child(refresh_button)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	box.add_child(scroll)
	_team_box = VBoxContainer.new()
	_team_box.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_team_box.add_theme_constant_override("separation", 6)
	scroll.add_child(_team_box)


func _make_label(text: String, color: Color, size: int) -> Label:
	var label := Label.new()
	label.text = text
	label.add_theme_color_override("font_color", color)
	label.add_theme_font_size_override("font_size", size)
	return label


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
	_snapshot = _world.snapshot()
	var stats: Dictionary = _world.stats()
	var width := int(_snapshot.get("width", 128))
	var height := int(_snapshot.get("height", 128))
	_spin_x.max_value = maxi(0, width - 1)
	_spin_y.max_value = maxi(0, height - 1)

	_collect_humans()
	_collect_teams()
	_team_count_label.text = "%d 支" % _teams.size()
	_humans_label.text = "首都可用族人：%d 人（已派出的族人 settlement 为空，不会再被选中）" % _available_humans.size()
	_on_member_changed(_member_slider.value)
	_subtitle.text = "第 %d 天 · 首都 #%d · 全图队伍 %d 支" % [
		int(stats.get("tick", 0)) + 1, _capital, _teams.size(),
	]
	_render_teams()

	if not _spins_initialized:
		_spins_initialized = true
		var settlements: PackedInt32Array = _snapshot.get("settlements", PackedInt32Array())
		var default_target_x := 0
		var default_target_y := 0
		for index in range(0, settlements.size() - 6, 7):
			if settlements[index] == _capital:
				default_target_x = settlements[index + 2] + 2
				default_target_y = settlements[index + 3] + 2
				break
		_spin_x.set_value_no_signal(clampi(default_target_x, 0, int(_spin_x.max_value)))
		_spin_y.set_value_no_signal(clampi(default_target_y, 0, int(_spin_y.max_value)))


## 从 snapshot().humans 里选首都的存活族人（成员必须属于 origin.jobs 才可能被核心接受）。
func _collect_humans() -> void:
	_available_humans = PackedInt32Array()
	var humans: PackedInt32Array = _snapshot.get("humans", PackedInt32Array())
	for index in range(0, humans.size() - 4, HUMAN_STRIDE):
		if humans[index + 3] == _capital and humans[index + 4] == 1:
			_available_humans.append(humans[index])
	var limit := mini(MAX_MEMBERS, _available_humans.size())
	if _member_slider != null:
		_member_slider.max_value = maxi(1, limit)
		_member_slider.set_value_no_signal(clampi(int(_member_slider.value), 1, maxi(1, limit)))


func _collect_teams() -> void:
	_teams.clear()
	var vanguards: PackedInt32Array = _snapshot.get("vanguards", PackedInt32Array())
	for index in range(0, vanguards.size() - 7, VANGUARD_STRIDE):
		_teams.append({
			"id": vanguards[index],
			"x": vanguards[index + 1],
			"y": vanguards[index + 2],
			"member_count": vanguards[index + 3],
			"supplies": vanguards[index + 4],
			"arrived": vanguards[index + 5] == 1,
			"settled": vanguards[index + 6] == 1,
			"alive": vanguards[index + 7] == 1,
		})


func _render_teams() -> void:
	for row in _team_rows:
		if is_instance_valid(row):
			_team_box.remove_child(row)
			row.queue_free()
	_team_rows.clear()
	if _teams.is_empty():
		var empty := _make_label(
			"暂无先遣队。组建需要主城人口 ≥ 15、粮 200 / 木 100 / 石 50，以及交通科技"
			+ "（木轮推车 / 独木舟）；条件不足时下方状态行会回显核心错误码。",
			SMOKE, 13
		)
		empty.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		empty.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		_team_box.add_child(empty)
		_team_rows.append(empty)
		return
	for index in range(_teams.size()):
		var team: Dictionary = _teams[index]
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 10)
		_team_box.add_child(row)
		var state := "行军中"
		var color := PAPER
		if int(team.get("settled", 0)) == 1:
			state = "已定居"
			color = JADE
		elif int(team.get("alive", 0)) != 1:
			state = "已覆没"
			color = CINNABAR
		elif bool(team.get("arrived", false)):
			state = "已抵达"
			color = JADE
		var label := _make_label(
			"#%d · (%d, %d) · 成员 %d · 口粮 %d 天 · %s" % [
				int(team.get("id", 0)), int(team.get("x", 0)), int(team.get("y", 0)),
				int(team.get("member_count", 0)), int(team.get("supplies", 0)), state,
			],
			color, 13
		)
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		row.add_child(label)
		var team_id := int(team.get("id", 0))
		var move_button := Button.new()
		move_button.text = "移动到 X/Y"
		move_button.custom_minimum_size = Vector2(116, 30)
		_apply_button_skin(move_button)
		move_button.disabled = int(team.get("alive", 0)) != 1 or int(team.get("settled", 0)) == 1
		move_button.pressed.connect(func() -> void: _on_move_pressed(team_id))
		row.add_child(move_button)
		var settle_button := Button.new()
		settle_button.text = "定居"
		settle_button.custom_minimum_size = Vector2(80, 30)
		_apply_button_skin(settle_button)
		settle_button.disabled = int(team.get("alive", 0)) != 1 \
			or int(team.get("settled", 0)) == 1 or not bool(team.get("arrived", false))
		settle_button.pressed.connect(func() -> void: settle_vanguard(team_id))
		row.add_child(settle_button)
		_team_rows.append(row)


func _on_member_changed(value: float) -> void:
	if _member_label != null:
		_member_label.text = "%d 人" % int(value)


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

func form_vanguard(target_x: int, target_y: int, member_count: int) -> int:
	if _world == null:
		_set_status("状态：失败（世界未创建）", CINNABAR, "last_error()：（无世界实例）")
		return -1
	if _capital == 0 or _snapshot.is_empty():
		_refresh()
	_collect_humans()
	var count := clampi(member_count, 1, mini(MAX_MEMBERS, _available_humans.size()))
	if _available_humans.is_empty():
		_set_status(
			"状态：失败（本地校验：首都无可用族人，无法组建）", CINNABAR,
			"last_error()：（snapshot().humans 中无 settlement==首都 的存活族人）"
		)
		return -1
	var members := PackedInt32Array()
	for index in range(count):
		members.append(_available_humans[index])
	var params := {
		"origin": _capital,
		"human_ids": members,
		"member_count": count,
		"target_x": target_x,
		"target_y": target_y,
	}
	var code := _submit(7, params, "组建先遣队（%d 人 → (%d, %d)）" % [count, target_x, target_y])
	return code


func move_vanguard(vanguard_id: int, target_x: int, target_y: int) -> int:
	return _submit(8, {
		"vanguard": vanguard_id, "target_x": target_x, "target_y": target_y,
	}, "先遣队 #%d 移动 → (%d, %d)" % [vanguard_id, target_x, target_y])


func settle_vanguard(vanguard_id: int) -> int:
	return _submit(9, {"vanguard": vanguard_id}, "先遣队 #%d 定居" % vanguard_id)


func _submit(kind: int, params: Dictionary, action: String) -> int:
	if _world == null:
		_set_status("状态：失败（世界未创建）", CINNABAR, "last_error()：（无世界实例）")
		return -1
	if _capital == 0:
		_resolve_capital()
	var code := int(_world.submit_command(kind, params))
	_last_code = code
	_last_action = action
	var error_text := String(_world.last_error())
	_last_error_text = error_text
	if code == 0:
		_set_status("状态：成功 · %s 已受理" % action, JADE, error_text)
	else:
		_set_status("状态：失败（错误码 %d：%s）" % [
			-code, String(ERROR_NAMES.get(-code, "未知错误")),
		], CINNABAR, error_text)
	_refresh()
	return code


func _on_form_pressed() -> void:
	form_vanguard(int(_spin_x.value), int(_spin_y.value), int(_member_slider.value))


func _on_move_pressed(vanguard_id: int) -> void:
	move_vanguard(vanguard_id, int(_spin_x.value), int(_spin_y.value))
