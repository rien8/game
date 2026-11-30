extends Control
## P4.3 异兽志：24 物种静态图鉴（阶位 / 体型 / 栖息域 / 主掉落 / 进化注记）。
##
## 数据源：world.catalogs().species（直接遍历 C++ data/species_defs.h 的 SPECIES_DEFS）。
## 说明：核心没有「击杀统计」查询接口（Agent/Beast 只有当前存活个体），所以本面板是
## 静态图鉴 + 图鉴筛选，不下达指令，也不伪造击杀数（缺口见汇报 Q38 之外的桥接缺口说明）。

signal closed

const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const CINNABAR := Color("#C84B31")
const JADE := Color("#4EA88F")

const TIER_COLORS := [JADE, Color("#C88A5A"), Color("#B45C6A"), Color("#8E6FB0")]

var _world = null
var _catalogs: Dictionary = {}
var _species: Array = []
var _cards: Array[PanelContainer] = []
var _card_tiers: Array[int] = []

var _grid: GridContainer = null
var _count_label: Label = null
var _status_label: Label = null
var _filter_buttons: Array[Button] = []
var _filter_tier := -1

var _sb_normal: StyleBoxFlat = null
var _sb_active: StyleBoxFlat = null
var _sb_panel: StyleBoxFlat = null
var _sb_card: StyleBoxFlat = null
var _sb_focus: StyleBoxFlat = null

var _status_text := "状态：静态图鉴（不下达指令）"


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


func card_count() -> int:
	return _cards.size()


func status_text() -> String:
	return _status_text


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
	_sb_card = _flat_style(Color(0.06, 0.072, 0.082, 0.98), Color(GOLD.r, GOLD.g, GOLD.b, 0.28))
	_sb_card.set_corner_radius_all(5)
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


func _apply_button_skin(button: Button, active: bool = false) -> void:
	button.add_theme_stylebox_override("normal", _sb_active if active else _sb_normal)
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
	_status_label = null

	var title_row := HBoxContainer.new()
	title_row.add_theme_constant_override("separation", 14)
	root_box.add_child(title_row)
	title_row.add_child(_make_label("异兽志 · 山海二十四兽", GOLD, 24))
	_count_label = _make_label("24 物种", SMOKE, 13)
	_count_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	title_row.add_child(_count_label)
	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title_row.add_child(spacer)
	var close_button := Button.new()
	close_button.text = "关闭（Esc）"
	close_button.custom_minimum_size = Vector2(130, 36)
	_apply_button_skin(close_button)
	close_button.pressed.connect(close_panel)
	title_row.add_child(close_button)

	# --- 阶位筛选 ------------------------------------------------------------
	var filter_row := HBoxContainer.new()
	filter_row.add_theme_constant_override("separation", 8)
	root_box.add_child(filter_row)
	var filter_names := ["全部", "祥兽", "凶兽", "妖王", "太古灾厄"]
	for index in range(filter_names.size()):
		var button := Button.new()
		button.text = String(filter_names[index])
		button.custom_minimum_size = Vector2(110, 32)
		_apply_button_skin(button, index == 0)
		var tier := index - 1
		button.pressed.connect(func() -> void: _set_filter(tier))
		filter_row.add_child(button)
		_filter_buttons.append(button)
	filter_row.add_child(_make_label(
		"点击筛选阶位；静态图鉴数据源 catalogs().species。", SMOKE, 12
	))

	# --- 卡片网格 ------------------------------------------------------------
	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	root_box.add_child(scroll)
	_grid = GridContainer.new()
	_grid.columns = 3
	_grid.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_grid.add_theme_constant_override("h_separation", 10)
	_grid.add_theme_constant_override("v_separation", 10)
	scroll.add_child(_grid)

	# --- 底部结果行 ----------------------------------------------------------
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
	var error_label := _make_label(
		"last_error()：（本面板只读图鉴，不下达指令）", SMOKE, 11
	)
	result_box.add_child(error_label)


func _make_label(text: String, color: Color, size: int) -> Label:
	var label := Label.new()
	label.text = text
	label.add_theme_color_override("font_color", color)
	label.add_theme_font_size_override("font_size", size)
	return label


# ---------------------------------------------------------------------------
# 数据刷新（卡片的静态内容只建一次；筛选只切 visible）
# ---------------------------------------------------------------------------

func _refresh() -> void:
	if _world == null:
		_set_status("状态：失败（世界未创建）", CINNABAR)
		return
	if _catalogs.is_empty():
		_catalogs = _world.catalogs()
	_species = _catalogs.get("species", [])
	if _cards.is_empty() and not _species.is_empty():
		_build_cards()
	_apply_filter()
	_count_label.text = "%d 物种（当前显示 %d）" % [_species.size(), _visible_count()]
	_set_status(
		"状态：只读图鉴 · %d 物种（核心无击杀统计接口，显示静态表）" % _species.size(), SMOKE
	)


func _build_cards() -> void:
	for child in _grid.get_children():
		_grid.remove_child(child)
		child.queue_free()
	_cards.clear()
	_card_tiers.clear()
	for index in range(_species.size()):
		var species: Dictionary = _species[index]
		var tier := int(species.get("tier", 0))
		var card := PanelContainer.new()
		card.custom_minimum_size = Vector2(340, 118)
		card.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		card.add_theme_stylebox_override("panel", _sb_card)
		card.mouse_filter = Control.MOUSE_FILTER_PASS
		_grid.add_child(card)
		var box := VBoxContainer.new()
		box.add_theme_constant_override("separation", 3)
		card.add_child(box)

		var head := HBoxContainer.new()
		head.add_theme_constant_override("separation", 8)
		box.add_child(head)
		head.add_child(_make_label(
			"%d. %s" % [index + 1, String(species.get("name", "?"))], GOLD, 17
		))
		var tier_name := String(species.get("tier_name", "?"))
		var tier_label := _make_label(
			"【%s】" % tier_name, TIER_COLORS[clampi(tier, 0, TIER_COLORS.size() - 1)], 13
		)
		tier_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		head.add_child(tier_label)
		var star := Control.new()
		star.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		head.add_child(star)
		head.add_child(_make_label(
			"体型 %d" % int(species.get("body_size", 0)), SMOKE, 12
		))

		box.add_child(_make_label(
			"栖息：%s · 主掉落：%s ×%d" % [
				String(species.get("habitat", "?")),
				String(species.get("primary_loot_name", "?")),
				int(species.get("loot_amount", 0)),
			],
			PAPER, 12
		))
		box.add_child(_make_label(
			"特性：%s" % String(species.get("signature", "")), PAPER, 12
		))
		box.add_child(_make_label(
			"进化：%s" % String(species.get("evolve_note", "")), Color(JADE.r, JADE.g, JADE.b, 0.85), 11
		))
		box.add_child(_make_label(
			"夺能：%s" % String(species.get("loot_note", "")), SMOKE, 11
		))
		_cards.append(card)
		_card_tiers.append(tier)


func _set_filter(tier: int) -> void:
	_filter_tier = tier
	for index in range(_filter_buttons.size()):
		var button := _filter_buttons[index]
		var active := (index - 1) == tier
		_apply_button_skin(button, active)
	_apply_filter()
	_count_label.text = "%d 物种（当前显示 %d）" % [_species.size(), _visible_count()]


func _apply_filter() -> void:
	for index in range(_cards.size()):
		if not is_instance_valid(_cards[index]):
			continue
		_cards[index].visible = _filter_tier < 0 or _card_tiers[index] == _filter_tier


func _visible_count() -> int:
	var count := 0
	for index in range(_cards.size()):
		if is_instance_valid(_cards[index]) and _cards[index].visible:
			count += 1
	return count


func _set_status(text: String, color: Color) -> void:
	_status_text = text
	if _status_label != null:
		_status_label.text = text
		_status_label.add_theme_color_override("font_color", color)
