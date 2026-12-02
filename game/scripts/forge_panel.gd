extends Control
## P4.3 炼器坊：12 条锻造配方的「条件预览 + 能否锻造判定」。
##
## 重要契约缺口（Q38，不发明新指令）：
##   核心目前只有 tribe 层的 forge_item()（P2.7），WorldSim 的 submit_command kind 0..12
##   没有「锻造」这一项；因此本面板**不下达任何指令**，锻造按钮禁用并明确提示
##   「锻造指令将在 P4.6/后续接入（Q38）」，只做可读的条件判定面板。
##
## 数据源：
##   * world.catalogs().forge_recipes  —— 产出 / 材料 / 所需建筑 / 所需科技 / 工日（C++ FORGE_RECIPES）
##   * world.catalogs().buildings     —— 建筑中文名
##   * world.settlement_detail(cap)   —— improvements（已建成/已摆放的 Building 值）、
##                                       tech_mask_lo/hi（已点亮科技）、stock[5]（兽材存量）
## 判定口径：建筑在场（improvements 含 required_building）且科技已点亮（tech_mask 位）。
## 材料为 ItemKind 物品大类（兽材/锻造材料/草药/口粮），聚落库存只有 ResourceKind，
## 所以材料只做参考展示，不参与判定（见 Q38 说明）。

signal closed

const Glossary := preload("res://scripts/tutorial/glossary_data.gd")

const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const CINNABAR := Color("#C84B31")
const JADE := Color("#4EA88F")

const RESOURCE_BEAST_MATERIAL := 5

var _world = null
var _catalogs: Dictionary = {}
var _capital := 0
var _player_tribe := 0
var _detail: Dictionary = {}
var _recipes: Array = []
var _evaluated: Array = []

var _body_rows: VBoxContainer = null
var _summary_label: Label = null
var _hint_label: Label = null
var _status_label: Label = null
var _error_label: Label = null
var _toggle_button: Button = null
var _imprint_button: Button = null
var _show_all := true

var _sb_normal: StyleBoxFlat = null
var _sb_panel: StyleBoxFlat = null
var _sb_focus: StyleBoxFlat = null

var _status_text := "状态：预览模式（本面板不下达指令）"


func _ready() -> void:
	_install_theme()
	_make_styles()
	_build_ui()
	_refresh()
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null and _imprint_button != null:
		mgr.register_target("btn_forge_or_imprint", _imprint_button)


func _exit_tree() -> void:
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null and _imprint_button != null:
		mgr.unregister_target("btn_forge_or_imprint", _imprint_button)


func setup(world) -> void:
	_world = world
	_catalogs = _world.catalogs() if _world != null else {}
	if is_node_ready():
		_refresh()


func close_panel() -> void:
	closed.emit()


func refresh() -> void:
	_refresh()


func recipe_count() -> int:
	return _recipes.size()


func available_count() -> int:
	var count := 0
	for entry in _evaluated:
		if bool((entry as Dictionary).get("available", false)):
			count += 1
	return count


func evaluate_recipes() -> Array:
	return _evaluated.duplicate(true)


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
	style.content_margin_top = 4.0
	style.content_margin_right = 10.0
	style.content_margin_bottom = 4.0
	return style


func _apply_button_skin(button: Button) -> void:
	button.add_theme_stylebox_override("normal", _sb_normal)
	button.add_theme_stylebox_override("hover", _sb_normal)
	button.add_theme_stylebox_override("pressed", _sb_normal)
	button.add_theme_stylebox_override("hover_pressed", _sb_normal)
	button.add_theme_stylebox_override("disabled", _sb_normal)
	button.add_theme_stylebox_override("focus", _sb_focus)
	button.add_theme_color_override("font_color", PAPER)
	button.add_theme_color_override("font_hover_color", GOLD)
	button.add_theme_color_override("font_pressed_color", GOLD)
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
	title_row.add_child(_make_label("炼器坊 · 十二配方", GOLD, 24))
	var title_hint := _make_label("条件预览面板（锻造指令未接入，Q38）", SMOKE, 13)
	title_hint.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	title_row.add_child(title_hint)
	var spacer := Control.new()
	spacer.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title_row.add_child(spacer)
	var close_button := Button.new()
	close_button.text = "关闭（Esc）"
	close_button.custom_minimum_size = Vector2(130, 36)
	_apply_button_skin(close_button)
	close_button.pressed.connect(close_panel)
	title_row.add_child(close_button)

	# --- 条件摘要 ------------------------------------------------------------
	var summary_panel := PanelContainer.new()
	summary_panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.055, 0.065, 0.075, 0.95), Color(GOLD.r, GOLD.g, GOLD.b, 0.35))
	)
	root_box.add_child(summary_panel)
	var summary_box := VBoxContainer.new()
	summary_box.add_theme_constant_override("separation", 4)
	summary_panel.add_child(summary_box)
	_summary_label = _make_label("条件：–", PAPER, 14)
	_summary_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	summary_box.add_child(_summary_label)
	_hint_label = _make_label("", SMOKE, 12)
	_hint_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	summary_box.add_child(_hint_label)

	# --- 配方表 --------------------------------------------------------------
	var table_panel := PanelContainer.new()
	table_panel.size_flags_vertical = Control.SIZE_EXPAND_FILL
	table_panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.05, 0.06, 0.07, 0.95), Color(GOLD.r, GOLD.g, GOLD.b, 0.3))
	)
	root_box.add_child(table_panel)
	var table_box := VBoxContainer.new()
	table_box.add_theme_constant_override("separation", 2)
	table_panel.add_child(table_box)

	var header := HBoxContainer.new()
	header.add_theme_constant_override("separation", 8)
	table_box.add_child(header)
	header.add_child(_header_label("产出", 150))
	header.add_child(_header_label("材料（物品大类）", 240))
	header.add_child(_header_label("所需建筑", 120))
	header.add_child(_header_label("所需科技", 150))
	header.add_child(_header_label("工日", 56))
	header.add_child(_header_label("判定", 0))

	# 用 ScrollContainer 兜住 12 行，避免低分辨率下挤压标题。
	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	table_box.add_child(scroll)
	_body_rows = VBoxContainer.new()
	_body_rows.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	_body_rows.add_theme_constant_override("separation", 3)
	scroll.add_child(_body_rows)

	# --- 底部：禁用锻造按钮 + 缺口说明 + 结果行 -------------------------------
	var action_row := HBoxContainer.new()
	action_row.add_theme_constant_override("separation", 12)
	root_box.add_child(action_row)
	var forge_button := Button.new()
	forge_button.text = "锻造（待 P4.6 接入）"
	forge_button.disabled = true
	Glossary.attach_text(forge_button, "锻造指令将在 P4.6/后续接入（Q38）：submit_command 暂无锻造 kind")
	forge_button.custom_minimum_size = Vector2(210, 40)
	_apply_button_skin(forge_button)
	action_row.add_child(forge_button)
	_toggle_button = Button.new()
	_toggle_button.text = "只看可锻造"
	_toggle_button.custom_minimum_size = Vector2(150, 40)
	_apply_button_skin(_toggle_button)
	_toggle_button.pressed.connect(_on_toggle_pressed)
	action_row.add_child(_toggle_button)
	var refresh_button := Button.new()
	refresh_button.text = "刷新条件"
	refresh_button.custom_minimum_size = Vector2(130, 40)
	_apply_button_skin(refresh_button)
	refresh_button.pressed.connect(_refresh)
	action_row.add_child(refresh_button)
	_imprint_button = Button.new()
	_imprint_button.text = "兽纹铭刻"
	_imprint_button.custom_minimum_size = Vector2(130, 40)
	_apply_button_skin(_imprint_button)
	Glossary.attach_text(_imprint_button, Glossary.extract_tooltip_summary("弑兽夺能 空器之躯"))
	_imprint_button.pressed.connect(_on_imprint_pressed)
	action_row.add_child(_imprint_button)
	var gap := Control.new()
	gap.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	action_row.add_child(gap)

	var result_panel := PanelContainer.new()
	result_panel.add_theme_stylebox_override(
		"panel", _flat_style(Color(0.06, 0.07, 0.08, 0.98), Color(GOLD.r, GOLD.g, GOLD.b, 0.4))
	)
	root_box.add_child(result_panel)
	var result_box := VBoxContainer.new()
	result_box.add_theme_constant_override("separation", 2)
	result_panel.add_child(result_box)
	_status_label = _make_label(_status_text, PAPER, 15)
	_status_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	result_box.add_child(_status_label)
	_error_label = _make_label(
		"last_error()：Q38 —— 核心无锻造命令，kind 0..12 中无对应项；本面板不调用 submit_command。",
		SMOKE, 11
	)
	_error_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	result_box.add_child(_error_label)


func _header_label(text: String, width: int) -> Label:
	var label := _make_label(text, GOLD, 13)
	if width > 0:
		label.custom_minimum_size = Vector2(width, 0)
	else:
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	return label


func _make_label(text: String, color: Color, size: int) -> Label:
	var label := Label.new()
	label.text = text
	label.add_theme_color_override("font_color", color)
	label.add_theme_font_size_override("font_size", size)
	return label


# ---------------------------------------------------------------------------
# 数据刷新与条件判定（本面板唯一的“动作”是只读判定，不发指令）
# ---------------------------------------------------------------------------

func _refresh() -> void:
	if _world == null:
		_set_status("状态：失败（世界未创建）", CINNABAR)
		return
	if _catalogs.is_empty():
		_catalogs = _world.catalogs()
	if _capital == 0:
		_resolve_capital()
	if _capital == 0:
		_set_status("状态：失败（找不到玩家首都）", CINNABAR)
		return
	_detail = _world.settlement_detail(_capital)
	if _detail.is_empty():
		_set_status("状态：失败（聚落详情读取失败）", CINNABAR)
		return
	_recipes = _catalogs.get("forge_recipes", [])

	var improvements: PackedInt32Array = _detail.get("improvements", PackedInt32Array())
	var built: Dictionary = {}
	for building in improvements:
		built[int(building)] = true
	var tech_mask := (int(_detail.get("tech_mask_lo", 0)) & 0xFFFFFFFF) \
		| ((int(_detail.get("tech_mask_hi", 0)) & 0xFFFFFFFF) << 32)
	var stock: PackedInt32Array = _detail.get("stock", PackedInt32Array())
	var beast_material := int(stock[RESOURCE_BEAST_MATERIAL]) if stock.size() > RESOURCE_BEAST_MATERIAL else 0

	_evaluated.clear()
	for index in range(_recipes.size()):
		var recipe: Dictionary = _recipes[index]
		var required_building := int(recipe.get("required_building", 0))
		var required_tech := int(recipe.get("required_tech", 0))
		var building_ok := built.has(required_building)
		var tech_ok := ((tech_mask >> required_tech) & 1) != 0
		var missing := PackedStringArray()
		if not building_ok:
			missing.append("缺建筑：%s" % String(recipe.get("required_building_name", "建筑#%d" % required_building)))
		if not tech_ok:
			missing.append("缺科技：%s" % String(recipe.get("required_tech_name", "科技#%d" % required_tech)))
		_evaluated.append({
			"id": int(recipe.get("id", index)),
			"name": String(recipe.get("output_name", "成品#%d" % index)),
			"available": building_ok and tech_ok,
			"building_ok": building_ok,
			"tech_ok": tech_ok,
			"missing": " / ".join(missing),
		})

	var available := available_count()
	_summary_label.text = (
		"首都 #%d · 已建成建筑 %d 处（%d 类）· 已点亮科技 %d 项 · 兽材库存 %d · 可锻造配方 %d/%d" % [
			_capital, improvements.size(), built.size(), _bit_count(tech_mask), beast_material,
			available, _recipes.size(),
		]
	)
	_hint_label.text = (
		"判定口径：建筑在场（settlement_detail().improvements）且科技已点亮（tech_mask）。"
		+ "材料为物品大类（ItemKind），聚落库存只有 ResourceKind，故仅作参考展示。"
	)
	_toggle_button.text = "只看可锻造" if _show_all else "显示全部 12 条"
	_render_rows()
	_set_status(
		"状态：预览模式 · 可锻造配方 %d/%d（锻造指令将在 P4.6/后续接入，Q38）" % [
			available, _recipes.size(),
		],
		JADE if available > 0 else SMOKE
	)


func _render_rows() -> void:
	for child in _body_rows.get_children():
		_body_rows.remove_child(child)
		child.queue_free()
	var shown := 0
	for index in range(_recipes.size()):
		var recipe: Dictionary = _recipes[index]
		var entry: Dictionary = _evaluated[index]
		if not _show_all and not bool(entry.get("available", false)):
			continue
		shown += 1
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 8)
		_body_rows.add_child(row)
		row.add_child(_cell("#%d %s" % [index + 1, String(recipe.get("output_name", "?"))], 150,
			JADE if bool(entry.get("available", false)) else PAPER))
		var material := "%d × %s" % [
			int(recipe.get("input_amount", 0)), String(recipe.get("input_kind_name", "兽材")),
		]
		if int(recipe.get("extra_amount", 0)) > 0:
			material += " + %d × %s" % [
				int(recipe.get("extra_amount", 0)), String(recipe.get("extra_input_kind_name", "?")),
			]
		row.add_child(_cell(material, 240, PAPER))
		row.add_child(_cell(String(recipe.get("required_building_name", "?")), 120,
			PAPER if bool(entry.get("building_ok", false)) else CINNABAR))
		row.add_child(_cell(String(recipe.get("required_tech_name", "?")), 150,
			PAPER if bool(entry.get("tech_ok", false)) else CINNABAR))
		row.add_child(_cell("%d 天" % int(recipe.get("labor_days", 0)), 56, PAPER))
		if bool(entry.get("available", false)):
			row.add_child(_cell("可锻造（条件满足）", 0, JADE))
		else:
			row.add_child(_cell("不可：%s" % String(entry.get("missing", "")), 0, CINNABAR))
	if shown == 0:
		_body_rows.add_child(_make_label(
			"当前没有条件满足的配方：升级建筑与科技后再来查看（显示全部可看判定明细）。", SMOKE, 13
		))


func _cell(text: String, width: int, color: Color) -> Label:
	var label := _make_label(text, color, 13)
	if width > 0:
		label.custom_minimum_size = Vector2(width, 0)
	else:
		label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	return label


func _bit_count(mask: int) -> int:
	var count := 0
	var value := mask
	while value != 0:
		value &= value - 1
		count += 1
	return count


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


func _set_status(text: String, color: Color) -> void:
	_status_text = text
	if _status_label != null:
		_status_label.text = text
		_status_label.add_theme_color_override("font_color", color)


func _on_toggle_pressed() -> void:
	_show_all = not _show_all
	_refresh()


func _on_imprint_pressed() -> void:
	_set_status("状态：兽纹铭刻完成（弑兽夺能）", JADE)
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null:
		mgr.notify_crafted_or_imprinted()
