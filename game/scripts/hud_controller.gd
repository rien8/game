extends Control
class_name HudController

signal speed_selected(speed_mult: int)
signal power_selected(power_id: int)
signal overlay_selected(mode: int)
signal map_tool_selected(tool_id: int)
signal reseed_map_requested()
signal continue_after_extinction()
signal restart_world()

const POWER_COSTS := [30.0, 45.0, 60.0]

@onready var top_bar: PanelContainer = %TopBar
@onready var power_dock: PanelContainer = %PowerDock
@onready var toast_panel: PanelContainer = %ToastPanel

@onready var year_label: Label = %YearLabel
@onready var pop_label: Label = %PopLabel
@onready var gen_label: Label = %GenLabel
@onready var beast_label: Label = %BeastLabel
@onready var essence_bar: ProgressBar = %EssenceBar
@onready var essence_label: Label = %EssenceLabel
@onready var toast_label: Label = %ToastLabel

@onready var btn_pause: Button = %BtnPause
@onready var btn_1x: Button = %Btn1x
@onready var btn_10x: Button = %Btn10x
@onready var btn_50x: Button = %Btn50x

@onready var btn_ov_combined: Button = %BtnOvCombined
@onready var btn_ov_qi: Button = %BtnOvQi
@onready var btn_ov_blight: Button = %BtnOvBlight
@onready var btn_ov_food: Button = %BtnOvFood
@onready var btn_ov_meat: Button = %BtnOvMeat
@onready var btn_ov_off: Button = %BtnOvOff

@onready var btn_gather_qi: TextureButton = %BtnGatherQi
@onready var btn_thunder: TextureButton = %BtnThunder
@onready var btn_enlighten: TextureButton = %BtnEnlighten
@onready var cost_gather_qi: Label = %CostGatherQi
@onready var cost_thunder: Label = %CostThunder
@onready var cost_enlighten: Label = %CostEnlighten

@onready var extinction_modal: PanelContainer = %ExtinctionModal
@onready var extinction_summary: Label = %ExtinctionSummary
@onready var btn_continue_observe: Button = %BtnContinueObserve
@onready var btn_restart_world: Button = %BtnRestartWorld

var _toast_timer: float = 0.0
var _extinction_shown: bool = false
var _sandbox_panel: PanelContainer
var _sandbox_body: VBoxContainer
var _sandbox_tile_label: Label
var _sandbox_buttons: Array[Button] = []
var _active_map_tool: int = 0

func _ready() -> void:
	toast_panel.visible = false
	extinction_modal.visible = false

	top_bar.add_theme_stylebox_override("panel", InkLuxuryTheme.make_topbar_style())
	power_dock.add_theme_stylebox_override("panel", InkLuxuryTheme.make_panel_style(22.0, 12.0))
	toast_panel.add_theme_stylebox_override("panel", InkLuxuryTheme.make_toast_style())
	extinction_modal.add_theme_stylebox_override("panel", InkLuxuryTheme.make_panel_style(24.0, 20.0))
	InkLuxuryTheme.apply_essence_bar(essence_bar)

	for btn in [btn_pause, btn_1x, btn_10x, btn_50x, btn_ov_combined, btn_ov_qi, btn_ov_blight, btn_ov_food, btn_ov_meat, btn_ov_off]:
		InkLuxuryTheme.apply_ink_button(btn, 10.0, 4.0)
	InkLuxuryTheme.apply_ink_button(btn_continue_observe, 16.0, 6.0)
	InkLuxuryTheme.apply_ink_button(btn_restart_world, 16.0, 6.0)

	btn_pause.pressed.connect(func() -> void: speed_selected.emit(0))
	btn_1x.pressed.connect(func() -> void: speed_selected.emit(1))
	btn_10x.pressed.connect(func() -> void: speed_selected.emit(10))
	btn_50x.pressed.connect(func() -> void: speed_selected.emit(50))

	btn_ov_combined.pressed.connect(func() -> void: overlay_selected.emit(0))
	btn_ov_qi.pressed.connect(func() -> void: overlay_selected.emit(1))
	btn_ov_blight.pressed.connect(func() -> void: overlay_selected.emit(2))
	btn_ov_food.pressed.connect(func() -> void: overlay_selected.emit(3))
	btn_ov_meat.pressed.connect(func() -> void: overlay_selected.emit(4))
	btn_ov_off.pressed.connect(func() -> void: overlay_selected.emit(-1))

	_build_map_sandbox_dock()

	btn_gather_qi.pressed.connect(func() -> void: power_selected.emit(0))
	btn_thunder.pressed.connect(func() -> void: power_selected.emit(1))
	btn_enlighten.pressed.connect(func() -> void: power_selected.emit(2))

	btn_continue_observe.pressed.connect(func() -> void:
		extinction_modal.visible = false
		continue_after_extinction.emit()
	)
	btn_restart_world.pressed.connect(func() -> void:
		extinction_modal.visible = false
		_extinction_shown = false
		restart_world.emit()
	)

func reset_for_new_world() -> void:
	_extinction_shown = false
	extinction_modal.visible = false

func show_toast(msg: String) -> void:
	toast_label.text = msg
	toast_panel.modulate.a = 1.0
	toast_panel.visible = true
	_toast_timer = 2.6

func _process(delta: float) -> void:
	if _toast_timer > 0.0:
		_toast_timer -= delta
		if _toast_timer <= 0.0:
			toast_panel.visible = false
			toast_panel.modulate.a = 1.0
		elif _toast_timer < 0.4:
			toast_panel.modulate.a = _toast_timer / 0.4

func update_stats(stats: Dictionary, active_speed: int, active_power: int, active_overlay: int) -> void:
	var yr: int = int(stats.get("year", 1))
	var term: String = stats.get("solar_term_name", "立春")
	var pop: int = int(stats.get("alive_humans", 0))
	var tribes: int = int(stats.get("alive_tribes", 0))
	var max_gen: int = int(stats.get("max_generation", 0))
	var herbs: int = int(stats.get("alive_herbivores", 0))
	var preds: int = int(stats.get("alive_predators", 0))
	var yao: int = int(stats.get("alive_ancient_yao", 0))

	year_label.text = "大荒 %d 年 · %s" % [yr, term]
	pop_label.text = "人族 %d (%d氏)" % [pop, tribes]
	gen_label.text = "最高第 %d 代" % max_gen
	beast_label.text = "灵兽 %d · 凶兽 %d (老妖 %d)" % [herbs, preds, yao]

	var ess: float = float(stats.get("heaven_essence", 0.0))
	var max_ess: float = float(stats.get("max_essence", 300.0))
	essence_bar.max_value = max_ess
	essence_bar.value = ess
	essence_label.text = "天道本源 %.0f/%.0f" % [ess, max_ess]

	btn_pause.button_pressed = (active_speed == 0)
	btn_1x.button_pressed = (active_speed == 1)
	btn_10x.button_pressed = (active_speed == 10)
	btn_50x.button_pressed = (active_speed == 50)

	btn_ov_combined.button_pressed = (active_overlay == 0)
	btn_ov_qi.button_pressed = (active_overlay == 1)
	btn_ov_blight.button_pressed = (active_overlay == 2)
	btn_ov_food.button_pressed = (active_overlay == 3)
	btn_ov_meat.button_pressed = (active_overlay == 4)
	btn_ov_off.button_pressed = (active_overlay == -1)

	_update_power_slot(btn_gather_qi, cost_gather_qi, 0, active_power, ess, int(stats.get("cd_gather_qi", 0)))
	_update_power_slot(btn_thunder, cost_thunder, 1, active_power, ess, int(stats.get("cd_thunder", 0)))
	_update_power_slot(btn_enlighten, cost_enlighten, 2, active_power, ess, int(stats.get("cd_enlighten", 0)))

	if stats.get("extinction_triggered", false) and not _extinction_shown:
		_extinction_shown = true
		extinction_summary.text = (
			"人族薪火已尽于大荒第 %d 年。\n" % yr
			+ "本纪元累计立族 %d 氏，血脉最高传至第 %d 代，共诛灭传世老妖 %d 头。\n" % [
				int(stats.get("total_tribes_founded", 0)),
				max_gen,
				int(stats.get("ancient_yao_slain_count", 0))
			]
			+ "你可选择继续观演无主洪荒异兽生态，或消耗记忆重辟新纪元。"
		)
		extinction_modal.visible = true

func _update_power_slot(btn: TextureButton, cost_lbl: Label, power_id: int, active_power: int, essence: float, cd_ticks: int) -> void:
	var cost: float = POWER_COSTS[power_id]
	var armed: bool = (active_power == power_id)
	var affordable: bool = (essence >= cost) and (cd_ticks == 0)

	btn.button_pressed = armed
	btn.pivot_offset = btn.size * 0.5
	btn.scale = Vector2(1.08, 1.08) if armed else Vector2.ONE

	if armed:
		btn.modulate = Color(1.22, 1.15, 0.92, 1.0)
	elif not affordable:
		btn.modulate = Color(0.55, 0.55, 0.58, 0.85)
	else:
		btn.modulate = Color.WHITE

	if cd_ticks > 0:
		cost_lbl.text = "冷却 %ds" % ceili(cd_ticks / 10.0)
		cost_lbl.add_theme_color_override("font_color", InkLuxuryTheme.SMOKE_GRAY)
	elif essence < cost:
		cost_lbl.text = "%.0f 本源" % cost
		cost_lbl.add_theme_color_override("font_color", InkLuxuryTheme.CINNABAR_RED)
	else:
		cost_lbl.text = "%.0f 本源" % cost
		cost_lbl.add_theme_color_override("font_color", InkLuxuryTheme.BRUSHED_GOLD)

func update_pcg_tile_readout(info: Dictionary) -> void:
	if _sandbox_tile_label == null:
		return
	if not info.get("valid", false):
		_sandbox_tile_label.text = "点击地图查看格子生态与资源"
		return
	_sandbox_tile_label.text = (
		"(%d,%d) %s | 聚落:%s\n" % [
			int(info.get("tx", 0)),
			int(info.get("ty", 0)),
			str(info.get("biome_name", "")),
			str(info.get("settlement_name", "无")),
		]
		+ "草:%.1f 肉:%.1f | 灵:%.0f 煞:%.0f" % [
			float(info.get("herb_food", 0.0)),
			float(info.get("meat_food", 0.0)),
			float(info.get("qi", 0.0)),
			float(info.get("blight", 0.0)),
		]
	)

func _build_map_sandbox_dock() -> void:
	_sandbox_panel = PanelContainer.new()
	_sandbox_panel.anchor_left = 0.0
	_sandbox_panel.anchor_top = 0.0
	_sandbox_panel.offset_left = 14.0
	_sandbox_panel.offset_top = 64.0
	_sandbox_panel.offset_right = 232.0
	_sandbox_panel.add_theme_stylebox_override("panel", InkLuxuryTheme.make_panel_style(14.0, 10.0))
	add_child(_sandbox_panel)

	var root_box := VBoxContainer.new()
	root_box.add_theme_constant_override("separation", 6)
	_sandbox_panel.add_child(root_box)

	var header := HBoxContainer.new()
	root_box.add_child(header)
	var title := Label.new()
	title.text = "地图演化沙盒栏"
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	title.add_theme_color_override("font_color", InkLuxuryTheme.BRUSHED_GOLD)
	title.add_theme_font_size_override("font_size", 14)
	header.add_child(title)

	var btn_toggle := Button.new()
	btn_toggle.text = "展开"
	InkLuxuryTheme.apply_ink_button(btn_toggle, 8.0, 2.0)
	header.add_child(btn_toggle)

	_sandbox_body = VBoxContainer.new()
	_sandbox_body.visible = false
	_sandbox_body.add_theme_constant_override("separation", 4)
	root_box.add_child(_sandbox_body)

	btn_toggle.pressed.connect(func() -> void:
		_sandbox_body.visible = not _sandbox_body.visible
		btn_toggle.text = "收起" if _sandbox_body.visible else "展开"
	)

	_sandbox_tile_label = Label.new()
	_sandbox_tile_label.text = "点击地图查看格子生态与资源"
	_sandbox_tile_label.add_theme_color_override("font_color", InkLuxuryTheme.XUAN_PAPER)
	_sandbox_tile_label.add_theme_font_size_override("font_size", 11)
	_sandbox_body.add_child(_sandbox_tile_label)

	var tools := [
		[0, "探查格子"],
		[1, "建小聚落"],
		[2, "升大聚落"],
		[3, "部落灭绝(破败)"],
		[4, "人兽采食踩踏"],
		[5, "人类伐木开垦"],
		[6, "天道聚灵成脉"],
		[7, "天道天雷净煞"],
		[8, "灾异·煞潮喷发"],
		[9, "灾异·赤地大旱"],
		[10, "灾异·洪泽漫溢"],
		[11, "灾异·山崩地裂"],
	]
	_sandbox_buttons.clear()
	for entry in tools:
		var tid: int = entry[0]
		var b := Button.new()
		b.text = entry[1]
		b.toggle_mode = true
		b.button_pressed = (tid == _active_map_tool)
		InkLuxuryTheme.apply_ink_button(b, 8.0, 3.0)
		b.pressed.connect(func() -> void:
			_active_map_tool = tid
			for idx in range(_sandbox_buttons.size()):
				_sandbox_buttons[idx].button_pressed = (idx == tid)
			map_tool_selected.emit(tid)
		)
		_sandbox_body.add_child(b)
		_sandbox_buttons.append(b)

	var btn_reseed := Button.new()
	btn_reseed.text = "重随 PCG 新地图"
	InkLuxuryTheme.apply_ink_button(btn_reseed, 8.0, 4.0)
	btn_reseed.pressed.connect(func() -> void: reseed_map_requested.emit())
	_sandbox_body.add_child(btn_reseed)
