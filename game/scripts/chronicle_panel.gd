extends PanelContainer
class_name ChroniclePanel

signal jump_to_tile(tile_x: float, tile_y: float)

@onready var log_rtl: RichTextLabel = %ChronicleText

const MAX_LINES := 160
var _lines: PackedStringArray = []

func _ready() -> void:
	log_rtl.bbcode_enabled = true
	log_rtl.meta_clicked.connect(_on_meta_clicked)

func clear_logs() -> void:
	_lines.clear()
	log_rtl.text = ""

func append_events(events: Array) -> void:
	if events.is_empty():
		return
	for ev in events:
		var ev_type: int = int(ev.get("type", 0))
		var tx: int = int(ev.get("tile_x", 64))
		var ty: int = int(ev.get("tile_y", 64))
		var txt: String = ev.get("text", "")
		var col := _color_for_event(ev_type)
		var bb := "[url=%d,%d][color=%s]%s[/color][/url]" % [tx, ty, col, txt]
		_lines.append(bb)
	if _lines.size() > MAX_LINES:
		_lines = _lines.slice(_lines.size() - MAX_LINES)
	log_rtl.text = "\n".join(_lines)

func _color_for_event(ev_type: int) -> String:
	match ev_type:
		0: return "#7bf1a8" # 立族
		1: return "#ffd166" # 技艺觉醒
		2: return "#e5e5e5" # 代际
		3: return "#c77dff" # 天道神迹
		4: return "#9d4edd" # 灾异
		5: return "#ff4d6d" # 老妖出世
		6: return "#ff758f" # 老妖惨案
		7: return "#ffb703" # 诛灭老妖
		8: return "#adb5bd" # 并族
		9, 10: return "#e63946" # 灭绝
	return "#ffffff"

func _on_meta_clicked(meta: Variant) -> void:
	var parts := str(meta).split(",")
	if parts.size() == 2:
		jump_to_tile.emit(float(parts[0]) + 0.5, float(parts[1]) + 0.5)
