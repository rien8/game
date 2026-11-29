extends PanelContainer
class_name ChroniclePanel

signal jump_to_tile(tile_x: float, tile_y: float)

const MAX_ENTRIES := 120
const SEAL_TEXTURE := preload("res://assets/ui/deco_cinnabar_seal.png")

@onready var log_scroll: ScrollContainer = %LogScroll
@onready var log_list: VBoxContainer = %LogList

var _row_normal_style: StyleBoxFlat
var _row_hover_style: StyleBoxFlat

func _ready() -> void:
	add_theme_stylebox_override("panel", InkLuxuryTheme.make_panel_style(16.0, 16.0))

	_row_normal_style = StyleBoxFlat.new()
	_row_normal_style.bg_color = Color(InkLuxuryTheme.MISTY_SLATE.r, InkLuxuryTheme.MISTY_SLATE.g, InkLuxuryTheme.MISTY_SLATE.b, 0.35)
	_row_normal_style.set_corner_radius_all(4)
	_row_normal_style.content_margin_left = 8.0
	_row_normal_style.content_margin_top = 5.0
	_row_normal_style.content_margin_right = 8.0
	_row_normal_style.content_margin_bottom = 5.0

	_row_hover_style = _row_normal_style.duplicate()
	_row_hover_style.bg_color = Color(InkLuxuryTheme.MISTY_SLATE.r, InkLuxuryTheme.MISTY_SLATE.g, InkLuxuryTheme.MISTY_SLATE.b, 0.78)
	_row_hover_style.border_color = Color(InkLuxuryTheme.BRUSHED_GOLD.r, InkLuxuryTheme.BRUSHED_GOLD.g, InkLuxuryTheme.BRUSHED_GOLD.b, 0.65)
	_row_hover_style.set_border_width_all(1)

func clear_logs() -> void:
	for child in log_list.get_children():
		child.queue_free()

func append_events(events: Array) -> void:
	if events.is_empty():
		return
	for ev in events:
		var ev_type: int = int(ev.get("type", 0))
		var tx: int = int(ev.get("tile_x", 64))
		var ty: int = int(ev.get("tile_y", 64))
		var txt: String = ev.get("text", "")
		var is_major: bool = bool(ev.get("is_major", false)) or (ev_type in [1, 3, 4, 5, 7, 9, 10])
		_add_entry_row(txt, ev_type, tx, ty, is_major)

	while log_list.get_child_count() > MAX_ENTRIES:
		var oldest := log_list.get_child(0)
		log_list.remove_child(oldest)
		oldest.queue_free()

	call_deferred("_scroll_to_bottom")

func _scroll_to_bottom() -> void:
	if is_inside_tree():
		var vbar := log_scroll.get_v_scroll_bar()
		if vbar != null:
			log_scroll.scroll_vertical = int(vbar.max_value)

func _add_entry_row(txt: String, ev_type: int, tx: int, ty: int, is_major: bool) -> void:
	var row := PanelContainer.new()
	row.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	row.mouse_filter = Control.MOUSE_FILTER_STOP
	row.mouse_default_cursor_shape = Control.CURSOR_POINTING_HAND
	row.add_theme_stylebox_override("panel", _row_normal_style)

	var hbox := HBoxContainer.new()
	hbox.mouse_filter = Control.MOUSE_FILTER_IGNORE
	hbox.add_theme_constant_override("separation", 6)
	row.add_child(hbox)

	var seal_rect: TextureRect = null
	if is_major:
		seal_rect = TextureRect.new()
		seal_rect.texture = SEAL_TEXTURE
		seal_rect.custom_minimum_size = Vector2(20, 20)
		seal_rect.size_flags_vertical = Control.SIZE_SHRINK_BEGIN
		seal_rect.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
		seal_rect.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
		seal_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
		seal_rect.pivot_offset = Vector2(10, 10)
		seal_rect.modulate.a = 0.0
		seal_rect.scale = Vector2(0.6, 0.6)
		hbox.add_child(seal_rect)

	var lbl := Label.new()
	lbl.text = txt
	lbl.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	lbl.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	lbl.mouse_filter = Control.MOUSE_FILTER_IGNORE
	lbl.add_theme_font_size_override("font_size", 12)
	lbl.add_theme_color_override("font_color", _color_for_event(ev_type))
	hbox.add_child(lbl)

	row.mouse_entered.connect(func() -> void:
		row.add_theme_stylebox_override("panel", _row_hover_style)
	)
	row.mouse_exited.connect(func() -> void:
		row.add_theme_stylebox_override("panel", _row_normal_style)
	)
	row.gui_input.connect(func(event: InputEvent) -> void:
		if event is InputEventMouseButton:
			var mb := event as InputEventMouseButton
			if mb.pressed and mb.button_index == MOUSE_BUTTON_LEFT:
				jump_to_tile.emit(float(tx) + 0.5, float(ty) + 0.5)
	)

	log_list.add_child(row)

	if seal_rect != null:
		var tw := create_tween()
		tw.set_parallel(true)
		tw.tween_property(seal_rect, "modulate:a", 1.0, 0.2)
		tw.tween_property(seal_rect, "scale", Vector2.ONE, 0.2)

func _color_for_event(ev_type: int) -> Color:
	match ev_type:
		0: return InkLuxuryTheme.JADE_SPIRIT
		1: return InkLuxuryTheme.BRUSHED_GOLD
		2: return InkLuxuryTheme.XUAN_PAPER
		3: return Color("#E5C784")
		4: return InkLuxuryTheme.CINNABAR_RED
		5: return Color("#E05A47")
		6: return InkLuxuryTheme.CINNABAR_RED
		7: return InkLuxuryTheme.BRUSHED_GOLD
		8: return InkLuxuryTheme.SMOKE_GRAY
		9, 10: return InkLuxuryTheme.CINNABAR_RED
	return InkLuxuryTheme.XUAN_PAPER
