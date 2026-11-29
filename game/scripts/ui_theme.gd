class_name InkLuxuryTheme
extends RefCounted

const OBSIDIAN_INK := Color("#121417")
const MISTY_SLATE := Color("#1E2328")
const BRUSHED_GOLD := Color("#D4B475")
const XUAN_PAPER := Color("#F0EBE1")
const SMOKE_GRAY := Color("#9BA0A6")
const JADE_SPIRIT := Color("#4EA88F")
const CINNABAR_RED := Color("#C84B31")

const TEX_PANEL_PATH := "res://assets/ui/panel_nine_slice_ink.png"
const TEX_TOPBAR_PATH := "res://assets/ui/bar_top_hud.png"
const TEX_BTN_NORMAL_PATH := "res://assets/ui/btn_ink_normal.png"
const TEX_BTN_ACTIVE_PATH := "res://assets/ui/btn_ink_active.png"

static func make_panel_style(pad_x: float = 18.0, pad_y: float = 18.0) -> StyleBoxTexture:
	var sb := StyleBoxTexture.new()
	sb.texture = load(TEX_PANEL_PATH) as Texture2D
	sb.texture_margin_left = 36.0
	sb.texture_margin_top = 36.0
	sb.texture_margin_right = 36.0
	sb.texture_margin_bottom = 36.0
	sb.content_margin_left = pad_x
	sb.content_margin_top = pad_y
	sb.content_margin_right = pad_x
	sb.content_margin_bottom = pad_y
	sb.modulate_color = Color(1.0, 1.0, 1.0, 0.90)
	return sb

static func make_topbar_style() -> StyleBoxTexture:
	var sb := StyleBoxTexture.new()
	sb.texture = load(TEX_TOPBAR_PATH) as Texture2D
	sb.texture_margin_left = 40.0
	sb.texture_margin_top = 8.0
	sb.texture_margin_right = 40.0
	sb.texture_margin_bottom = 8.0
	sb.content_margin_left = 20.0
	sb.content_margin_top = 6.0
	sb.content_margin_right = 20.0
	sb.content_margin_bottom = 6.0
	sb.modulate_color = Color(1.0, 1.0, 1.0, 0.92)
	return sb

static func _make_btn_tex_style(tex_path: String, pad_x: float, pad_y: float) -> StyleBoxTexture:
	var sb := StyleBoxTexture.new()
	sb.texture = load(tex_path) as Texture2D
	sb.texture_margin_left = 24.0
	sb.texture_margin_top = 10.0
	sb.texture_margin_right = 24.0
	sb.texture_margin_bottom = 10.0
	sb.content_margin_left = pad_x
	sb.content_margin_top = pad_y
	sb.content_margin_right = pad_x
	sb.content_margin_bottom = pad_y
	return sb

static func apply_ink_button(btn: Button, pad_x: float = 12.0, pad_y: float = 4.0) -> void:
	if btn == null:
		return
	var normal_sb := _make_btn_tex_style(TEX_BTN_NORMAL_PATH, pad_x, pad_y)
	var active_sb := _make_btn_tex_style(TEX_BTN_ACTIVE_PATH, pad_x, pad_y)
	var disabled_sb := _make_btn_tex_style(TEX_BTN_NORMAL_PATH, pad_x, pad_y)
	disabled_sb.modulate_color = Color(0.65, 0.65, 0.65, 0.65)

	btn.add_theme_stylebox_override("normal", normal_sb)
	btn.add_theme_stylebox_override("hover", active_sb)
	btn.add_theme_stylebox_override("pressed", active_sb)
	btn.add_theme_stylebox_override("hover_pressed", active_sb)
	btn.add_theme_stylebox_override("focus", active_sb)
	btn.add_theme_stylebox_override("disabled", disabled_sb)

	btn.add_theme_color_override("font_color", XUAN_PAPER)
	btn.add_theme_color_override("font_hover_color", BRUSHED_GOLD)
	btn.add_theme_color_override("font_pressed_color", BRUSHED_GOLD)
	btn.add_theme_color_override("font_hover_pressed_color", BRUSHED_GOLD)
	btn.add_theme_color_override("font_focus_color", BRUSHED_GOLD)

static func apply_essence_bar(bar: ProgressBar) -> void:
	if bar == null:
		return
	var bg := StyleBoxFlat.new()
	bg.bg_color = Color(OBSIDIAN_INK.r, OBSIDIAN_INK.g, OBSIDIAN_INK.b, 0.88)
	bg.border_color = BRUSHED_GOLD
	bg.set_border_width_all(1)
	bg.set_corner_radius_all(4)

	var fill := StyleBoxFlat.new()
	fill.bg_color = Color(JADE_SPIRIT.r, JADE_SPIRIT.g, JADE_SPIRIT.b, 0.88)
	fill.set_corner_radius_all(3)

	bar.add_theme_stylebox_override("background", bg)
	bar.add_theme_stylebox_override("fill", fill)

static func make_toast_style() -> StyleBoxFlat:
	var sb := StyleBoxFlat.new()
	sb.bg_color = Color(OBSIDIAN_INK.r, OBSIDIAN_INK.g, OBSIDIAN_INK.b, 0.90)
	sb.border_color = BRUSHED_GOLD
	sb.set_border_width_all(1)
	sb.set_corner_radius_all(6)
	sb.content_margin_left = 18.0
	sb.content_margin_top = 8.0
	sb.content_margin_right = 18.0
	sb.content_margin_bottom = 8.0
	return sb

static func make_pill_label(text: String, accent: Color, filled: bool) -> PanelContainer:
	var pill := PanelContainer.new()
	var sb := StyleBoxFlat.new()
	if filled:
		sb.bg_color = Color(accent.r, accent.g, accent.b, 0.22)
	else:
		sb.bg_color = Color(MISTY_SLATE.r, MISTY_SLATE.g, MISTY_SLATE.b, 0.90)
	sb.border_color = accent
	sb.set_border_width_all(1)
	sb.set_corner_radius_all(10)
	sb.content_margin_left = 10.0
	sb.content_margin_top = 3.0
	sb.content_margin_right = 10.0
	sb.content_margin_bottom = 3.0
	pill.add_theme_stylebox_override("panel", sb)

	var lbl := Label.new()
	lbl.text = text
	lbl.add_theme_font_size_override("font_size", 12)
	lbl.add_theme_color_override("font_color", XUAN_PAPER if not filled else accent.lightened(0.35))
	pill.add_child(lbl)
	return pill
