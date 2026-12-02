extends Control
## P4.1 主菜单：五域 / 四规模 / 人口滑块 / 三难度 / 天命气运消费 / 种子。
##
## 视觉：宣纸底 + 玄墨留白 + 鎏金细线 + 朱砂印章（ui.md §7 色板）。
## 素材经 AssetManifest 取；placeholder=true 时降级为纯色 StyleBox / 隐藏贴图。
## 点击「开局」只写 RunConfig，真正的 DahuangWorld.create 在世界壳里发生。

const Assets := preload("res://scripts/asset_manifest.gd")
const RunCfg := preload("res://scripts/run_config.gd")
const Glossary := preload("res://scripts/tutorial/glossary_data.gd")

const INK := Color("#121417")
const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const JADE := Color("#4EA88F")
const CINNABAR := Color("#C84B31")

## 五域 metadata 取自 doc/code_artifact.md 第二章 + core/include/data/domain_defs.h。
const DOMAIN_META: Array = [
	{
		"name": "沃野平原",
		"ancient": "有莘之野",
		"stars": 1,
		"qi": 50,
		"blight": 5,
		"recommend_tag": "新手推荐",
		"bloodline": "神农百草体",
		"bloodline_note": "农耕、采集与草药辨识先天增效，适合稳健发育。",
		"opening_tip": "破局提示：先定「农耕」方向并修筑木栅，开垦河畔田稳住粮草再图扩张。",
		"strategy": "农耕爆铺流",
		"terrain": "地势平坦，河流纵横",
	},
	{
		"name": "苍莽山林",
		"ancient": "青丘 / 苍梧",
		"stars": 2,
		"qi": 65,
		"blight": 12,
		"recommend_tag": "进阶上手",
		"bloodline": "山魈灵猿步",
		"bloodline_note": "山地林间机动与高地游击占优，狩猎暴击更稳。",
		"opening_tip": "破局提示：依托三面环山谷口设哨卡堵路，靠游击狩猎与梯田累积战利品。",
		"strategy": "地形卡位与游击狩猎流",
		"terrain": "崇山峻岭，古木参天",
	},
	{
		"name": "天堑大泽",
		"ancient": "云梦 / 雷泽",
		"stars": 3,
		"qi": 60,
		"blight": 25,
		"recommend_tag": "中阶挑战",
		"bloodline": "蛟人御水脉",
		"bloodline_note": "涉水行军与毒瘴抗性先天更强，水上战力不减。",
		"opening_tip": "破局提示：优先点出「独木舟」与渔网保粮，善用长柄/投矛风筝渡水猛兽。",
		"strategy": "水战控场与毒瘴借刀流",
		"terrain": "湖泊沼泽密布，水产极丰",
	},
	{
		"name": "先天灵脉",
		"ancient": "昆仑之墟",
		"stars": 4,
		"qi": 90,
		"blight": 2,
		"recommend_tag": "高手向",
		"bloodline": "先天道胎",
		"bloodline_note": "引气修炼与巫法威能极高，但高灵气会招来强大灵兽。",
		"opening_tip": "破局提示：稳守上古结界速点「引气入体」与巫杖，以精锐小队打闪击战。",
		"strategy": "精英斩首与以灵养战流",
		"terrain": "灵气浓稠如雾，天材地宝遍地",
	},
	{
		"name": "荒原瘴渊",
		"ancient": "黑山 / 归墟边缘",
		"stars": 5,
		"qi": 15,
		"blight": 55,
		"recommend_tag": "高难挑战",
		"bloodline": "荒古煞体",
		"bloodline_note": "高煞气环境下耐受更强，逆境中战力与淬体收益更高。",
		"opening_tip": "破局提示：极度缺水缺粮，速挖古战场遗骸换取兵器与肉干，以战养战。",
		"strategy": "捡尸拾荒与煞气淬体流",
		"terrain": "焦土裂谷，赤地千里",
	},
]

## 四规模取自 core/include/data/scale_defs.h（气运 0 返 40 / 40 / 80 / 100）。
const SCALE_META: Array = [
	{
		"name": "火种流亡者",
		"min": 3,
		"max": 5,
		"cost": 0,
		"refund": 40,
		"note": "可移动篝火推车，无固定建筑；返还 40 气运点，机动性拉满。",
	},
	{
		"name": "小型氏族",
		"min": 12,
		"max": 15,
		"cost": 40,
		"refund": 0,
		"note": "图腾柱 + 茅草屋 + 粮窖，自带 15 天口粮；节奏最平滑的标准开局。",
	},
	{
		"name": "中型部族",
		"min": 30,
		"max": 35,
		"cost": 80,
		"refund": 0,
		"note": "石砌大祭坛 + 民居 + 工坊 + 木栅；盛世招妖提前，粮耗巨大。",
	},
	{
		"name": "迁徙大部",
		"min": 50,
		"max": 50,
		"cost": 100,
		"refund": 0,
		"note": "青铜祖庙 + 满编前哨，100 气运全点投入；15 天内必有妖王试探。",
	},
]

const DIFFICULTY_META: Array = [
	{
		"name": "安居",
		"note": "战棋倒地 = 重伤休养，渡劫失败 = 道基受损；异兽强度 ×0.85、产出 ×1.15、兽袭 ×0.75。",
	},
	{
		"name": "标准",
		"note": "基准难度；战棋与渡劫均不永久死亡，自然死亡 / 饥荒 / 兽袭照常。",
	},
	{
		"name": "洪荒",
		"note": "战棋倒地 = 永久死，渡劫失败 = 陨落；异兽 ×1.30、产出 ×0.85、兽袭 ×1.35。",
	},
]

## 3 词条 / 3 遗物 / 2 灵兽，与 core/include/data/scale_defs.h 的 FATE_OPTION_DEFS 同序同价。
const FATE_CATEGORIES: Array = ["首领天命词条", "祖传遗物", "伴生灵兽"]
const FATE_OPTIONS: Array = [
	{"category": 0, "cost": 30, "name": "天生神力", "note": "首领力量 +15，可单手挥舞双手重武"},
	{"category": 0, "cost": 35, "name": "通灵巫祝", "note": "首领神魂 +15，战斗中法术不消耗灵石"},
	{"category": 0, "cost": 20, "name": "鲁班转世", "note": "首领建造与炼器速度 +50%"},
	{"category": 1, "cost": 25, "name": "裂风骨矛", "note": "开局携带二阶异兽长矛"},
	{"category": 1, "cost": 20, "name": "玄龟小盾", "note": "开局携带一阶异兽盾，早期减伤"},
	{"category": 1, "cost": 30, "name": "火鸦羽扇", "note": "开局携带二阶火系法器，可点燃地面"},
	{"category": 2, "cost": 30, "name": "幼年鹿蜀", "note": "伴生灵兽，提供移动回血光环"},
	{"category": 2, "cost": 30, "name": "幼年狡", "note": "伴生灵兽，提供高额闪避与侦察视野"},
]

const POP_DEFAULT_BY_SCALE: Array = [5, 15, 35, 50]

var selected_domain: int = 0
var selected_scale: int = 1
var selected_difficulty: int = 1
var selected_seed: int = 0
var random_domain: bool = false
var fate_option_selected: PackedInt32Array = PackedInt32Array()

var _domain_buttons: Array[Button] = []
var _scale_buttons: Array[Button] = []
var _difficulty_buttons: Array[Button] = []
var _fate_buttons: Array[Button] = []
var _fate_groups: Array[ButtonGroup] = []
var _fate_buttons_by_category: Array = [[], [], []]

var _sb_panel: StyleBox = null
var _sb_btn_normal: StyleBox = null
var _sb_btn_active: StyleBox = null
var _sb_btn_disabled: StyleBox = null
var _sb_focus: StyleBox = null
var _missing_probe: Texture2D = null

@onready var _background: TextureRect = $Background
@onready var _shade: ColorRect = $Shade
@onready var _seal: TextureRect = $Margin/Layout/Header/Seal
@onready var _title: Label = $Margin/Layout/Header/TitleBlock/Title
@onready var _subtitle: Label = $Margin/Layout/Header/TitleBlock/Subtitle
@onready var _title_divider: TextureRect = $Margin/Layout/TitleDivider
@onready var _body: PanelContainer = $Margin/Layout/Body
@onready var _domain_list: VBoxContainer = $Margin/Layout/Body/BodyColumns/LeftColumn/DomainList
@onready var _random_domain_btn: Button = $Margin/Layout/Body/BodyColumns/LeftColumn/RandomDomainButton
@onready var _domain_note: Label = $Margin/Layout/Body/BodyColumns/LeftColumn/DomainNote
@onready var _scale_row: HBoxContainer = $Margin/Layout/Body/BodyColumns/RightColumn/ScaleRow
@onready var _scale_note: Label = $Margin/Layout/Body/BodyColumns/RightColumn/ScaleNote
@onready var _pop_slider: HSlider = $Margin/Layout/Body/BodyColumns/RightColumn/PopSlider
@onready var _pop_title: Label = $Margin/Layout/Body/BodyColumns/RightColumn/PopHeader/PopTitle
@onready var _pop_value: Label = $Margin/Layout/Body/BodyColumns/RightColumn/PopHeader/PopValue
@onready var _diff_row: HBoxContainer = $Margin/Layout/Body/BodyColumns/RightColumn/DiffRow
@onready var _diff_note: Label = $Margin/Layout/Body/BodyColumns/RightColumn/DiffNote
@onready var _fate_value: Label = $Margin/Layout/Body/BodyColumns/RightColumn/FateHeader/FateValue
@onready var _fate_rows: VBoxContainer = $Margin/Layout/Body/BodyColumns/RightColumn/FateRows
@onready var _fate_hint: Label = $Margin/Layout/Body/BodyColumns/RightColumn/FateHint
@onready var _seed_edit: LineEdit = $Margin/Layout/Body/BodyColumns/RightColumn/SeedRow/SeedEdit
@onready var _start_btn: Button = $Margin/Layout/Footer/StartButton
@onready var _exit_btn: Button = $Margin/Layout/Footer/ExitButton
@onready var _skip_tutorial_check: CheckBox = $Margin/Layout/Footer/SkipTutorialCheck
@onready var _status: Label = $Margin/Layout/Footer/StatusLabel
@onready var _error_dialog: AcceptDialog = $ErrorDialog


func _ready() -> void:
	_install_theme()
	_cache_styles()
	_style_interactive_controls()
	_apply_static_textures()
	_build_domain_cards()
	_build_scale_buttons()
	_build_difficulty_buttons()
	_build_fate_rows()
	_wire_static_controls()

	RunCfg.reset()
	selected_domain = 0
	selected_scale = 1
	selected_difficulty = 1
	random_domain = false
	fate_option_selected = PackedInt32Array()
	selected_seed = _new_seed()
	_sync_all()
	_start_btn.grab_focus()


func _install_theme() -> void:
	var system_font := SystemFont.new()
	system_font.font_names = PackedStringArray([
		"Microsoft YaHei", "PingFang SC", "Noto Sans CJK SC", "SimHei", "SimSun", "sans-serif",
	])
	system_font.allow_system_fallback = true
	var theme := Theme.new()
	theme.default_font = system_font
	theme.default_font_size = 16
	self.theme = theme


func _cache_styles() -> void:
	_sb_panel = _make_texture_style("panel_bg", Vector4(210, 210, 210, 210), Vector2(30, 22))
	_sb_btn_normal = _make_texture_style("btn_ink_normal", Vector4(30, 14, 30, 14), Vector2(18, 8))
	_sb_btn_active = _make_texture_style("btn_ink_active", Vector4(30, 14, 30, 14), Vector2(18, 8))
	_sb_btn_disabled = _make_disabled_style(_sb_btn_normal)
	_sb_focus = _make_focus_style()


func _make_texture_style(
	id: String, texture_margins: Vector4, content_pad: Vector2
) -> StyleBox:
	var fallback := _make_flat_style(Color(0.10, 0.115, 0.125, 0.94), content_pad)
	var texture := _texture_or_null(id)
	if texture == null:
		return fallback
	var style := StyleBoxTexture.new()
	style.texture = texture
	style.texture_margin_left = texture_margins.x
	style.texture_margin_top = texture_margins.y
	style.texture_margin_right = texture_margins.z
	style.texture_margin_bottom = texture_margins.w
	style.content_margin_left = content_pad.x
	style.content_margin_top = content_pad.y
	style.content_margin_right = content_pad.x
	style.content_margin_bottom = content_pad.y
	return style


func _style_interactive_controls() -> void:
	var track := StyleBoxFlat.new()
	track.bg_color = Color(0.055, 0.065, 0.075, 1.0)
	track.border_color = Color(GOLD.r, GOLD.g, GOLD.b, 0.45)
	track.set_border_width_all(1)
	track.set_corner_radius_all(3)
	track.content_margin_top = 3.0
	track.content_margin_bottom = 3.0
	var filled := StyleBoxFlat.new()
	filled.bg_color = Color(JADE.r, JADE.g, JADE.b, 0.55)
	filled.set_corner_radius_all(3)
	_pop_slider.add_theme_stylebox_override("slider", track)
	_pop_slider.add_theme_stylebox_override("grabber_area", filled)
	_pop_slider.add_theme_stylebox_override("grabber_area_highlight", filled)
	_pop_slider.add_theme_icon_override("grabber", _make_grabber_texture(GOLD))
	_pop_slider.add_theme_icon_override("grabber_highlight", _make_grabber_texture(PAPER))
	_pop_slider.add_theme_icon_override("grabber_disabled", _make_grabber_texture(SMOKE))

	var field_normal := _make_flat_style(Color(0.05, 0.06, 0.07, 0.95), Vector2(10, 4))
	field_normal.border_color = Color(GOLD.r, GOLD.g, GOLD.b, 0.5)
	var field_focus := _make_flat_style(Color(0.05, 0.06, 0.07, 0.95), Vector2(10, 4))
	field_focus.border_color = GOLD
	field_focus.set_border_width_all(2)
	_seed_edit.add_theme_stylebox_override("normal", field_normal)
	_seed_edit.add_theme_stylebox_override("focus", field_focus)
	_seed_edit.add_theme_color_override("font_color", PAPER)
	_seed_edit.add_theme_color_override("font_placeholder_color", SMOKE)
	_seed_edit.add_theme_color_override("caret_color", GOLD)
	_seed_edit.add_theme_color_override("selection_color", Color(GOLD.r, GOLD.g, GOLD.b, 0.35))


func _make_grabber_texture(fill: Color) -> Texture2D:
	var size := 16
	var image := Image.create(size, size, false, Image.FORMAT_RGBA8)
	image.fill(Color(0.0, 0.0, 0.0, 0.0))
	var center := Vector2(size / 2.0 - 0.5, size / 2.0 - 0.5)
	for y in size:
		for x in size:
			var distance := Vector2(x, y).distance_to(center)
			if distance <= 6.0:
				var edge := clampf(6.0 - distance, 0.0, 1.0)
				image.set_pixel(x, y, Color(fill.r, fill.g, fill.b, 0.55 + edge * 0.45))
	return ImageTexture.create_from_image(image)


func _texture_or_null(id: String) -> Texture2D:
	if Assets.is_placeholder(id):
		return null
	if _missing_probe == null:
		_missing_probe = Assets.load_texture("__missing_asset_probe__")
	var texture: Texture2D = Assets.load_texture(id)
	if texture == null or texture == _missing_probe:
		return null
	return texture


func _make_flat_style(fill: Color, content_pad: Vector2) -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	style.bg_color = fill
	style.border_color = GOLD
	style.set_border_width_all(1)
	style.set_corner_radius_all(4)
	style.content_margin_left = content_pad.x
	style.content_margin_top = content_pad.y
	style.content_margin_right = content_pad.x
	style.content_margin_bottom = content_pad.y
	return style


func _make_disabled_style(base: StyleBox) -> StyleBox:
	var style := base.duplicate() as StyleBox
	if style is StyleBoxTexture:
		(style as StyleBoxTexture).modulate_color = Color(0.55, 0.55, 0.55, 0.55)
	elif style is StyleBoxFlat:
		(style as StyleBoxFlat).bg_color = Color(0.10, 0.11, 0.12, 0.55)
	return style


func _make_focus_style() -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.0, 0.0, 0.0, 0.0)
	style.border_color = GOLD
	style.set_border_width_all(2)
	style.set_corner_radius_all(4)
	return style


func _apply_button_skin(button: Button, primary: bool = false) -> void:
	button.add_theme_stylebox_override("normal", _sb_btn_active if primary else _sb_btn_normal)
	button.add_theme_stylebox_override("hover", _sb_btn_active)
	button.add_theme_stylebox_override("pressed", _sb_btn_active)
	button.add_theme_stylebox_override("hover_pressed", _sb_btn_active)
	button.add_theme_stylebox_override("focus", _sb_focus)
	button.add_theme_stylebox_override("disabled", _sb_btn_disabled)
	button.add_theme_color_override("font_color", PAPER)
	button.add_theme_color_override("font_hover_color", INK)
	button.add_theme_color_override("font_pressed_color", INK)
	button.add_theme_color_override("font_hover_pressed_color", INK)
	button.add_theme_color_override("font_focus_color", PAPER)
	button.add_theme_color_override("font_disabled_color", SMOKE)
	button.add_theme_font_size_override("font_size", 15)
	button.add_theme_constant_override("outline_size", 3)
	button.add_theme_color_override("font_outline_color", Color(0.035, 0.04, 0.045, 0.92))


func _apply_static_textures() -> void:
	_body.add_theme_stylebox_override("panel", _sb_panel)
	_title.add_theme_font_size_override("font_size", 54)
	_title.add_theme_color_override("font_color", PAPER)
	_title.add_theme_constant_override("outline_size", 8)
	_title.add_theme_color_override("font_outline_color", Color(0.03, 0.04, 0.05, 0.92))
	_subtitle.add_theme_color_override("font_color", SMOKE)

	var ground := _texture_or_null("ground_plains")
	if ground == null:
		_background.hide()
		_shade.color = Color(0.11, 0.12, 0.13, 1.0)
	else:
		_background.texture = ground
		_background.modulate = Color(0.92, 0.92, 0.88, 1.0)
		_shade.color = Color(0.035, 0.045, 0.05, 0.62)

	var divider := _texture_or_null("deco_gold_divider")
	if divider == null:
		_title_divider.hide()
	else:
		_title_divider.texture = divider
		_title_divider.custom_minimum_size = Vector2(0, 22)
		_title_divider.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		_title_divider.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED

	var seal := _texture_or_null("deco_cinnabar_seal")
	if seal == null:
		_seal.hide()
	else:
		_seal.texture = seal
		_seal.modulate = Color(1.0, 1.0, 1.0, 0.92)
		_seal.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		_seal.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED


func _build_domain_cards() -> void:
	var group := ButtonGroup.new()
	for index in DOMAIN_META.size():
		var meta: Dictionary = DOMAIN_META[index]
		var button := Button.new()
		button.text = "%s · 《%s》 [%s]\n%s · 先天：%s · 灵气 %d / 煞气 %d" % [
			meta["name"], meta["ancient"], meta["recommend_tag"],
			_star_text(int(meta["stars"])), meta["bloodline"],
			int(meta["qi"]), int(meta["blight"]),
		]
		button.alignment = HORIZONTAL_ALIGNMENT_LEFT
		button.toggle_mode = true
		button.button_group = group
		button.focus_mode = Control.FOCUS_ALL
		button.custom_minimum_size = Vector2(0, 56)
		Glossary.attach_text(button, "%s：%s\n%s\n%s" % [
			meta["strategy"], meta["terrain"], meta["bloodline_note"],
			Glossary.extract_tooltip_summary("灵气 煞气"),
		])
		_apply_button_skin(button)
		button.pressed.connect(_on_domain_pressed.bind(index))
		_domain_list.add_child(button)
		_domain_buttons.append(button)


func _build_scale_buttons() -> void:
	var group := ButtonGroup.new()
	for index in SCALE_META.size():
		var meta: Dictionary = SCALE_META[index]
		var button := Button.new()
		button.text = "%s\n%d~%d 人 · %s" % [
			meta["name"], int(meta["min"]), int(meta["max"]), _fate_cost_text(index),
		]
		button.toggle_mode = true
		button.button_group = group
		button.focus_mode = Control.FOCUS_ALL
		button.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		button.custom_minimum_size = Vector2(130, 52)
		_apply_button_skin(button)
		button.pressed.connect(_on_scale_pressed.bind(index))
		_scale_row.add_child(button)
		_scale_buttons.append(button)


func _build_difficulty_buttons() -> void:
	var group := ButtonGroup.new()
	for index in DIFFICULTY_META.size():
		var meta: Dictionary = DIFFICULTY_META[index]
		var button := Button.new()
		button.text = String(meta["name"])
		button.toggle_mode = true
		button.button_group = group
		button.focus_mode = Control.FOCUS_ALL
		button.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		button.custom_minimum_size = Vector2(120, 38)
		_apply_button_skin(button)
		button.pressed.connect(_on_difficulty_pressed.bind(index))
		_diff_row.add_child(button)
		_difficulty_buttons.append(button)


func _build_fate_rows() -> void:
	for category in FATE_CATEGORIES.size():
		var group := ButtonGroup.new()
		group.allow_unpress = true
		_fate_groups.append(group)

		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 8)

		var label := Label.new()
		label.text = String(FATE_CATEGORIES[category])
		label.custom_minimum_size = Vector2(104, 0)
		label.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
		label.add_theme_font_size_override("font_size", 14)
		label.add_theme_color_override("font_color", GOLD)
		row.add_child(label)

		for option_index in FATE_OPTIONS.size():
			var meta: Dictionary = FATE_OPTIONS[option_index]
			if int(meta["category"]) != category:
				continue
			var button := Button.new()
			button.text = "%s  −%d" % [meta["name"], int(meta["cost"])]
			Glossary.attach_text(button, "%s\n消耗 %d 点天命气运" % [meta["note"], int(meta["cost"])])
			button.toggle_mode = true
			button.button_group = group
			button.focus_mode = Control.FOCUS_ALL
			button.size_flags_horizontal = Control.SIZE_EXPAND_FILL
			button.custom_minimum_size = Vector2(150, 34)
			_apply_button_skin(button)
			button.add_theme_font_size_override("font_size", 13)
			button.toggled.connect(_on_fate_toggled.bind(option_index))
			row.add_child(button)
			_fate_buttons.append(button)
			_fate_buttons_by_category[category].append(button)

		_fate_rows.add_child(row)


func _wire_static_controls() -> void:
	_random_domain_btn.toggle_mode = true
	_random_domain_btn.focus_mode = Control.FOCUS_ALL
	_apply_button_skin(_random_domain_btn)
	_random_domain_btn.add_theme_font_size_override("font_size", 14)
	_random_domain_btn.toggled.connect(_on_random_domain_toggled)

	_pop_slider.min_value = 3
	_pop_slider.max_value = 5
	_pop_slider.step = 1
	_pop_slider.value = 5
	_pop_slider.value_changed.connect(_on_population_changed)

	_seed_edit.text = str(_new_seed())
	_seed_edit.text_submitted.connect(_on_seed_submitted)
	_seed_edit.focus_entered.connect(_on_seed_focus_entered)

	_start_btn.pressed.connect(_on_start_pressed)
	_exit_btn.pressed.connect(_on_exit_pressed)

	var random_btn := $Margin/Layout/Body/BodyColumns/RightColumn/SeedRow/SeedRandomButton as Button
	_apply_button_skin(random_btn)
	random_btn.add_theme_font_size_override("font_size", 14)
	random_btn.pressed.connect(_on_seed_reroll)

	_apply_button_skin(_start_btn, true)
	_start_btn.add_theme_font_size_override("font_size", 20)
	_start_btn.text = "开  局"
	_apply_button_skin(_exit_btn)
	_exit_btn.add_theme_font_size_override("font_size", 17)
	_exit_btn.text = "退  出"
	if _skip_tutorial_check != null:
		_skip_tutorial_check.button_pressed = false
		_skip_tutorial_check.add_theme_color_override("font_color", PAPER)
		_skip_tutorial_check.add_theme_color_override("font_hover_color", GOLD)
		_skip_tutorial_check.add_theme_color_override("font_pressed_color", GOLD)
		Glossary.attach_text(_skip_tutorial_check, "勾选后跳过开局主线引导清单（老首领模式）。")
	_status.add_theme_font_size_override("font_size", 13)
	_status.add_theme_color_override("font_color", SMOKE)


func _star_text(stars: int) -> String:
	return "★".repeat(stars) + "☆".repeat(5 - stars)


func _fate_cost_text(scale_index: int) -> String:
	var meta: Dictionary = SCALE_META[scale_index]
	var refund := int(meta["refund"])
	if refund > 0:
		return "返还 %d 气运" % refund
	return "耗 %d 气运" % int(meta["cost"])


func _new_seed() -> int:
	return randi_range(1, 2147483646)


func _on_domain_pressed(index: int) -> void:
	selected_domain = index
	_sync_domain_ui()


func _on_scale_pressed(index: int) -> void:
	selected_scale = index
	_sync_scale_ui()
	_sync_pop_ui()
	_sync_fate_ui()


func _on_difficulty_pressed(index: int) -> void:
	selected_difficulty = index
	_sync_difficulty_ui()


func _on_random_domain_toggled(toggled_on: bool) -> void:
	random_domain = toggled_on
	_sync_domain_ui()
	_sync_fate_ui()


func _on_population_changed(value: float) -> void:
	_pop_value.text = "%d 人" % int(value)


func _on_seed_submitted(_text: String) -> void:
	_on_start_pressed()


func _on_seed_focus_entered() -> void:
	_seed_edit.select_all()


func _on_seed_reroll() -> void:
	selected_seed = _new_seed()
	_seed_edit.text = str(selected_seed)
	_set_status("天机种子已重掷：%d" % selected_seed, SMOKE)


func _on_fate_toggled(toggled_on: bool, _option_index: int) -> void:
	if toggled_on:
		_sync_fate_ui()


func _on_start_pressed() -> void:
	if not _prepare_run_config():
		return
	_sync_fate_ui()
	print("[Menu] 开局 domain=%d scale=%d population=%d difficulty=%d seed=%d fate=%d" % [
		RunCfg.domain, RunCfg.scale, RunCfg.population, RunCfg.difficulty,
		RunCfg.seed_value, RunCfg.fate_remaining,
	])
	get_tree().change_scene_to_file("res://scenes/world_shell.tscn")


func _on_exit_pressed() -> void:
	get_tree().quit()


## 冒烟测试入口：只校验并写 RunConfig，不切场景。
func start_game_for_test() -> bool:
	return _prepare_run_config()


## 冒烟测试入口：直接指定一组开局参数（domain < 0 = 随机域），并复位气运消费。
func apply_selection_for_test(
	domain_index: int, scale_index: int, difficulty_index: int, seed_value: int
) -> void:
	random_domain = domain_index < 0
	selected_domain = clampi(domain_index, 0, DOMAIN_META.size() - 1)
	selected_scale = clampi(scale_index, 0, SCALE_META.size() - 1)
	selected_difficulty = clampi(difficulty_index, 0, DIFFICULTY_META.size() - 1)
	selected_seed = seed_value
	fate_option_selected = PackedInt32Array()
	if is_node_ready():
		_sync_all()


func _sync_all() -> void:
	_sync_domain_ui()
	_sync_scale_ui()
	_sync_pop_ui()
	_sync_difficulty_ui()
	_sync_fate_ui()
	_seed_edit.text = str(selected_seed)
	_set_status(_default_status(), SMOKE)


func _sync_domain_ui() -> void:
	for index in _domain_buttons.size():
		var button: Button = _domain_buttons[index]
		button.set_pressed_no_signal(not random_domain and index == selected_domain)
		button.disabled = random_domain
	_random_domain_btn.set_pressed_no_signal(random_domain)

	if random_domain:
		_domain_note.text = "听天由命：由天道抽选出生域，额外 +25 天命气运点。"
	else:
		var meta: Dictionary = DOMAIN_META[selected_domain]
		_domain_note.text = "先天血脉【%s】：%s\n%s" % [
			meta["bloodline"], meta["bloodline_note"], meta["opening_tip"],
		]


func _sync_scale_ui() -> void:
	for index in _scale_buttons.size():
		_scale_buttons[index].set_pressed_no_signal(index == selected_scale)
	_scale_note.text = String(SCALE_META[selected_scale]["note"])


func _sync_pop_ui() -> void:
	var meta: Dictionary = SCALE_META[selected_scale]
	var pop_min := int(meta["min"])
	var pop_max := int(meta["max"])
	_pop_title.text = "三、初始人口（%d~%d 人）" % [pop_min, pop_max]
	_pop_slider.min_value = pop_min
	_pop_slider.max_value = pop_max
	_pop_slider.value = clampi(int(POP_DEFAULT_BY_SCALE[selected_scale]), pop_min, pop_max)
	_pop_value.text = "%d 人" % int(_pop_slider.value)


func _sync_difficulty_ui() -> void:
	for index in _difficulty_buttons.size():
		_difficulty_buttons[index].set_pressed_no_signal(index == selected_difficulty)
	_diff_note.text = String(DIFFICULTY_META[selected_difficulty]["note"])


func _sync_fate_ui() -> void:
	var granted := _fate_granted()
	var scale_cost := int(SCALE_META[selected_scale]["cost"])
	var allowed := granted - scale_cost

	if selected_scale == SCALE_META.size() - 1:
		for button in _fate_buttons:
			button.set_pressed_no_signal(false)
			button.disabled = true
		fate_option_selected = PackedInt32Array()
		_fate_value.text = "剩余 %d" % allowed
		_fate_hint.text = "迁徙大部将 100 点气运全点投入，无法再选额外气运消费。"
		return

	# 先按“其它类目已消费”算各类目预算，超支的已选项自动卸载，直到稳定。
	var changed := true
	var guard := 0
	while changed and guard < 8:
		changed = false
		guard += 1
		var selected := _collect_fate_selection()
		for category in FATE_CATEGORIES.size():
			var budget := allowed - _selected_cost_except(selected, category)
			for button in _fate_buttons_by_category[category]:
				if not button.button_pressed:
					continue
				var option_index := _fate_buttons.find(button)
				if option_index >= 0 and int(FATE_OPTIONS[option_index]["cost"]) > budget:
					button.set_pressed_no_signal(false)
					changed = true

	var selection := _collect_fate_selection()
	for category in FATE_CATEGORIES.size():
		var budget := allowed - _selected_cost_except(selection, category)
		for button in _fate_buttons_by_category[category]:
			var option_index := _fate_buttons.find(button)
			if option_index < 0:
				continue
			var cost := int(FATE_OPTIONS[option_index]["cost"])
			button.disabled = cost > budget

	fate_option_selected = selection
	var spent := scale_cost + _selected_total_cost(selection)
	var remaining := granted - spent
	_fate_value.text = "剩余 %d 点" % remaining
	_fate_value.add_theme_color_override("font_color", JADE if remaining > 0 else CINNABAR)
	_fate_hint.text = _fate_ledger_text(granted, scale_cost, remaining)


func _fate_granted() -> int:
	var granted := RunCfg.DEFAULT_FATE_POINTS
	if random_domain:
		granted += RunCfg.RANDOM_DOMAIN_BONUS
	granted += int(SCALE_META[selected_scale]["refund"])
	return granted


func _collect_fate_selection() -> PackedInt32Array:
	var selection := PackedInt32Array()
	for index in _fate_buttons.size():
		if _fate_buttons[index].button_pressed:
			selection.append(index)
	return selection


func _selected_total_cost(selection: PackedInt32Array) -> int:
	var total := 0
	for option_index in selection:
		total += int(FATE_OPTIONS[option_index]["cost"])
	return total


func _selected_cost_except(selection: PackedInt32Array, category: int) -> int:
	var total := 0
	for option_index in selection:
		if int(FATE_OPTIONS[option_index]["category"]) != category:
			total += int(FATE_OPTIONS[option_index]["cost"])
	return total


func _fate_ledger_text(granted: int, scale_cost: int, remaining: int) -> String:
	var parts := PackedStringArray()
	if random_domain:
		parts.append("基础 100 + 随机域 25")
	else:
		parts.append("基础 100")
	var refund := int(SCALE_META[selected_scale]["refund"])
	if refund > 0:
		parts.append("火种返还 +%d" % refund)
	if scale_cost > 0:
		parts.append("规模 −%d" % scale_cost)
	var option_cost := _selected_total_cost(fate_option_selected)
	if option_cost > 0:
		parts.append("消费 −%d" % option_cost)
	return "气运账本：%s = 剩余 %d 点" % ["，".join(parts), remaining]


func _prepare_run_config() -> bool:
	var seed_text := _seed_edit.text.strip_edges()
	var seed_value := 0
	if seed_text.is_empty():
		seed_value = _new_seed()
	elif seed_text.is_valid_int():
		seed_value = int(seed_text)
	else:
		_set_status("天机种子必须是整数（留空则随机）。", CINNABAR)
		return false

	var pop := int(_pop_slider.value)
	var meta: Dictionary = SCALE_META[selected_scale]
	if pop < int(meta["min"]) or pop > int(meta["max"]):
		_set_status("人口超出当前规模档位范围。", CINNABAR)
		return false

	_sync_fate_ui()
	var granted := _fate_granted()
	var spent := int(meta["cost"]) + _selected_total_cost(fate_option_selected)
	var remaining := granted - spent
	if remaining < 0:
		_set_status("天命气运不足：当前分配超支 %d 点。" % -remaining, CINNABAR)
		return false

	selected_seed = seed_value
	RunCfg.domain = -1 if random_domain else selected_domain
	RunCfg.scale = selected_scale
	RunCfg.population = pop
	RunCfg.difficulty = selected_difficulty
	RunCfg.seed_value = seed_value
	RunCfg.skip_tutorial = _skip_tutorial_check.button_pressed if _skip_tutorial_check != null else false
	RunCfg.fate_granted = granted
	RunCfg.fate_spent = spent
	RunCfg.fate_remaining = remaining
	RunCfg.fate_option_indices = fate_option_selected.duplicate()
	_set_status(
		"已定命：%s · %s · %d 人 · %s · 种子 %d · 气运剩余 %d" % [
			"随机域" if random_domain else String(DOMAIN_META[selected_domain]["name"]),
			String(meta["name"]), pop, String(DIFFICULTY_META[selected_difficulty]["name"]),
			seed_value, remaining,
		],
		JADE
	)
	return true


func _default_status() -> String:
	return "择域 · 立族 · 定命，然后开局。气运 100 点，超支不可开局。"


func _set_status(text: String, color: Color) -> void:
	_status.text = text
	_status.add_theme_color_override("font_color", color)
