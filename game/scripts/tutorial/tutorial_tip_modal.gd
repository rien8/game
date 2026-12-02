extends Control
## Just-in-Time 与关键机制水墨说明卡：按 pause_world 自动暂停并恢复倍速。

const InkTheme := preload("res://scripts/ui_theme.gd")
const Glossary := preload("res://scripts/tutorial/glossary_data.gd")

const GOLD := InkTheme.BRUSHED_GOLD
const PAPER := InkTheme.XUAN_PAPER
const SMOKE := InkTheme.SMOKE_GRAY
const JADE := InkTheme.JADE_SPIRIT

var _manager = null
var _queue: Array = []
var _current: Dictionary = {}
var _current_event: Dictionary = {}
var _is_showing := false
var _paused_by_modal := false

@onready var _backdrop: ColorRect = $Backdrop
@onready var _card: PanelContainer = $Center/Card
@onready var _title_label: Label = $Center/Card/Margin/VBox/TitleLabel
@onready var _divider: TextureRect = $Center/Card/Margin/VBox/Divider
@onready var _body_rich: RichTextLabel = $Center/Card/Margin/VBox/BodyRich
@onready var _glossary_box: PanelContainer = $Center/Card/Margin/VBox/GlossaryBox
@onready var _glossary_label: Label = $Center/Card/Margin/VBox/GlossaryBox/GlossaryLabel
@onready var _inspect_btn: Button = $Center/Card/Margin/VBox/Buttons/InspectButton
@onready var _ack_btn: Button = $Center/Card/Margin/VBox/Buttons/AckButton


func _ready() -> void:
	visible = false
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_backdrop.mouse_filter = Control.MOUSE_FILTER_IGNORE

	_card.add_theme_stylebox_override("panel", InkTheme.make_panel_style(22.0, 18.0))
	_glossary_box.add_theme_stylebox_override("panel", InkTheme.make_toast_style())
	InkTheme.apply_ink_button(_inspect_btn, 14.0, 6.0)
	InkTheme.apply_ink_button(_ack_btn, 18.0, 6.0)

	_title_label.add_theme_color_override("font_color", GOLD)
	_body_rich.add_theme_color_override("default_color", PAPER)
	_glossary_label.add_theme_color_override("font_color", GOLD)
	_divider.texture = load("res://assets/ui/deco_gold_divider.png") as Texture2D

	_glossary_box.visible = false
	_body_rich.meta_hover_started.connect(_on_meta_hover_started)
	_body_rich.meta_hover_ended.connect(_on_meta_hover_ended)
	_inspect_btn.pressed.connect(_on_inspect_pressed)
	_ack_btn.pressed.connect(dismiss_current)

	_manager = get_node_or_null("/root/TutorialManager")
	if _manager != null:
		_manager.jit_tip_requested.connect(enqueue_tip)


func _exit_tree() -> void:
	if _paused_by_modal and _manager != null:
		_manager.resume_after_tip()
		_paused_by_modal = false
	if _manager != null:
		_manager.hide_hover_tooltip()
		if _manager.jit_tip_requested.is_connected(enqueue_tip):
			_manager.jit_tip_requested.disconnect(enqueue_tip)


func enqueue_tip(tip_data: Dictionary, event_info: Dictionary = {}) -> void:
	_queue.append({"tip": tip_data.duplicate(true), "event": event_info.duplicate(true)})
	if not _is_showing:
		_show_next()


func _show_next() -> void:
	if _queue.is_empty():
		_is_showing = false
		visible = false
		mouse_filter = Control.MOUSE_FILTER_IGNORE
		_backdrop.mouse_filter = Control.MOUSE_FILTER_IGNORE
		return

	var entry: Dictionary = _queue.pop_front()
	_current = entry.get("tip", {})
	_current_event = entry.get("event", {})
	_is_showing = true
	visible = true

	var pause_world := bool(_current.get("pause_world", false))
	if pause_world:
		_backdrop.visible = true
		_backdrop.color = Color(0.04, 0.05, 0.06, 0.48)
		_backdrop.mouse_filter = Control.MOUSE_FILTER_STOP
		mouse_filter = Control.MOUSE_FILTER_STOP
		if _manager != null and not _paused_by_modal:
			_paused_by_modal = true
			_manager.pause_for_tip()
	else:
		_backdrop.visible = false
		_backdrop.mouse_filter = Control.MOUSE_FILTER_IGNORE
		mouse_filter = Control.MOUSE_FILTER_IGNORE

	_title_label.text = String(_current.get("title", "大荒提示"))
	_body_rich.text = Glossary.decorate_bbcode(String(_current.get("body", "")))
	_glossary_box.visible = false

	var has_locate := bool(_current.get("focus_camera_on_event", false)) \
		or not String(_current.get("ui_target_key", "")).is_empty()
	_inspect_btn.visible = has_locate


func dismiss_current() -> void:
	if not _is_showing:
		return
	if _manager != null:
		_manager.hide_hover_tooltip()
	if _paused_by_modal and _manager != null:
		_paused_by_modal = false
		_manager.resume_after_tip()
	_current.clear()
	_current_event.clear()
	_show_next()


func is_modal_open() -> bool:
	return _is_showing


func _on_inspect_pressed() -> void:
	if _manager != null:
		if bool(_current.get("focus_camera_on_event", false)):
			if _current_event.has("pos_x") and _current_event.has("pos_y"):
				_manager.focus_world_requested.emit(
					float(_current_event.get("pos_x", 0)),
					float(_current_event.get("pos_y", 0))
				)
			elif _current_event.has("x") and _current_event.has("y"):
				_manager.focus_world_requested.emit(
					float(_current_event.get("x", 0)),
					float(_current_event.get("y", 0))
				)
			else:
				_manager.request_focus_on_current_target()
		else:
			var target_key := String(_current.get("ui_target_key", ""))
			if not target_key.is_empty():
				_manager.highlight_target_changed.emit(target_key, _manager.get_target_control(target_key))
	dismiss_current()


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
		_glossary_label.text = def
		_glossary_box.visible = true


func _on_meta_hover_ended(_meta: Variant) -> void:
	if _manager != null and _manager.has_method("hide_hover_tooltip"):
		_manager.hide_hover_tooltip()
	_glossary_box.visible = false
