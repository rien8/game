extends PanelContainer
class_name InspectorPanel

signal follow_toggled(enabled: bool)
signal closed()

@onready var title_label: Label = %InspectorTitle
@onready var body_label: RichTextLabel = %InspectorBody
@onready var follow_check: CheckButton = %FollowToggle
@onready var close_btn: Button = %InspectorCloseBtn

var selected_kind: int = 0
var selected_id: int = 0

func _ready() -> void:
	visible = false
	follow_check.toggled.connect(func(on: bool) -> void: follow_toggled.emit(on))
	close_btn.pressed.connect(func() -> void:
		clear_selection()
		closed.emit()
	)

func set_target(kind: int, id: int) -> void:
	selected_kind = kind
	selected_id = id
	visible = (kind != 0 and id > 0)
	if not visible:
		follow_check.button_pressed = false

func clear_selection() -> void:
	selected_kind = 0
	selected_id = 0
	visible = false
	follow_check.button_pressed = false

func refresh(bridge: WorldBridge) -> Dictionary:
	if not visible or bridge == null or selected_kind == 0 or selected_id <= 0:
		return {}
	var d: Dictionary = bridge.get_entity_detail(selected_kind, selected_id)
	if not d.get("alive", false):
		title_label.text = "【已逝 / 覆灭】"
		body_label.text = "[color=#aaaaaa]所察生灵已归于大荒尘土。[/color]"
		follow_check.button_pressed = false
		return d

	if selected_kind == 1:
		title_label.text = "%s（%s）" % [d.get("name", ""), d.get("sex", "")]
		body_label.text = (
			"[b]氏族[/b]：%s · %s\n" % [d.get("tribe_name", ""), d.get("totem_name", "")]
			+ "[b]代数[/b]：第 %d 代\n" % d.get("generation", 1)
			+ "[b]寿元[/b]：%d 岁 / %d 岁\n" % [d.get("age_years", 0), d.get("max_age_years", 60)]
			+ "[b]气血[/b]：%.0f / %.0f\n" % [d.get("hp", 0.0), d.get("max_hp", 100.0)]
			+ "[b]饱腹[/b]：%.0f / 100\n" % d.get("hunger", 0.0)
			+ "[b]状态[/b]：%s\n" % d.get("state_name", "")
			+ "[b]血脉[/b]：[color=#ffd166]%s[/color]" % d.get("traits_text", "")
		)
	elif selected_kind == 2:
		var is_yao: bool = d.get("is_ancient_yao", false)
		title_label.text = d.get("name", "")
		body_label.text = (
			"[b]品阶[/b]：%s\n" % [("[color=#ff5964]" + d.get("species_type", "") + "[/color]") if is_yao else d.get("species_type", "")]
			+ "[b]岁数[/b]：%d 岁 / %d 岁\n" % [d.get("age_years", 0), d.get("max_age_years", 300)]
			+ "[b]气血[/b]：%.0f / %.0f\n" % [d.get("hp", 0.0), d.get("max_hp", 100.0)]
			+ "[b]饱腹[/b]：%.0f / 100\n" % d.get("hunger", 0.0)
			+ "[b]嗜杀[/b]：累计吞噬人族 %d 口\n" % d.get("kills", 0)
			+ "[b]状态[/b]：%s" % d.get("state_name", "")
		)
	elif selected_kind == 3:
		title_label.text = "%s（图腾聚落）" % d.get("name", "")
		body_label.text = (
			"[b]奉祀[/b]：%s\n" % d.get("totem_name", "")
			+ "[b]丁口[/b]：%d 人（男 %d / 女 %d）\n" % [d.get("member_count", 0), d.get("male_count", 0), d.get("female_count", 0)]
			+ "[b]技艺[/b]：[color=#7bf1a8]%s[/color]\n" % d.get("tech_text", "")
			+ "[b]天赐[/b]：剩余 %d 名高变异新生儿" % d.get("blessed_births_left", 0)
		)
	return d
