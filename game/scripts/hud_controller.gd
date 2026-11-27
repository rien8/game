extends Control
class_name HudController

signal speed_selected(speed_mult: int)
signal power_selected(power_id: int)
signal overlay_selected(mode: int)
signal continue_after_extinction()
signal restart_world()

@onready var stats_label: Label = %StatsLabel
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
@onready var btn_ov_off: Button = %BtnOvOff

@onready var btn_gather_qi: Button = %BtnGatherQi
@onready var btn_thunder: Button = %BtnThunder
@onready var btn_enlighten: Button = %BtnEnlighten

@onready var extinction_modal: PanelContainer = %ExtinctionModal
@onready var extinction_summary: Label = %ExtinctionSummary
@onready var btn_continue_observe: Button = %BtnContinueObserve
@onready var btn_restart_world: Button = %BtnRestartWorld

var _toast_timer: float = 0.0
var _extinction_shown: bool = false

func _ready() -> void:
	toast_label.visible = false
	extinction_modal.visible = false

	btn_pause.pressed.connect(func() -> void: speed_selected.emit(0))
	btn_1x.pressed.connect(func() -> void: speed_selected.emit(1))
	btn_10x.pressed.connect(func() -> void: speed_selected.emit(10))
	btn_50x.pressed.connect(func() -> void: speed_selected.emit(50))

	btn_ov_combined.pressed.connect(func() -> void: overlay_selected.emit(0))
	btn_ov_qi.pressed.connect(func() -> void: overlay_selected.emit(1))
	btn_ov_blight.pressed.connect(func() -> void: overlay_selected.emit(2))
	btn_ov_food.pressed.connect(func() -> void: overlay_selected.emit(3))
	btn_ov_off.pressed.connect(func() -> void: overlay_selected.emit(-1))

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
	toast_label.visible = true
	_toast_timer = 2.6

func _process(delta: float) -> void:
	if _toast_timer > 0.0:
		_toast_timer -= delta
		if _toast_timer <= 0.0:
			toast_label.visible = false

func update_stats(stats: Dictionary, active_speed: int, active_power: int, active_overlay: int) -> void:
	var yr: int = int(stats.get("year", 1))
	var term: String = stats.get("solar_term_name", "立春")
	var pop: int = int(stats.get("alive_humans", 0))
	var tribes: int = int(stats.get("alive_tribes", 0))
	var max_gen: int = int(stats.get("max_generation", 0))
	var herbs: int = int(stats.get("alive_herbivores", 0))
	var preds: int = int(stats.get("alive_predators", 0))
	var yao: int = int(stats.get("alive_ancient_yao", 0))

	stats_label.text = "大荒 %d 年·%s | 人族 %d (%d氏) | 最高第 %d 代 | 灵兽 %d · 凶兽 %d (老妖 %d)" % [
		yr, term, pop, tribes, max_gen, herbs, preds, yao
	]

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
	btn_ov_off.button_pressed = (active_overlay == -1)

	btn_gather_qi.button_pressed = (active_power == 0)
	btn_thunder.button_pressed = (active_power == 1)
	btn_enlighten.button_pressed = (active_power == 2)

	var cd_q: int = int(stats.get("cd_gather_qi", 0))
	var cd_w: int = int(stats.get("cd_thunder", 0))
	var cd_e: int = int(stats.get("cd_enlighten", 0))
	btn_gather_qi.text = "[Q] 聚灵 (30)" if cd_q == 0 else "[Q] 聚灵 (%ds)" % ceili(cd_q / 10.0)
	btn_thunder.text = "[W] 天雷 (45)" if cd_w == 0 else "[W] 天雷 (%ds)" % ceili(cd_w / 10.0)
	btn_enlighten.text = "[E] 启迪 (60)" if cd_e == 0 else "[E] 启迪 (%ds)" % ceili(cd_e / 10.0)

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
