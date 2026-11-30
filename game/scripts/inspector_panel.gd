extends PanelContainer
class_name InspectorPanel

signal follow_toggled(enabled: bool)
signal closed()

const PORTRAIT_CHIEFTAIN := preload("res://assets/sprites/portrait_human_chieftain.png")
const PORTRAIT_SHAMANESS := preload("res://assets/sprites/portrait_human_shamaness.png")

@onready var title_label: Label = %InspectorTitle
@onready var subtitle_label: Label = %InspectorSubtitle
@onready var portrait_frame: PanelContainer = %PortraitFrame
@onready var portrait_rect: TextureRect = %InspectorPortrait
@onready var body_label: RichTextLabel = %InspectorBody
@onready var traits_section: VBoxContainer = %TraitsSection
@onready var traits_header: Label = %TraitsHeader
@onready var traits_flow: HFlowContainer = %TraitsFlow
@onready var tech_section: VBoxContainer = %TechSection
@onready var tech_header: Label = %TechHeader
@onready var tech_flow: HFlowContainer = %TechFlow
@onready var follow_check: CheckButton = %FollowToggle
@onready var close_btn: Button = %InspectorCloseBtn

var selected_kind: int = 0
var selected_id: int = 0
var _last_pill_key: String = ""

func _ready() -> void:
	visible = false
	add_theme_stylebox_override("panel", InkLuxuryTheme.make_panel_style(16.0, 16.0))
	portrait_frame.add_theme_stylebox_override("panel", InkLuxuryTheme.make_panel_style(3.0, 3.0))
	InkLuxuryTheme.apply_ink_button(close_btn, 8.0, 2.0)

	follow_check.toggled.connect(func(on: bool) -> void: follow_toggled.emit(on))
	close_btn.pressed.connect(func() -> void:
		clear_selection()
		closed.emit()
	)

func set_target(kind: int, id: int) -> void:
	selected_kind = kind
	selected_id = id
	_last_pill_key = ""
	visible = (kind != 0 and id > 0)
	if not visible:
		follow_check.button_pressed = false

func clear_selection() -> void:
	selected_kind = 0
	selected_id = 0
	_last_pill_key = ""
	visible = false
	follow_check.button_pressed = false

func refresh(bridge: WorldBridge) -> Dictionary:
	if not visible or bridge == null or selected_kind == 0 or selected_id <= 0:
		return {}
	var d: Dictionary = bridge.get_entity_detail(selected_kind, selected_id)
	if not d.get("alive", false):
		portrait_frame.visible = false
		title_label.text = "【已逝 / 覆灭】"
		subtitle_label.text = "生灭无常"
		body_label.text = "[color=#9BA0A6]所察生灵已归于大荒尘土。[/color]"
		traits_section.visible = false
		tech_section.visible = false
		follow_check.button_pressed = false
		return d

	if selected_kind == 1:
		portrait_rect.texture = PORTRAIT_SHAMANESS if str(d.get("sex", "")) == "女" else PORTRAIT_CHIEFTAIN
		portrait_frame.visible = true
		title_label.text = "%s（%s）" % [d.get("name", ""), d.get("sex", "")]
		subtitle_label.text = "%s · %s · 第 %d 代" % [d.get("tribe_name", ""), d.get("totem_name", ""), d.get("generation", 1)]
		body_label.text = (
			"[color=#9BA0A6]寿元：[/color][color=#F0EBE1]%d / %d 岁[/color]\n" % [d.get("age_years", 0), d.get("max_age_years", 60)]
			+ "[color=#9BA0A6]气血：[/color][color=#F0EBE1]%.0f / %.0f[/color]\n" % [d.get("hp", 0.0), d.get("max_hp", 100.0)]
			+ "[color=#9BA0A6]饱腹：[/color][color=#F0EBE1]%.0f / 100[/color]\n" % d.get("hunger", 0.0)
			+ "[color=#9BA0A6]行止：[/color][color=#F0EBE1]%s[/color]" % d.get("state_name", "")
		)
		var traits_str: String = str(d.get("traits_text", ""))
		_update_pills_if_needed("1:%d:%s" % [selected_id, traits_str], traits_section, traits_flow, traits_header, "血脉特质", traits_str, InkLuxuryTheme.JADE_SPIRIT, true, "凡胎")
		tech_section.visible = false

	elif selected_kind == 2:
		portrait_frame.visible = false
		var is_yao: bool = d.get("is_ancient_yao", false)
		var sp_type: String = str(d.get("species_type", ""))
		title_label.text = d.get("name", "")
		subtitle_label.text = sp_type
		body_label.text = (
			"[color=#9BA0A6]岁数：[/color][color=#F0EBE1]%d / %d 岁[/color]\n" % [d.get("age_years", 0), d.get("max_age_years", 300)]
			+ "[color=#9BA0A6]气血：[/color][color=#F0EBE1]%.0f / %.0f[/color]\n" % [d.get("hp", 0.0), d.get("max_hp", 100.0)]
			+ "[color=#9BA0A6]饱腹：[/color][color=#F0EBE1]%.0f / 100[/color]\n" % d.get("hunger", 0.0)
			+ "[color=#9BA0A6]嗜杀：[/color][color=#C84B31]累计吞噬人族 %d 口[/color]\n" % d.get("kills", 0)
			+ "[color=#9BA0A6]行止：[/color][color=#F0EBE1]%s[/color]" % d.get("state_name", "")
		)
		var pill_accent: Color = InkLuxuryTheme.CINNABAR_RED if is_yao else InkLuxuryTheme.JADE_SPIRIT
		_update_pills_if_needed("2:%d:%s" % [selected_id, sp_type], traits_section, traits_flow, traits_header, "异兽品阶", "[" + sp_type + "]", pill_accent, true, sp_type)
		tech_section.visible = false

	elif selected_kind == 3:
		portrait_rect.texture = PORTRAIT_CHIEFTAIN
		portrait_frame.visible = true
		title_label.text = "%s" % d.get("name", "")
		subtitle_label.text = "图腾聚落 · %s" % d.get("totem_name", "")
		body_label.text = (
			"[color=#9BA0A6]丁口：[/color][color=#F0EBE1]%d 人[/color] [color=#9BA0A6]（男 %d / 女 %d）[/color]\n" % [d.get("member_count", 0), d.get("male_count", 0), d.get("female_count", 0)]
			+ "[color=#9BA0A6]天赐：[/color][color=#4EA88F]余 %d 名高变异新生儿[/color]" % d.get("blessed_births_left", 0)
		)
		traits_section.visible = false
		var tech_str: String = str(d.get("tech_text", ""))
		_update_pills_if_needed("3:%d:%s" % [selected_id, tech_str], tech_section, tech_flow, tech_header, "传承技艺", tech_str, InkLuxuryTheme.BRUSHED_GOLD, false, "尚无技艺")

	return d

func _update_pills_if_needed(key: String, section: VBoxContainer, flow: HFlowContainer, header: Label, header_text: String, raw_text: String, accent: Color, filled: bool, fallback_label: String) -> void:
	section.visible = true
	header.text = header_text
	if _last_pill_key == key:
		return
	_last_pill_key = key

	for child in flow.get_children():
		child.queue_free()

	var tags := _parse_bracket_tags(raw_text)
	if tags.is_empty():
		flow.add_child(InkLuxuryTheme.make_pill_label(fallback_label, InkLuxuryTheme.SMOKE_GRAY, false))
	else:
		for t in tags:
			flow.add_child(InkLuxuryTheme.make_pill_label(t, accent, filled))

func _parse_bracket_tags(raw: String) -> PackedStringArray:
	var out := PackedStringArray()
	var idx := 0
	while true:
		var start := raw.find("[", idx)
		if start == -1:
			break
		var finish := raw.find("]", start + 1)
		if finish == -1:
			break
		var tag := raw.substr(start + 1, finish - start - 1).strip_edges()
		if not tag.is_empty():
			out.append(tag)
		idx = finish + 1
	return out
