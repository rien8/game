extends PanelContainer
## 「部族要务」可折叠悬浮清单：每次仅展示当前 1 条主线要务，完成时播放朱砂印章盖章动效。

const InkTheme := preload("res://scripts/ui_theme.gd")
const Glossary := preload("res://scripts/tutorial/glossary_data.gd")

const GOLD := InkTheme.BRUSHED_GOLD
const PAPER := InkTheme.XUAN_PAPER
const SMOKE := InkTheme.SMOKE_GRAY
const JADE := InkTheme.JADE_SPIRIT
const CINNABAR := InkTheme.CINNABAR_RED
const INK := InkTheme.OBSIDIAN_INK

@export var stamp_hold_seconds: float = 1.2

var _collapsed := false
var _stamping := false
var _stamp_tween: Tween = null
var _manager = null

@onready var _header_title: Label = $Margin/VBox/Header/TitleLabel
@onready var _toggle_btn: Button = $Margin/VBox/Header/ToggleButton
@onready var _divider: TextureRect = $Margin/VBox/Divider
@onready var _body: VBoxContainer = $Margin/VBox/Body
@onready var _step_title: Label = $Margin/VBox/Body/StepTitleLabel
@onready var _objective_rich: RichTextLabel = $Margin/VBox/Body/ObjectiveRich
@onready var _reward_label: Label = $Margin/VBox/Body/RewardLabel
@onready var _glossary_hint: Label = $Margin/VBox/Body/GlossaryHintLabel
@onready var _action_row: HBoxContainer = $Margin/VBox/Body/ActionRow
@onready var _locate_btn: Button = $Margin/VBox/Body/ActionRow/LocateButton
@onready var _debug_hint: Label = $Margin/VBox/Body/ActionRow/DebugHintLabel
@onready var _seal_rect: TextureRect = $SealOverlay/SealRect


func _ready() -> void:
	add_theme_stylebox_override("panel", InkTheme.make_panel_style(16.0, 12.0))
	InkTheme.apply_ink_button(_toggle_btn, 8.0, 2.0)
	InkTheme.apply_ink_button(_locate_btn, 10.0, 4.0)

	_header_title.add_theme_color_override("font_color", GOLD)
	_step_title.add_theme_color_override("font_color", PAPER)
	_reward_label.add_theme_color_override("font_color", JADE)
	_glossary_hint.add_theme_color_override("font_color", GOLD)
	_debug_hint.add_theme_color_override("font_color", SMOKE)
	_objective_rich.add_theme_color_override("default_color", PAPER)

	_divider.texture = load("res://assets/ui/deco_gold_divider.png") as Texture2D
	_seal_rect.texture = load("res://assets/ui/deco_cinnabar_seal.png") as Texture2D
	_seal_rect.visible = false
	_seal_rect.modulate = Color(1.0, 1.0, 1.0, 0.0)

	_glossary_hint.visible = false
	_objective_rich.meta_hover_started.connect(_on_meta_hover_started)
	_objective_rich.meta_hover_ended.connect(_on_meta_hover_ended)
	_toggle_btn.pressed.connect(_on_toggle_pressed)
	_locate_btn.pressed.connect(_on_locate_pressed)

	_manager = get_node_or_null("/root/TutorialManager")
	if _manager != null:
		_manager.state_changed.connect(_refresh)
		_manager.step_completed.connect(_on_step_completed)
	_refresh()


func _exit_tree() -> void:
	if _stamp_tween != null and _stamp_tween.is_valid():
		_stamp_tween.kill()
		_stamp_tween = null
	if _manager != null:
		_manager.hide_hover_tooltip()
		if _manager.state_changed.is_connected(_refresh):
			_manager.state_changed.disconnect(_refresh)
		if _manager.step_completed.is_connected(_on_step_completed):
			_manager.step_completed.disconnect(_on_step_completed)


func _refresh() -> void:
	if _manager == null:
		visible = false
		return
	if _stamping:
		return
	if not _manager.is_active():
		visible = false
		return
	var step: Dictionary = _manager.get_current_step()
	if step.is_empty():
		visible = false
		return

	visible = true
	var idx := int(_manager.get_current_step_index()) + 1
	var total := int(_manager.get_total_steps())
	_header_title.text = "部族要务 · %d/%d" % [idx, total]
	_step_title.text = String(step.get("title", ""))
	var objective := String(step.get("objective", ""))
	_objective_rich.text = Glossary.decorate_bbcode(objective)
	_glossary_hint.visible = false
	_glossary_hint.text = ""

	var reward: Dictionary = step.get("reward", {})
	var food := int(reward.get("food", 0))
	var wood := int(reward.get("wood", 0))
	if food > 0 or wood > 0:
		_reward_label.visible = true
		_reward_label.text = "完成赏赐：粮 +%d · 木 +%d" % [food, wood]
	else:
		_reward_label.visible = false

	_body.visible = not _collapsed
	_divider.visible = not _collapsed
	_toggle_btn.text = "展开" if _collapsed else "收起"


func _on_toggle_pressed() -> void:
	_collapsed = not _collapsed
	_refresh()


func _on_locate_pressed() -> void:
	if _manager != null:
		_manager.request_focus_on_current_target()


func _on_meta_hover_started(meta: Variant) -> void:
	var key := String(meta)
	if not key.begins_with("glossary:"):
		return
	var term := key.substr("glossary:".length())
	var def := Glossary.get_definition(term)
	if def.is_empty():
		return
	if _manager != null and _manager.has_method("show_hover_tooltip"):
		_manager.show_hover_tooltip(def)
	else:
		_glossary_hint.text = def
		_glossary_hint.visible = true


func _on_meta_hover_ended(_meta: Variant) -> void:
	if _manager != null and _manager.has_method("hide_hover_tooltip"):
		_manager.hide_hover_tooltip()
	_glossary_hint.visible = false


func _on_step_completed(_step_id: String, _step_data: Dictionary) -> void:
	if not is_inside_tree():
		if _manager != null:
			_manager.confirm_step_transition()
		return
	if _stamp_tween != null and _stamp_tween.is_valid():
		_stamp_tween.kill()
	_stamping = true
	visible = true
	_collapsed = false
	_body.visible = true
	_divider.visible = true

	_seal_rect.visible = true
	_seal_rect.pivot_offset = _seal_rect.size * 0.5
	_seal_rect.scale = Vector2(1.8, 1.8)
	_seal_rect.modulate = Color(1.0, 1.0, 1.0, 0.0)

	_stamp_tween = create_tween()
	_stamp_tween.set_parallel(true)
	_stamp_tween.tween_property(_seal_rect, "scale", Vector2(1.0, 1.0), 0.25)\
		.set_trans(Tween.TRANS_BACK).set_ease(Tween.EASE_OUT)
	_stamp_tween.tween_property(_seal_rect, "modulate:a", 1.0, 0.25)
	_stamp_tween.set_parallel(false)
	_stamp_tween.tween_interval(maxf(0.02, stamp_hold_seconds))
	_stamp_tween.tween_property(_seal_rect, "modulate:a", 0.0, 0.18)
	_stamp_tween.tween_callback(_finish_stamp)


func _finish_stamp() -> void:
	_seal_rect.visible = false
	_stamping = false
	if _manager != null:
		_manager.confirm_step_transition()
	_refresh()
