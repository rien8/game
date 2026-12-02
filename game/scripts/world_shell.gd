extends Control
## P4.1 世界壳：读取 RunConfig 建 DahuangWorld，只做统计/推演/事件回显的最小 HUD。
## P4.2 会把中部替换成 MultiMesh 大地图渲染；这里保留顶部条 / 事件 / 底部推演按钮。

const Assets := preload("res://scripts/asset_manifest.gd")
const InkTheme := preload("res://scripts/ui_theme.gd")
const UiLayers := preload("res://scripts/ui_layers.gd")
const RunCfg := preload("res://scripts/run_config.gd")
const Glossary := preload("res://scripts/tutorial/glossary_data.gd")
const WORLD_MAP_SCENE := preload("res://scenes/world_map.tscn")
## P4.5 演武场（战棋覆盖层）：用当前世界 seed/domain 开一场沙盒围猎，返回时世界不动（Q35）。
const TACTICS_SCENE := preload("res://scenes/tactics.tscn")
const TUTORIAL_HIGHLIGHT_SCENE := preload("res://scenes/ui/tutorial/tutorial_highlight.tscn")
const TUTORIAL_CHECKLIST_SCENE := preload("res://scenes/ui/tutorial/tutorial_checklist.tscn")
const TUTORIAL_TIP_MODAL_SCENE := preload("res://scenes/ui/tutorial/tutorial_tip_modal.tscn")

## P4.3 五个首领面板：政令坞 / 科技树 / 炼器坊 / 异兽志 / 先遣队。
const PANEL_SCENES := {
	"command": preload("res://scenes/command_dock.tscn"),
	"tech": preload("res://scenes/tech_panel.tscn"),
	"forge": preload("res://scenes/forge_panel.tscn"),
	"bestiary": preload("res://scenes/bestiary_panel.tscn"),
	"vanguard": preload("res://scenes/vanguard_panel.tscn"),
}
const PANEL_LABELS := {
	"command": "政令坞",
	"tech": "科技树",
	"forge": "炼器坊",
	"bestiary": "异兽志",
	"vanguard": "先遣队",
}

const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const CINNABAR := Color("#C84B31")
const JADE := Color("#4EA88F")

const DOMAIN_NAMES: Array = ["沃野平原", "苍莽山林", "天堑大泽", "先天灵脉", "荒原瘴渊"]
const DOMAIN_ANCIENT: Array = ["有莘之野", "青丘 / 苍梧", "云梦 / 雷泽", "昆仑之墟", "黑山 / 归墟边缘"]
const SCALE_NAMES: Array = ["火种流亡者", "小型氏族", "中型部族", "迁徙大部"]
const DIFFICULTY_NAMES: Array = ["安居", "标准", "洪荒"]

## core/include/sim/events.h → 中文播报名（未知 kind 显示数值编号）。
const EVENT_NAMES := {
	1: "聚灵预警",
	2: "聚灵爆发",
	3: "聚灵消散",
	4: "天罚降临",
	5: "天雷落下",
	6: "天罚结算",
	10: "兽袭",
	11: "异兽伏诛",
	12: "围猎结算",
	13: "战斗结算",
	20: "聚落初立",
	21: "领土扩张",
	22: "建筑落成",
	23: "地块改良",
	24: "科技习得",
	25: "灵感乍现",
	26: "发现灵脉",
	30: "新生",
	31: "死亡",
	32: "饥荒",
	33: "受伤",
	34: "特质变异",
	40: "先遣队组建",
	41: "先遣队抵达",
	42: "先遣队定居",
	43: "先遣队覆没",
	44: "指令被拒",
	45: "指令受理",
}

const AUTO_STEP_INTERVAL := 0.5
const MAX_LOG_LINES := 4          # 天机纪事可见区：最近 4 条
const MAX_LOG_HISTORY := 30       # 滚动历史：最多保留 30 条
const SOLAR_TERMS := [
	"立春", "雨水", "惊蛰", "春分", "清明", "谷雨",
	"立夏", "小满", "芒种", "夏至", "小暑", "大暑",
	"立秋", "处暑", "白露", "秋分", "寒露", "霜降",
	"立冬", "小雪", "大雪", "冬至", "小寒", "大寒",
]

var _world = null
var _map_view = null
var _paused := false
var _playing := false
var _sim_speed := 1
var _auto_accum := 0.0
var _overlay_mode := 0
var _events_collapsed := false
var _map_press_pos := Vector2.ZERO
var _map_pressing_left := false
var _tutorial_highlight: Control = null
var _tutorial_checklist: Control = null
var _tutorial_modal: Control = null
## 天机纪事历史（[{ "kind": int, "text": String }]，旧 → 新；渲染时倒序取最近 4 条）。
var _chronicle: Array = []
var _run_summary := ""

## 打开中的首领面板（null = 无面板；有面板时自动推演暂停）。
var _panel: Control = null
var _panel_id := ""
## 打开中的演武场战棋覆盖层（null = 未打开；打开时自动推演暂停、世界冻结但保留）。
var _tactics: Control = null

@onready var _background: ColorRect = $Background
@onready var _hud_overlay: Control = $HudOverlay
@onready var _topbar: PanelContainer = $HudOverlay/TopBar
@onready var _date_label: Label = $HudOverlay/TopBar/TopHBox/DateLabel
@onready var _pop_label: Label = $HudOverlay/TopBar/TopHBox/PopLabel
@onready var _res_label: Label = $HudOverlay/TopBar/TopHBox/ResourceLabel
@onready var _fate_label: Label = $HudOverlay/TopBar/TopHBox/FateLabel
@onready var _faith_label: Label = $HudOverlay/TopBar/TopHBox/FaithLabel
@onready var _stats_panel: PanelContainer = $HudOverlay/StatsPanel
@onready var _hash_label: Label = $HudOverlay/StatsPanel/StatsVBox/HashLabel
@onready var _map_info: Label = $HudOverlay/StatsPanel/StatsVBox/MapInfoLabel
@onready var _run_info: Label = $HudOverlay/StatsPanel/StatsVBox/RunInfoLabel
@onready var _inspector_card: PanelContainer = $HudOverlay/InspectorCard
@onready var _inspector_title: Label = $HudOverlay/InspectorCard/InspectorVBox/InspectorHeader/InspectorTitle
@onready var _inspector_close_btn: Button = $HudOverlay/InspectorCard/InspectorVBox/InspectorHeader/InspectorCloseButton
@onready var _inspector_body: RichTextLabel = $HudOverlay/InspectorCard/InspectorVBox/InspectorBody
@onready var _inspect_cmd_btn: Button = $HudOverlay/InspectorCard/InspectorVBox/InspectorActions/InspectCommandBtn
@onready var _inspect_van_btn: Button = $HudOverlay/InspectorCard/InspectorVBox/InspectorActions/InspectVanguardBtn
@onready var _map_panel: PanelContainer = $MapPanel
@onready var _map_viewport_container: SubViewportContainer = $MapPanel/MapViewportContainer
@onready var _map_host: SubViewport = $MapPanel/MapViewportContainer/SubViewport
@onready var _event_panel: PanelContainer = $HudOverlay/EventPanel
@onready var _event_title: Label = $HudOverlay/EventPanel/EventVBox/EventHeader/EventTitle
@onready var _event_toggle_btn: Button = $HudOverlay/EventPanel/EventVBox/EventHeader/EventToggleButton
@onready var _event_log: Label = $HudOverlay/EventPanel/EventVBox/EventLogLabel
@onready var _event_rich: RichTextLabel = $HudOverlay/EventPanel/EventVBox/EventRichLog
@onready var _event_divider: TextureRect = $HudOverlay/EventPanel/EventVBox/EventDivider
@onready var _filter_bar: PanelContainer = $HudOverlay/OverlayFilterBar
@onready var _filter_std_btn: Button = $HudOverlay/OverlayFilterBar/FilterHBox/FilterStdButton
@onready var _filter_qi_btn: Button = $HudOverlay/OverlayFilterBar/FilterHBox/FilterQiButton
@onready var _filter_blight_btn: Button = $HudOverlay/OverlayFilterBar/FilterHBox/FilterBlightButton
@onready var _dock_panel: PanelContainer = $HudOverlay/PanelBar
@onready var _step30_btn: Button = $HudOverlay/TopBar/TopHBox/Step30Button
@onready var _step1_btn: Button = $HudOverlay/TopBar/TopHBox/Step1Button
@onready var _speed_controls: HBoxContainer = $HudOverlay/TopBar/TopHBox/SpeedControls
@onready var _pause_btn: Button = $HudOverlay/TopBar/TopHBox/SpeedControls/PauseButton
@onready var _speed_1x_btn: Button = $HudOverlay/TopBar/TopHBox/SpeedControls/Speed1xButton
@onready var _speed_2x_btn: Button = $HudOverlay/TopBar/TopHBox/SpeedControls/Speed2xButton
@onready var _speed_4x_btn: Button = $HudOverlay/TopBar/TopHBox/SpeedControls/Speed4xButton
@onready var _back_btn: Button = $HudOverlay/TopBar/TopHBox/BackButton
@onready var _tactics_btn: Button = $HudOverlay/PanelBar/DockHBox/TacticsButton
@onready var _status: Label = $HudOverlay/StatusLabel
@onready var _error_dialog: AcceptDialog = $ErrorDialog
@onready var _quest_layer: CanvasLayer = $QuestLayer
@onready var _panel_layer: CanvasLayer = $PanelLayer
@onready var _tactics_layer: CanvasLayer = $TacticsLayer
@onready var _tutorial_layer: CanvasLayer = $TutorialLayer
@onready var _panel_buttons := {
	"command": $HudOverlay/PanelBar/DockHBox/CommandDockButton,
	"tech": $HudOverlay/PanelBar/DockHBox/TechPanelButton,
	"forge": $HudOverlay/PanelBar/DockHBox/ForgePanelButton,
	"bestiary": $HudOverlay/PanelBar/DockHBox/BestiaryPanelButton,
	"vanguard": $HudOverlay/PanelBar/DockHBox/VanguardPanelButton,
}

var _sb_side: StyleBox = null
var _sb_map: StyleBox = null
var _sb_topbar: StyleBox = null
var _sb_btn_normal: StyleBox = null
var _sb_btn_active: StyleBox = null
var _sb_btn_disabled: StyleBox = null
var _sb_focus: StyleBox = null
var _missing_probe: Texture2D = null


func _ready() -> void:
	_install_theme()
	_cache_styles()
	_apply_styles()
	_wire_buttons()

	if not ClassDB.class_exists("DahuangWorld"):
		_fail("DahuangWorld 未注册：GDExtension 未加载或版本不匹配。")
		return

	_world = DahuangWorld.new()
	if _world == null:
		_fail("DahuangWorld 实例化失败。")
		return

	var domain := RunCfg.domain
	var safe_start := not RunCfg.skip_tutorial
	var ok: bool = _world.create(RunCfg.seed_value, domain, RunCfg.scale, RunCfg.difficulty, safe_start)
	if not ok:
		_fail("世界生成失败：%s" % _world.last_error())
		return

	_run_summary = _make_run_summary()
	_playing = true
	_paused = false
	_sim_speed = 1
	_sync_speed_buttons()
	_pause_btn.text = "暂停"
	_step1_btn.grab_focus()
	_mount_map()
	_setup_tutorial_ui()
	_apply_glossary_tooltips()
	_refresh_all()
	_set_status("自动推演：每 %.1f 秒 1 天，可随时暂停。" % AUTO_STEP_INTERVAL, SMOKE)


func _exit_tree() -> void:
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null:
		if mgr.focus_world_requested.is_connected(_on_tutorial_focus_world):
			mgr.focus_world_requested.disconnect(_on_tutorial_focus_world)
		if _speed_controls != null:
			mgr.unregister_target("speed_controls", _speed_controls)
		if _panel_buttons.has("command"):
			mgr.unregister_target("btn_chieftain_focus", _panel_buttons["command"])
		if _tactics_btn != null:
			mgr.unregister_target("panel_squad_equip", _tactics_btn)
			mgr.unregister_target("world_first_beast_marker", _tactics_btn)
		if _panel_buttons.has("forge"):
			mgr.unregister_target("btn_forge_or_imprint", _panel_buttons["forge"])
		if _panel_buttons.has("vanguard"):
			mgr.unregister_target("btn_dispatch_vanguard", _panel_buttons["vanguard"])
		mgr.unbind_world_context(self)


## 把 world_map.tscn（P4.2 大地图）挂到中部 SubViewport 里，并把世界交给地图脚本。
func _mount_map() -> void:
	if _world == null or _map_host == null:
		return
	_map_view = WORLD_MAP_SCENE.instantiate()
	if _map_view == null:
		return
	_map_host.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	_map_host.add_child(_map_view)
	_map_view.setup(_world)
	_map_view.set_overlay_events(_world.events())
	_map_view.refresh()
	# 布局完成后让相机把整张地图框进视口（SubViewport 尺寸由容器决定）。
	_map_panel.resized.connect(_fit_map_camera)
	_fit_map_camera.call_deferred()


func _fit_map_camera() -> void:
	if _map_view == null:
		return
	_map_view.fit_camera_to_view()


func _process(delta: float) -> void:
	if _panel != null or _tactics != null:
		return
	if not _playing or _paused or _sim_speed <= 0 or _world == null:
		return
	_auto_accum += delta
	var interval := AUTO_STEP_INTERVAL / float(maxi(1, _sim_speed))
	if _auto_accum < interval:
		return
	_auto_accum = 0.0
	_advance(1)


func _install_theme() -> void:
	var system_font := SystemFont.new()
	system_font.font_names = PackedStringArray([
		"Microsoft YaHei", "PingFang SC", "Noto Sans CJK SC", "SimHei", "SimSun", "sans-serif",
	])
	system_font.allow_system_fallback = true
	var theme := Theme.new()
	theme.default_font = system_font
	theme.default_font_size = 15
	self.theme = theme


func _cache_styles() -> void:
	_sb_side = InkTheme.make_panel_style(14.0, 12.0, 6)
	_sb_map = StyleBoxEmpty.new()
	_sb_topbar = InkTheme.make_topbar_style()
	_sb_btn_normal = InkTheme._make_btn_flat_style(
		Color("#181C21", 0.85),
		Color(GOLD.r, GOLD.g, GOLD.b, 0.45),
		10.0,
		4.0
	)
	_sb_btn_active = InkTheme._make_btn_flat_style(
		Color("#232931", 0.95),
		Color(GOLD.r, GOLD.g, GOLD.b, 1.0),
		10.0,
		4.0
	)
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


func _texture_or_null(id: String) -> Texture2D:
	if Assets.is_placeholder(id):
		return null
	if _missing_probe == null:
		_missing_probe = Assets.load_texture("__missing_asset_probe__")
	var texture: Texture2D = Assets.load_texture(id)
	if texture == null or texture == _missing_probe:
		return null
	return texture


func _make_side_style() -> StyleBoxFlat:
	# 左侧窄栏专用：玄墨底 + 细鎏金边（不用 panel_bg 的 210px 花边，避免文字压到纹样上）。
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.085, 0.098, 0.110, 0.94)
	style.border_color = Color(GOLD.r, GOLD.g, GOLD.b, 0.55)
	style.set_border_width_all(1)
	style.set_corner_radius_all(6)
	style.content_margin_left = 16.0
	style.content_margin_top = 12.0
	style.content_margin_right = 16.0
	style.content_margin_bottom = 12.0
	return style


func _make_map_style() -> StyleBoxFlat:
	# 地图容器：玄墨底 + 2px 鎏金边（比 panel_bg 的 210px 花边更适合大面积视口）。
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.043, 0.051, 0.059, 0.96)
	style.border_color = Color(GOLD.r, GOLD.g, GOLD.b, 0.72)
	style.set_border_width_all(2)
	style.set_corner_radius_all(4)
	style.content_margin_left = 4.0
	style.content_margin_top = 4.0
	style.content_margin_right = 4.0
	style.content_margin_bottom = 4.0
	return style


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
	button.add_theme_color_override("font_hover_color", Color(1.0, 1.0, 1.0, 0.98))
	button.add_theme_color_override("font_pressed_color", Color(1.0, 1.0, 1.0, 0.98))
	button.add_theme_color_override("font_hover_pressed_color", Color(1.0, 1.0, 1.0, 0.98))
	button.add_theme_color_override("font_focus_color", PAPER)
	button.add_theme_color_override("font_disabled_color", SMOKE)
	button.add_theme_font_size_override("font_size", 15)
	button.add_theme_constant_override("outline_size", 3)
	button.add_theme_color_override("font_outline_color", Color(0.035, 0.04, 0.045, 0.92))


func _apply_styles() -> void:
	_background.color = Color(0.045, 0.055, 0.065, 1.0)
	_topbar.add_theme_stylebox_override("panel", _sb_topbar)
	_event_panel.add_theme_stylebox_override("panel", _sb_side)
	_stats_panel.add_theme_stylebox_override("panel", _sb_side)
	_inspector_card.add_theme_stylebox_override("panel", _sb_side)
	_filter_bar.add_theme_stylebox_override("panel", InkTheme.make_panel_style(8.0, 6.0, 8))
	_dock_panel.add_theme_stylebox_override("panel", InkTheme.make_dock_style())
	_map_panel.add_theme_stylebox_override("panel", _sb_map)
	UiLayers.apply_z_index(_map_panel, UiLayers.WORLD_BASE)
	UiLayers.apply_z_index(_hud_overlay, UiLayers.HUD_BASE)
	UiLayers.apply_z_index(_stats_panel, UiLayers.HUD_INSPECTOR)
	UiLayers.apply_z_index(_inspector_card, UiLayers.HUD_INSPECTOR)
	UiLayers.apply_canvas_layer(_quest_layer, UiLayers.HUD_QUEST)
	UiLayers.apply_canvas_layer(_panel_layer, UiLayers.PANEL_MAIN)
	UiLayers.apply_canvas_layer(_tactics_layer, UiLayers.TACTICS_OVERLAY)
	UiLayers.apply_canvas_layer(_tutorial_layer, UiLayers.MODAL_DIALOG)

	for label in [_pop_label, _res_label]:
		label.add_theme_font_size_override("font_size", 14)
		label.add_theme_color_override("font_color", PAPER)
	_date_label.add_theme_font_size_override("font_size", 15)
	_date_label.add_theme_color_override("font_color", GOLD)
	_fate_label.add_theme_font_size_override("font_size", 14)
	_fate_label.add_theme_color_override("font_color", JADE)
	_faith_label.add_theme_font_size_override("font_size", 14)
	_faith_label.add_theme_color_override("font_color", GOLD)
	_hash_label.add_theme_font_size_override("font_size", 11)
	_hash_label.add_theme_color_override("font_color", SMOKE)
	_map_info.add_theme_font_size_override("font_size", 13)
	_map_info.add_theme_color_override("font_color", PAPER)
	_run_info.add_theme_font_size_override("font_size", 12)
	_run_info.add_theme_color_override("font_color", SMOKE)
	_run_info.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	_inspector_body.add_theme_font_size_override("normal_font_size", 13)
	_inspector_body.add_theme_color_override("default_color", PAPER)
	_event_log.add_theme_font_size_override("font_size", 12)
	_event_log.add_theme_color_override("font_color", PAPER)
	_event_log.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	# 天机纪事富文本（按 kind 着色）：字体 / 底色跟随主题。
	_event_rich.add_theme_font_size_override("normal_font_size", 12)
	_event_rich.add_theme_font_size_override("bold_font_size", 12)
	_event_rich.add_theme_color_override("default_color", PAPER)
	_event_rich.add_theme_constant_override("line_separation", 4)
	_status.add_theme_font_size_override("font_size", 11)
	_status.add_theme_color_override("font_color", SMOKE)

	var divider := _texture_or_null("deco_gold_divider")
	if divider == null:
		_event_divider.hide()
	else:
		_event_divider.texture = divider
		_event_divider.custom_minimum_size = Vector2(0, 8)
		_event_divider.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		_event_divider.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED


func _wire_buttons() -> void:
	for button in [
		_step30_btn, _step1_btn, _pause_btn, _speed_1x_btn, _speed_2x_btn, _speed_4x_btn, _back_btn,
		_filter_std_btn, _filter_qi_btn, _filter_blight_btn,
		_event_toggle_btn, _inspector_close_btn, _inspect_cmd_btn, _inspect_van_btn
	]:
		_apply_button_skin(button as Button)
	for id in _panel_buttons.keys():
		var panel_button: Button = _panel_buttons[id]
		_apply_button_skin(panel_button)
		panel_button.pressed.connect(_on_panel_button.bind(String(id)))
	# P4.5 演武场：唯一入口，用鎏金主按钮样式强调。
	_apply_button_skin(_tactics_btn, true)
	_tactics_btn.text = "演武 [F6]"
	_tactics_btn.pressed.connect(_on_tactics)
	_step30_btn.text = "+30天"
	_step1_btn.text = "+1天"
	_pause_btn.text = "⏸"
	_back_btn.text = "⚙ 菜单"
	_step30_btn.pressed.connect(_on_step_30)
	_step1_btn.pressed.connect(_on_step_1)
	_pause_btn.pressed.connect(_on_pause)
	_speed_1x_btn.pressed.connect(func() -> void: set_sim_speed(1, true))
	_speed_2x_btn.pressed.connect(func() -> void: set_sim_speed(2, true))
	_speed_4x_btn.pressed.connect(func() -> void: set_sim_speed(4, true))
	_back_btn.pressed.connect(_on_back)
	_error_dialog.confirmed.connect(_on_back)
	_filter_std_btn.pressed.connect(func() -> void: _set_overlay_mode(0))
	_filter_qi_btn.pressed.connect(func() -> void: _set_overlay_mode(1))
	_filter_blight_btn.pressed.connect(func() -> void: _set_overlay_mode(2))
	_event_toggle_btn.pressed.connect(_on_toggle_events)
	_inspector_close_btn.pressed.connect(func() -> void: _inspector_card.visible = false)
	_inspect_cmd_btn.pressed.connect(func() -> void: open_panel("command"))
	_inspect_van_btn.pressed.connect(func() -> void: open_panel("vanguard"))
	_map_viewport_container.gui_input.connect(_on_map_gui_input)


# ---------------------------------------------------------------------------
# P4.3 首领面板：CanvasLayer + 居中 Panel，关闭后回到世界壳（打开时暂停推演）。
# ---------------------------------------------------------------------------

func open_panel(id: String) -> bool:
	if _world == null or not PANEL_SCENES.has(id):
		return false
	if _panel != null:
		close_panel()
	var panel_scene: PackedScene = PANEL_SCENES[id]
	var panel := panel_scene.instantiate() as Control
	if panel == null:
		_set_status("面板「%s」实例化失败。" % String(PANEL_LABELS.get(id, id)), CINNABAR)
		return false
	_panel_layer.add_child(panel)
	panel.setup(_world)
	if panel.has_signal("closed"):
		panel.closed.connect(close_panel)
	_panel = panel
	_panel_id = String(id)
	_set_status(
		"面板「%s」已打开：自动推演暂停，关闭后恢复。" % String(PANEL_LABELS.get(id, id)), GOLD
	)
	return true


func close_panel() -> void:
	if _panel == null:
		return
	var panel := _panel
	_panel = null
	_panel_id = ""
	panel.queue_free()
	_auto_accum = 0.0
	if _playing and not _paused:
		_set_status("已关闭面板，继续自动推演（每 %.1f 秒 1 天）。" % AUTO_STEP_INTERVAL, SMOKE)
	else:
		_set_status("已关闭面板。", SMOKE)


func _on_panel_button(id: String) -> void:
	open_panel(id)


# ---------------------------------------------------------------------------
# P4.5 演武场：战棋覆盖层（不切场景，世界实例保持存活；关闭后继续推演，世界状态不变）
# ---------------------------------------------------------------------------

## 用当前世界的 seed / domain（随机域取 stats 里的实际域）打开一场沙盒围猎。
func open_tactics() -> bool:
	if _world == null:
		_set_status("世界尚未创建，无法打开演武场。", CINNABAR)
		return false
	if _tactics != null:
		return true
	if _panel != null:
		close_panel()
	var overlay := TACTICS_SCENE.instantiate() as Control
	if overlay == null:
		_set_status("演武场场景实例化失败。", CINNABAR)
		return false
	var actual_domain := int(_world.stats().get("domain", RunCfg.domain))
	# 覆盖层方式：不 change_scene，只给 @export 的 seed/domain 赋值后挂到 CanvasLayer。
	overlay.set("seed", RunCfg.seed_value)
	overlay.set("domain", actual_domain)
	_tactics_layer.add_child(overlay)
	overlay.connect("closed", _on_tactics_closed)
	_tactics = overlay
	_auto_accum = 0.0
	_set_status(
		"演武场：手动围猎（沙盒战 Q35：不回写世界）。Esc / 结算后返回世界壳。", GOLD
	)
	return true


## 关闭演武场覆盖层（由战棋场景的 closed 信号触发）。
func close_tactics() -> void:
	if _tactics == null:
		return
	var overlay := _tactics
	_tactics = null
	if is_instance_valid(overlay):
		if overlay.get_parent() != null:
			overlay.get_parent().remove_child(overlay)
		overlay.queue_free()
	_auto_accum = 0.0
	if _playing and not _paused:
		_set_status("已离开演武场，继续自动推演（每 %.1f 秒 1 天）。" % AUTO_STEP_INTERVAL, SMOKE)
	else:
		_set_status("已离开演武场。", SMOKE)


func _on_tactics() -> void:
	open_tactics()


func _on_tactics_closed(result: Dictionary) -> void:
	var winner := int(result.get("winner", -1))
	var turns := int(result.get("turns", 0))
	var text := "演武场战报：%s · %d 回合（沙盒战，世界状态不变）" % [
		"我方胜" if winner == 0 else ("敌方胜" if winner == 1 else "未分胜负"), turns,
	]
	_push_log(text)
	close_tactics()
	if winner == 0:
		var mgr := get_node_or_null("/root/TutorialManager")
		if mgr != null:
			mgr.notify_tactics_victory()
	# 返回世界壳后刷新 HUD / 天机纪事（世界本身未变：沙盒战 Q35 不回写）。
	_refresh_all()
	_refresh_map()


func _make_run_summary() -> String:
	var stats: Dictionary = _world.stats()
	var actual_domain := int(stats.get("domain", 0))
	var domain_name := String(DOMAIN_NAMES[clampi(actual_domain, 0, DOMAIN_NAMES.size() - 1)])
	var domain_ancient := String(DOMAIN_ANCIENT[clampi(actual_domain, 0, DOMAIN_ANCIENT.size() - 1)])
	var selected_domain := "随机域" if RunCfg.domain < 0 else String(
		DOMAIN_NAMES[clampi(RunCfg.domain, 0, DOMAIN_NAMES.size() - 1)]
	)
	var scale_name := String(SCALE_NAMES[clampi(RunCfg.scale, 0, SCALE_NAMES.size() - 1)])
	var difficulty_name := String(
		DIFFICULTY_NAMES[clampi(RunCfg.difficulty, 0, DIFFICULTY_NAMES.size() - 1)]
	)
	return "开局：%s → %s《%s》 · %s · 人口滑杆 %d · %s · 种子 %d · 气运剩余 %d / 消费项 %d" % [
		selected_domain, domain_name, domain_ancient, scale_name, RunCfg.population,
		difficulty_name, RunCfg.seed_value, RunCfg.fate_remaining, RunCfg.fate_option_indices.size(),
	]


func _advance(days: int) -> void:
	if _world == null or days <= 0:
		return
	var advanced: int = _world.step(days)
	_append_events()
	if advanced <= 0:
		var error_text := String(_world.last_error())
		if not error_text.is_empty():
			_push_log("推进失败：%s" % error_text)
	_refresh_all()
	_refresh_map()
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null:
		if _world.has_method("pop_event_logs"):
			mgr.process_world_events(_world.pop_event_logs())
		mgr.poll_world_state()
	_refresh_tutorial_marker()


## 每次 step 之后重建大地图（地块 / 灵气 / 迷雾 / 实体 / 领土），并转交事件给事件层。
func _refresh_map() -> void:
	if _map_view == null or _world == null:
		return
	_map_view.set_overlay_events(_world.events())
	_map_view.refresh()
	if _overlay_mode != 0 and _map_view.has_method("set_strategic_overlay"):
		var snap: Dictionary = _world.snapshot()
		_map_view.set_strategic_overlay(
			_overlay_mode,
			_world.get_map_overlay_bytes(),
			int(snap.get("width", 0)),
			int(snap.get("height", 0))
		)


func _append_events() -> void:
	var events: Array = _world.events()
	for raw in events:
		if raw is Dictionary:
			var event: Dictionary = raw
			_push_chronicle(int(event.get("kind", 0)), _format_event(event))


func _format_event(event: Dictionary) -> String:
	var kind := int(event.get("kind", 0))
	var tick := int(event.get("tick", 0))
	var value := int(event.get("value", 0))
	var aux := int(event.get("aux", 0))
	var name := String(EVENT_NAMES.get(kind, ""))
	var detail := ""
	if value != 0 or aux != 0:
		detail = "（值 %d / 附 %d）" % [value, aux]
	if name.is_empty():
		return "第 %d 天 · 事件 #%d%s" % [tick + 1, kind, detail]
	return "第 %d 天 · %s%s" % [tick + 1, name, detail]


## 天机纪事配色：聚灵 = 翠玉，天罚 = 朱砂，其它（含系统提示）= 烟岚。
func _event_color(kind: int) -> Color:
	match kind:
		1, 2, 3:
			return JADE
		4, 5, 6:
			return CINNABAR
		_:
			return SMOKE


## 追加一条编年史（旧 → 新），只保留最近 MAX_LOG_HISTORY 条滚动历史。
func _push_chronicle(kind: int, text: String) -> void:
	_chronicle.append({"kind": kind, "text": text})
	while _chronicle.size() > MAX_LOG_HISTORY:
		_chronicle.remove_at(0)


func _push_log(line: String) -> void:
	_push_chronicle(-1, line)


func _render_event_log() -> void:
	if _chronicle.is_empty():
		var empty_text := "尚无天机纪事。\n推进时间后，此处显示最近 5 条事件。"
		_event_log.text = empty_text
		if _event_rich != null:
			_event_rich.text = "[color=#9BA0A6]%s[/color]" % empty_text
		if _event_title != null:
			_event_title.text = "天机纪事（最近 5 条）"
		return
	# 新的在上：从历史末尾往前取最近 5 条；Label 同步纯文本（兼容旧冒烟）。
	var rich_lines := PackedStringArray()
	var plain_lines := PackedStringArray()
	var visible_count := mini(_chronicle.size(), MAX_LOG_LINES)
	for index in range(visible_count):
		var entry: Dictionary = _chronicle[_chronicle.size() - 1 - index]
		var text := String(entry.get("text", ""))
		var color := _event_color(int(entry.get("kind", 0)))
		rich_lines.append("[color=#%s]%s[/color]" % [color.to_html(false), text])
		plain_lines.append(text)
	_event_log.text = "\n".join(plain_lines)
	if _event_rich != null:
		_event_rich.text = "\n".join(rich_lines)
	if _event_title != null:
		_event_title.text = "天机纪事（最近 5 条 / 历史 %d）" % _chronicle.size()


## 天机纪事历史条数（冒烟 / 截图脚本断言用）。
func chronicle_history_size() -> int:
	return _chronicle.size()


func _refresh_all() -> void:
	if _world == null:
		return
	_refresh_topbar()
	_refresh_stats()
	_render_event_log()


func _refresh_topbar() -> void:
	var stats: Dictionary = _world.stats()
	var tick := int(stats.get("tick", 0))
	var year_num := (tick / 360) + 1
	var day_in_year := (tick % 360) + 1
	var term_idx := clampi((day_in_year - 1) / 15, 0, SOLAR_TERMS.size() - 1)
	var term_name := String(SOLAR_TERMS[term_idx])
	_date_label.text = "大荒第 %d 年 · 第 %d 天 · %s" % [year_num, day_in_year, term_name]
	_date_label.tooltip_text = "累计推演 %d 天 · 最高代数 %d 代" % [tick + 1, int(stats.get("max_generation", 1))]

	var player_pop := int(stats.get("player_population", 0))
	var total_humans := int(stats.get("humans", 0))
	_pop_label.text = "👥 %d" % player_pop
	_pop_label.tooltip_text = "玩家部族人口 %d · 天下人族总计 %d · 最高代数 %d" % [
		player_pop, total_humans, int(stats.get("max_generation", 1))
	]

	var grain := int(stats.get("grain", 0))
	var wood := int(stats.get("wood", 0))
	var stone := int(stats.get("stone", 0))
	_res_label.text = "🌾 %d   🪵 %d   🪨 %d" % [grain, wood, stone]
	_res_label.tooltip_text = "全图总储量：粮食 %d · 木材 %d · 石料 %d · 矿石 %d" % [
		grain, wood, stone, int(stats.get("ore", 0))
	]

	var fate := int(stats.get("fate_points", 0))
	_fate_label.text = "☯ %d" % fate
	_fate_label.tooltip_text = "天命气运点数：%d" % fate

	var faith := int(round(float(stats.get("faith_player", 0.0))))
	_faith_label.text = "✨ %d" % faith
	_faith_label.tooltip_text = "部族香火本源：%d（天下总计 %d）" % [
		faith, int(round(float(stats.get("faith_total", 0.0))))
	]

	_hash_label.text = "hash %d" % int(stats.get("state_hash", 0))


func _refresh_stats() -> void:
	var stats: Dictionary = _world.stats()
	var snapshot: Dictionary = _world.snapshot()
	var width := int(snapshot.get("width", 0))
	var height := int(snapshot.get("height", 0))
	var settlement_count := int(snapshot.get("settlement_count", 0))
	var beast_count := int(snapshot.get("beast_count", 0))
	_map_info.text = "地图 %d×%d · 聚落 %d（玩家 %d）· 异兽 %d · 人族 %d · 部落 %d\n科技 %d · 聚灵 %d · 天罚 %d · 先遣队 %d · 玩家人口 %d" % [
		width, height, settlement_count, int(stats.get("player_settlements", 0)), beast_count,
		int(stats.get("humans", 0)), int(stats.get("tribes", 0)), int(stats.get("tech_count", 0)),
		int(stats.get("surges", 0)), int(stats.get("tribulations", 0)),
		int(stats.get("vanguards", 0)), int(stats.get("player_population", 0)),
	]
	_run_info.text = "%s\n人口：滑杆 %d / 世界实际 %d（桥接 create() 暂按档位上界生成）" % [
		_run_summary, RunCfg.population, int(stats.get("player_population", 0)),
	]


func _on_step_30() -> void:
	_advance(30)


func _on_step_1() -> void:
	_advance(1)


func _on_pause() -> void:
	if not _playing:
		return
	if _paused or _sim_speed == 0:
		set_sim_speed(1, true)
	else:
		set_sim_speed(0, true)


func get_sim_speed() -> int:
	if _paused:
		return 0
	return _sim_speed


func set_sim_speed(speed: int, from_user: bool = true) -> void:
	if speed <= 0:
		_paused = true
		_pause_btn.text = "▶"
		_set_status("已暂停推演", SMOKE)
	else:
		_paused = false
		_sim_speed = speed
		_pause_btn.text = "⏸"
		_set_status("推演中 · %d×" % _sim_speed, SMOKE)
	_sync_speed_buttons()
	if from_user:
		var mgr := get_node_or_null("/root/TutorialManager")
		if mgr != null:
			mgr.notify_speed_changed(speed)


func _sync_speed_buttons() -> void:
	var cur := get_sim_speed()
	_speed_1x_btn.set_pressed_no_signal(cur == 1)
	_speed_2x_btn.set_pressed_no_signal(cur == 2)
	_speed_4x_btn.set_pressed_no_signal(cur == 4)


func _setup_tutorial_ui() -> void:
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr == null:
		return
	mgr.bind_world_context(_world, self)
	if not mgr.focus_world_requested.is_connected(_on_tutorial_focus_world):
		mgr.focus_world_requested.connect(_on_tutorial_focus_world)

	mgr.register_target("speed_controls", _speed_controls)
	mgr.register_target("btn_chieftain_focus", _panel_buttons["command"])
	mgr.register_target("panel_squad_equip", _tactics_btn)
	mgr.register_target("world_first_beast_marker", _tactics_btn)
	mgr.register_target("btn_forge_or_imprint", _panel_buttons["forge"])
	mgr.register_target("btn_dispatch_vanguard", _panel_buttons["vanguard"])

	if _quest_layer != null:
		_tutorial_highlight = TUTORIAL_HIGHLIGHT_SCENE.instantiate() as Control
		_tutorial_checklist = TUTORIAL_CHECKLIST_SCENE.instantiate() as Control
		UiLayers.apply_z_index(_tutorial_checklist, UiLayers.HUD_QUEST)
		UiLayers.apply_z_index(_tutorial_highlight, UiLayers.HUD_HIGHLIGHT)
		_quest_layer.add_child(_tutorial_highlight)
		_quest_layer.add_child(_tutorial_checklist)
	if _tutorial_layer != null:
		_tutorial_modal = TUTORIAL_TIP_MODAL_SCENE.instantiate() as Control
		UiLayers.apply_z_index(_tutorial_modal, UiLayers.MODAL_DIALOG)
		_tutorial_layer.add_child(_tutorial_modal)

	mgr.start_tutorial(RunCfg.skip_tutorial)
	_refresh_tutorial_marker()


func _apply_glossary_tooltips() -> void:
	if _panel_buttons.has("forge"):
		Glossary.apply_tooltip(_panel_buttons["forge"], PackedStringArray(["弑兽夺能", "空器之躯"]))
	if _panel_buttons.has("vanguard"):
		Glossary.apply_tooltip(_panel_buttons["vanguard"], PackedStringArray(["先遣者"]))
	if _event_panel != null:
		Glossary.apply_tooltip(_event_panel, PackedStringArray(["聚灵", "天罚", "煞气"]))


func _on_tutorial_focus_world(tile_x: float, tile_y: float) -> void:
	if _map_view != null and _map_view.has_method("focus_tile"):
		_map_view.focus_tile(tile_x, tile_y, 2.2)


func _refresh_tutorial_marker() -> void:
	if _map_view == null or _world == null or not _map_view.has_method("set_tutorial_marker"):
		return
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr == null or not mgr.is_active():
		_map_view.set_tutorial_marker(0, 0, false)
		return
	var snap: Dictionary = _world.get_tutorial_state_snapshot()
	var alive := bool(snap.get("tutorial_beast_alive", false))
	_map_view.set_tutorial_marker(
		int(snap.get("tutorial_beast_x", 0)),
		int(snap.get("tutorial_beast_y", 0)),
		alive
	)


func _on_back() -> void:
	get_tree().change_scene_to_file("res://scenes/menu.tscn")


func _set_status(text: String, color: Color) -> void:
	_status.text = text
	_status.add_theme_color_override("font_color", color)


func _fail(message: String) -> void:
	_playing = false
	for button in [_step30_btn, _step1_btn, _pause_btn, _tactics_btn]:
		(button as Button).disabled = true
	for id in _panel_buttons.keys():
		(_panel_buttons[id] as Button).disabled = true
	_set_status(message, CINNABAR)
	_error_dialog.dialog_text = message
	_error_dialog.popup_centered()


func _unhandled_input(event: InputEvent) -> void:
	if not (event is InputEventKey):
		return
	var key := event as InputEventKey
	if not key.pressed or key.echo:
		return
	match key.keycode:
		KEY_F1:
			_on_panel_button("command")
			get_viewport().set_input_as_handled()
		KEY_F2:
			_on_panel_button("tech")
			get_viewport().set_input_as_handled()
		KEY_F3:
			_on_panel_button("forge")
			get_viewport().set_input_as_handled()
		KEY_F4:
			_on_panel_button("vanguard")
			get_viewport().set_input_as_handled()
		KEY_F5:
			_on_panel_button("bestiary")
			get_viewport().set_input_as_handled()
		KEY_F6:
			_on_tactics()
			get_viewport().set_input_as_handled()
		KEY_F12:
			_stats_panel.visible = not _stats_panel.visible
			if _stats_panel.visible:
				_inspector_card.visible = false
			get_viewport().set_input_as_handled()
		KEY_SPACE:
			if _panel == null and _tactics == null:
				_on_pause()
				get_viewport().set_input_as_handled()
		KEY_ESCAPE:
			if _panel != null:
				close_panel()
				get_viewport().set_input_as_handled()
			elif _inspector_card.visible:
				_inspector_card.visible = false
				get_viewport().set_input_as_handled()


func _set_overlay_mode(mode: int) -> void:
	_overlay_mode = mode
	_filter_std_btn.set_pressed_no_signal(mode == 0)
	_filter_qi_btn.set_pressed_no_signal(mode == 1)
	_filter_blight_btn.set_pressed_no_signal(mode == 2)
	if _world == null or _map_view == null:
		return
	if _map_view.has_method("set_strategic_overlay"):
		var snap: Dictionary = _world.snapshot()
		_map_view.set_strategic_overlay(
			mode,
			_world.get_map_overlay_bytes(),
			int(snap.get("width", 0)),
			int(snap.get("height", 0))
		)


func _on_toggle_events() -> void:
	_events_collapsed = not _events_collapsed
	_event_rich.visible = not _events_collapsed
	_event_divider.visible = not _events_collapsed
	_event_toggle_btn.text = "展开" if _events_collapsed else "收起"
	if _events_collapsed:
		_event_panel.offset_top = -114.0
	else:
		_event_panel.offset_top = -248.0


func _on_map_gui_input(event: InputEvent) -> void:
	if _world == null or _map_view == null:
		return
	if not (event is InputEventMouseButton):
		return
	var btn := event as InputEventMouseButton
	if btn.button_index != MOUSE_BUTTON_LEFT:
		return
	if btn.pressed:
		_map_pressing_left = true
		_map_press_pos = btn.position
	elif _map_pressing_left:
		_map_pressing_left = false
		if btn.position.distance_to(_map_press_pos) < 6.0:
			var cam = _map_view.camera()
			if cam != null and cam.has_method("screen_to_tile"):
				var tile_pos: Vector2 = cam.screen_to_tile(btn.position, _map_viewport_container.size)
				_show_inspector(tile_pos.x, tile_pos.y)


func _show_inspector(tile_x: float, tile_y: float) -> void:
	if _world == null or not _world.has_method("query_entity_or_tribe_at"):
		return
	var info: Dictionary = _world.query_entity_or_tribe_at(tile_x, tile_y)
	if info.is_empty():
		return
	var kind := String(info.get("kind", "tile"))
	match kind:
		"settlement":
			var cap_tag := "[color=#D4B475]【主城】[/color]" if bool(info.get("is_capital", false)) else "[color=#4EA88F]【分据点】[/color]"
			_inspector_title.text = "聚落 #%d" % int(info.get("id", 0))
			_inspector_body.text = "%s\n所属部落：%d\n坐标：(%d, %d)\n常住人口：%d\n领土半径：%d 格" % [
				cap_tag,
				int(info.get("tribe", 0)),
				int(info.get("x", 0)),
				int(info.get("y", 0)),
				int(info.get("population", 0)),
				int(info.get("territory_radius", 1)),
			]
			_inspect_cmd_btn.visible = true
			_inspect_van_btn.visible = true
		"human":
			var traits_mask := int(info.get("traits", 0))
			var trait_tags: Array = []
			if (traits_mask & 1) != 0: trait_tags.append("[color=#4EA88F]【耐瘴】[/color]")
			if (traits_mask & 2) != 0: trait_tags.append("[color=#C84B31]【神力】[/color]")
			if (traits_mask & 4) != 0: trait_tags.append("[color=#D4B475]【长寿】[/color]")
			if (traits_mask & 8) != 0: trait_tags.append("[color=#4EA88F]【灵慧】[/color]")
			if (traits_mask & 16) != 0: trait_tags.append("[color=#D4B475]【神行】[/color]")
			if (traits_mask & 32) != 0: trait_tags.append("[color=#F0EBE1]【道心】[/color]")
			var trait_line := " ".join(trait_tags) if not trait_tags.is_empty() else "[color=#9BA0A6]凡胎[/color]"
			_inspector_title.text = "族人 #%d · 第 %d 代" % [int(info.get("id", 0)), int(info.get("generation", 1))]
			_inspector_body.text = "所属聚落：%d · 部落：%d\n年岁：%d 岁 · 气血：%d\n特质：%s" % [
				int(info.get("settlement", 0)),
				int(info.get("tribe", 0)),
				int(info.get("age_years", 0)),
				int(info.get("hp", 0)),
				trait_line,
			]
			_inspect_cmd_btn.visible = true
			_inspect_van_btn.visible = false
		"beast":
			_inspector_title.text = "山海异兽 #%d" % int(info.get("id", 0))
			_inspector_body.text = "[color=#C84B31]【凶兽】[/color] 物种编号：%d\n坐标：(%d, %d)\n气血：%d / %d\n寿元：%d 年" % [
				int(info.get("species", 0)),
				int(info.get("x", 0)),
				int(info.get("y", 0)),
				int(info.get("hp", 0)),
				int(info.get("hp_max", 0)),
				int(info.get("age_years", 0)),
			]
			_inspect_cmd_btn.visible = false
			_inspect_van_btn.visible = false
		_:
			var flags := int(info.get("surface_flags", 0))
			var flag_note := ""
			if (flags & 1) != 0: flag_note += " [color=#4EA88F]【灵脉】[/color]"
			if (flags & 2) != 0: flag_note += " [color=#C84B31]【煞气裂隙】[/color]"
			_inspector_title.text = "地貌 (%d, %d)" % [int(info.get("x", 0)), int(info.get("y", 0))]
			_inspector_body.text = "灵气：%.1f · 煞气：%.1f\n草食：%.1f · 肉食：%.1f%s" % [
				float(info.get("qi", 0.0)),
				float(info.get("blight", 0.0)),
				float(info.get("herb_food", 0.0)),
				float(info.get("meat_food", 0.0)),
				"\n" + flag_note if not flag_note.is_empty() else "",
			]
			_inspect_cmd_btn.visible = false
			_inspect_van_btn.visible = true
	_stats_panel.visible = false
	_inspector_card.visible = true
