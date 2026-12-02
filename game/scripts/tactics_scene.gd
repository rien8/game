extends Control
## P4.5 战棋场景主控制器（HUD + 输入 + 指令回执 + 结算）。
##
## 数据源：P3.2 的 DahuangBattle（沙盒战，Q35 —— 不读写世界状态、不回写战果）。
## 所有指令直接转调桥接方法，GDScript 不复制任何战斗规则：
##   移动 battle.move() / 攻击 battle.attack() / 技能 battle.use_skill() /
##   防御 battle.defend() / 换武器 battle.swap_weapon() / 待机 battle.wait_unit() /
##   撤离 battle.retreat() / AI 一步 battle.ai_step() / 自动战斗 battle.auto_battle()。
##
## 布局（1440×900）：顶部标题/回合/当前单位/自动战斗/暂停；中央 hex_view（拖拽平移 + 滚轮
## 0.6~1.6）；左侧当前单位详情 + 4 个战技；右侧 CTB 时间轴前 8；底部动作栏 + 状态回执 +
## 技能预览悬停提示；战斗结束弹「胜/负」overlay。
##
## 从世界壳进入（覆盖层方式，世界壳保持存活）：
##   var scene := preload("res://scenes/tactics.tscn").instantiate()
##   scene.seed = ...; scene.domain = ...
##   canvas_layer.add_child(scene)
##   scene.closed.connect(...)   # 覆盖层请求关闭；由拥有方 queue_free
## 战斗结束后「返回世界壳」：覆盖层模式发 closed 信号（世界状态原样），独立运行时
## change_scene_to_file("res://scenes/world_shell.tscn")。

signal closed(result: Dictionary)

const GOLD := Color("#D4B475")
const PAPER := Color("#F0EBE1")
const SMOKE := Color("#9BA0A6")
const CINNABAR := Color("#C84B31")
const JADE := Color("#4EA88F")
const PURPLE := Color("#A88ED8")
const INK := Color("#121417")
const BLOOD := Color("#B23A2E")

const KIND_NAMES: Array = ["围猎", "副本"]
const SIZE_NAMES: Array = ["小型", "中型", "大型"]
const ELEMENT_NAMES: Array = ["无", "金", "木", "水", "火", "土", "雷", "毒"]
const HEX_TERRAIN_NAMES: Array = ["平原", "林地", "丘陵", "水域", "沼泽", "熔岩", "岩壁"]
const HEX_ELEMENT_NAMES: Array = ["无", "积水", "燃烧", "毒雾"]

## data::Weapon（36 件，顺序见 core/include/data/weapon_defs.h）。
const WEAPON_NAMES: Array = [
	"旋龟圆盾", "犀皮大盾", "诸怀四角重盾", "饕餮巨口盾",
	"碎骨短斧", "镇魂短棍", "相柳毒牙匕",
	"裂风骨矛", "独角破阵矛", "裂风弑神戟", "龙首定海戟",
	"盘羊重锤", "赤猿碎岩锤", "夔牛雷鼓锤", "厌火熔岩剑",
	"獠牙双匕", "赤豹五尾鞭",
	"掘地爪", "猎豹爪刃",
	"筋角反曲弓", "射日长弓", "蛊雕骨弓", "象骨镇魂弓",
	"机关连弩", "陨锋芒弩", "九首诛仙弩",
	"淬毒投矛", "破浪投矛",
	"四角唤雨杖", "青丘灵木杖", "毕方火羽扇", "龙吟唤雷杖",
	"赤尾鼓", "蛊雕毒囊鼎", "九尾幻灵珠", "日月轮回镜",
]

## data::Skill（48 个，顺序见 core/include/data/skill_defs.h）。
const SKILL_NAMES: Array = [
	"普攻",
	"举盾壁垒", "嘲讽战吼", "盾击震荡", "缩壳反震", "援护", "架势反击",
	"裂风突刺", "横扫千军", "断岳斩", "背刺暴击", "破甲一击", "雷鼓冲锋", "五尾狂袭", "碎骨劈",
	"精准射击", "齐射", "箭雨覆盖", "穿透弩矢", "鹰眼狙杀", "淬毒投矛", "镇魂贯日", "连珠疾射",
	"唤雨术", "落雷咒", "燎原火鸦", "天火术", "春生术", "岩甲术", "弱化诅咒", "甘霖术",
	"怒涛横扫", "狂风裂空", "盘羊震地", "碎岩恐吼", "雷鼓天罚", "熔岩喷涌", "吞灵护盾", "地突",
	"獠牙连刺", "毒羽破甲", "九首噬魂", "瘴毒术", "赤尾鼓舞", "狐火迷魂", "日月轮回",
	"清心咒", "寒冰锥",
]

## DahuangBattle 指令返回码（负数）→ 中文。
const ERROR_NAMES := {
	-1: "参数非法 / 越界",
	-2: "非当前单位或单位已死亡/撤离",
	-3: "不可达 / AP 不足 / 射程外",
	-4: "无目标（该格无敌方单位）",
	-5: "其它（技能未解锁 / 冷却 / 阵型等）",
}

## 行动事件 action -> 中文（battle.events() 的 action 字段）。
const EVENT_ACTION_NAMES := {
	"move": "移动", "attack": "普攻", "skill": "战技", "defend": "防御",
	"flee": "逃离", "retreat": "撤离", "wait": "待机",
}

const MODE_IDLE := 0
const MODE_MOVE := 1
const MODE_ATTACK := 2
const MODE_SKILL := 3

const MAX_SKILL_SLOTS := 4
const TIMELINE_SLOTS := 8
const AUTO_STEP_INTERVAL := 0.22
const AUTO_BATTLE_ACTIONS := 4000
const AUTO_BATTLE_ROUNDS := 8

@export var seed: int = 2025
@export var domain: int = 0
@export var kind: int = 0
@export var battle_size: int = 1
@export var auto_create: bool = true

var _battle = null
var _unit_infos: Array = []
var _unit_map := {}
var _skill_ids: Array = []
var _skill_rows: Array = []
var _timeline_rows: Array = []
var _mode := MODE_IDLE
var _selected_skill := -1
var _selected_unit_id := -1
var _hover := Vector2i(-1, -1)
var _last_action := ""
var _last_code := 0
var _last_status := "状态：等待指令"
var _preview_text := "预览：悬停地块 / 敌方单位查看命中与伤害区间"
var _auto_mode := false
var _paused := false
var _auto_accum := 0.0
var _result_visible := false
var _result_text := ""
var _font: Font = null

var _sb_normal: StyleBoxFlat = null
var _sb_active: StyleBoxFlat = null
var _sb_disabled: StyleBoxFlat = null
var _sb_focus: StyleBoxFlat = null
var _sb_panel: StyleBoxFlat = null
var _sb_result: StyleBoxFlat = null

@onready var _board_frame: Control = $BoardFrame
@onready var _hex = $BoardFrame/HexView
@onready var _title_label: Label = $TopBar/TopHBox/TitleLabel
@onready var _turns_label: Label = $TopBar/TopHBox/TurnsLabel
@onready var _current_label: Label = $TopBar/TopHBox/CurrentLabel
@onready var _auto_button: Button = $TopBar/TopHBox/AutoButton
@onready var _pause_button: Button = $TopBar/TopHBox/PauseButton
@onready var _current_title: Label = $LeftPanel/LeftVBox/CurrentTitle
@onready var _unit_name_label: Label = $LeftPanel/LeftVBox/UnitNameLabel
@onready var _hp_label: Label = $LeftPanel/LeftVBox/HpLabel
@onready var _weapon_label: Label = $LeftPanel/LeftVBox/WeaponLabel
@onready var _state_label: Label = $LeftPanel/LeftVBox/StateLabel
@onready var _skills_box: VBoxContainer = $LeftPanel/LeftVBox/SkillsBox
@onready var _timeline_box: VBoxContainer = $RightPanel/RightVBox/TimelineBox
@onready var _move_button: Button = $BottomBar/BottomVBox/ActionRow/MoveButton
@onready var _attack_button: Button = $BottomBar/BottomVBox/ActionRow/AttackButton
@onready var _skill_button: Button = $BottomBar/BottomVBox/ActionRow/SkillButton
@onready var _defend_button: Button = $BottomBar/BottomVBox/ActionRow/DefendButton
@onready var _swap_button: Button = $BottomBar/BottomVBox/ActionRow/SwapButton
@onready var _wait_button: Button = $BottomBar/BottomVBox/ActionRow/WaitButton
@onready var _retreat_button: Button = $BottomBar/BottomVBox/ActionRow/RetreatButton
@onready var _ai_step_button: Button = $BottomBar/BottomVBox/ActionRow/AiStepButton
@onready var _status_label: Label = $BottomBar/BottomVBox/StatusLabel
@onready var _preview_label: Label = $BottomBar/BottomVBox/PreviewLabel
@onready var _result_overlay: Control = $ResultOverlay
@onready var _result_title: Label = $ResultOverlay/Center/ResultPanel/ResultVBox/ResultTitle
@onready var _result_detail: Label = $ResultOverlay/Center/ResultPanel/ResultVBox/ResultDetail
@onready var _return_button: Button = $ResultOverlay/Center/ResultPanel/ResultVBox/ReturnButton


func _ready() -> void:
	_install_theme()
	_cache_styles()
	_apply_styles()
	_wire_buttons()
	_hex.set_font(_font)
	_hex.tile_clicked.connect(_on_tile_clicked)
	_hex.tile_hovered.connect(_on_tile_hovered)
	_board_frame.resized.connect(_on_board_resized)
	_on_board_resized()
	if _battle == null and auto_create:
		_create_default_battle()
	if _battle != null:
		_bind_battle()
	else:
		_refresh_all()
	_result_overlay.hide()
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null:
		if _swap_button != null:
			mgr.register_target("panel_squad_equip", _swap_button)
		mgr.notify_weapon_roles_equipped(_count_player_weapon_roles())


func _exit_tree() -> void:
	var mgr := get_node_or_null("/root/TutorialManager")
	if mgr != null and _swap_button != null:
		mgr.unregister_target("panel_squad_equip", _swap_button)


func _count_player_weapon_roles() -> int:
	if _battle == null:
		return 0
	var seen := {}
	var count := int(_battle.unit_count())
	for idx in range(count):
		var info: Dictionary = _battle.unit_info(idx)
		if int(info.get("team", 1)) != 0:
			continue
		var weapon := int(info.get("weapon", -1))
		if weapon >= 0:
			seen[weapon] = true
	return seen.size()


## 注入外部建好的战斗（headless 冒烟 / 截图脚本在入树前或入树后调用均可）。
func setup(battle) -> void:
	_battle = battle
	if is_node_ready():
		_bind_battle()


func _bind_battle() -> void:
	_selected_unit_id = int(_battle.current_unit_id())
	_hex.set_battle(_battle)
	_refresh_all()
	call_deferred("_fit_board")


func _fit_board() -> void:
	if _battle == null:
		return
	_hex.fit_to_view(_board_frame.size)


func _on_board_resized() -> void:
	if _battle == null:
		return
	_hex.set_view_size(_board_frame.size)
	if _hex.tile_count() > 0:
		_hex.fit_to_view(_board_frame.size)


# ---------------------------------------------------------------------------
# 主题 / 样式
# ---------------------------------------------------------------------------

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
	_font = system_font


func _cache_styles() -> void:
	_sb_normal = _flat_style(Color(0.10, 0.115, 0.125, 0.96), Color(GOLD.r, GOLD.g, GOLD.b, 0.38), 12.0)
	_sb_active = _flat_style(Color(0.24, 0.19, 0.11, 0.98), GOLD, 12.0)
	_sb_disabled = _flat_style(Color(0.10, 0.11, 0.12, 0.55), Color(GOLD.r, GOLD.g, GOLD.b, 0.18), 12.0)
	_sb_panel = _flat_style(Color(0.075, 0.088, 0.10, 0.96), Color(GOLD.r, GOLD.g, GOLD.b, 0.55), 14.0)
	_sb_panel.set_corner_radius_all(6)
	_sb_result = _flat_style(Color(0.09, 0.10, 0.115, 0.99), Color(GOLD.r, GOLD.g, GOLD.b, 0.85), 26.0)
	_sb_result.set_corner_radius_all(10)
	_sb_focus = StyleBoxFlat.new()
	_sb_focus.bg_color = Color(0, 0, 0, 0)
	_sb_focus.border_color = GOLD
	_sb_focus.set_border_width_all(2)
	_sb_focus.set_corner_radius_all(4)


func _flat_style(fill: Color, border: Color, pad: float) -> StyleBoxFlat:
	var style := StyleBoxFlat.new()
	style.bg_color = fill
	style.border_color = border
	style.set_border_width_all(1)
	style.set_corner_radius_all(4)
	style.content_margin_left = pad
	style.content_margin_top = pad * 0.55
	style.content_margin_right = pad
	style.content_margin_bottom = pad * 0.55
	return style


func _apply_button_skin(button: Button, primary: bool = false) -> void:
	button.add_theme_stylebox_override("normal", _sb_active if primary else _sb_normal)
	button.add_theme_stylebox_override("hover", _sb_active)
	button.add_theme_stylebox_override("pressed", _sb_active)
	button.add_theme_stylebox_override("hover_pressed", _sb_active)
	button.add_theme_stylebox_override("focus", _sb_focus)
	button.add_theme_stylebox_override("disabled", _sb_disabled)
	button.add_theme_color_override("font_color", PAPER)
	button.add_theme_color_override("font_hover_color", Color(1.0, 1.0, 1.0, 0.98))
	button.add_theme_color_override("font_pressed_color", Color(1.0, 1.0, 1.0, 0.98))
	button.add_theme_color_override("font_hover_pressed_color", Color(1.0, 1.0, 1.0, 0.98))
	button.add_theme_color_override("font_focus_color", PAPER)
	button.add_theme_color_override("font_disabled_color", SMOKE)
	button.add_theme_font_size_override("font_size", 14)
	button.add_theme_constant_override("outline_size", 3)
	button.add_theme_color_override("font_outline_color", Color(0.035, 0.04, 0.045, 0.92))


func _apply_styles() -> void:
	$TopBar.add_theme_stylebox_override("panel", _sb_panel)
	$LeftPanel.add_theme_stylebox_override("panel", _sb_panel)
	$RightPanel.add_theme_stylebox_override("panel", _sb_panel)
	$BottomBar.add_theme_stylebox_override("panel", _sb_panel)
	$ResultOverlay/Center/ResultPanel.add_theme_stylebox_override("panel", _sb_result)
	for label in [_current_label, _hp_label, _weapon_label, _state_label, _status_label]:
		label.add_theme_color_override("font_color", PAPER)
	_current_label.add_theme_color_override("font_color", JADE)
	_preview_label.add_theme_color_override("font_color", Color(0.639, 0.788, 0.722))


func _wire_buttons() -> void:
	for button in [
		_auto_button, _pause_button, _move_button, _attack_button, _skill_button,
		_defend_button, _swap_button, _wait_button, _retreat_button, _ai_step_button,
		_return_button,
	]:
		_apply_button_skin(button)
	_auto_button.pressed.connect(_on_auto_button)
	_pause_button.pressed.connect(_on_pause_button)
	_move_button.pressed.connect(_on_move_button)
	_attack_button.pressed.connect(_on_attack_button)
	_skill_button.pressed.connect(_on_skill_button)
	_defend_button.pressed.connect(func() -> void: press_defend())
	_swap_button.pressed.connect(func() -> void: press_swap_weapon())
	_wait_button.pressed.connect(func() -> void: press_wait())
	_retreat_button.pressed.connect(func() -> void: press_retreat())
	_ai_step_button.pressed.connect(func() -> void: press_ai_step())
	_return_button.pressed.connect(return_to_world_shell)


# ---------------------------------------------------------------------------
# 建场
# ---------------------------------------------------------------------------

func _create_default_battle() -> void:
	if not ClassDB.class_exists("DahuangBattle"):
		_set_status("DahuangBattle 未注册：GDExtension 未加载。", CINNABAR)
		return
	_battle = DahuangBattle.new()
	if _battle == null:
		_set_status("DahuangBattle 实例化失败。", CINNABAR)
		return
	if not bool(_battle.create(seed, kind, battle_size, domain)):
		_set_status("建场失败：%s" % String(_battle.last_error()), CINNABAR)
		_battle = null


# ---------------------------------------------------------------------------
# 刷新（指令后调用，不逐帧）
# ---------------------------------------------------------------------------

func _refresh_all() -> void:
	_rebuild_unit_cache()
	_refresh_top()
	_refresh_unit_panel()
	_refresh_timeline()
	_refresh_buttons()
	if _battle != null and not _result_visible:
		_hex.set_highlight(int(_battle.current_unit_id()))
		_hex.refresh()
	elif _battle == null:
		_hex.refresh()


func _rebuild_unit_cache() -> void:
	_unit_infos.clear()
	_unit_map.clear()
	if _battle == null:
		return
	var count := int(_battle.unit_count())
	for index in range(count):
		var info = _battle.unit_info(index)
		if not (info is Dictionary) or info.is_empty():
			continue
		_unit_infos.append(info)
		_unit_map[int(info.get("id", -1))] = info


func _refresh_top() -> void:
	var size_index := _infer_size_index()
	var kind_name: String = KIND_NAMES[clampi(kind, 0, KIND_NAMES.size() - 1)]
	var size_name: String = SIZE_NAMES[clampi(size_index, 0, SIZE_NAMES.size() - 1)]
	_title_label.text = "%s · %s" % [kind_name, size_name]
	if _battle == null:
		_turns_label.text = "回合 —"
		_current_label.text = "当前：—"
		return
	_turns_label.text = "回合 %d" % (int(_battle.turns()) + 1)
	var current_id := int(_battle.current_unit_id())
	if bool(_battle.finished()):
		_current_label.text = "战斗结束"
	elif current_id < 0:
		_current_label.text = "当前：—"
	else:
		var info := _unit_info(current_id)
		var side := "我方" if int(info.get("team", 1)) == 0 else "敌方"
		_current_label.text = "当前：%s（%s）" % [String(info.get("name", "?")), side]
	_auto_button.text = "停止自动" if _auto_mode else "自动战斗"
	_pause_button.text = "继续" if _paused else "暂停"


func _refresh_unit_panel() -> void:
	var info := _display_unit_info()
	if info.is_empty():
		_current_title.text = "当前单位"
		_unit_name_label.text = "—"
		_hp_label.text = "气血 —"
		_weapon_label.text = "兵器 —"
		_state_label.text = "状态 —"
		_clear_skill_rows()
		return
	var current_id := int(_battle.current_unit_id()) if _battle != null else -1
	var display_id := int(info.get("id", -1))
	_current_title.text = "当前单位" if display_id == current_id else "查看单位（非当前）"
	var side := "我方" if int(info.get("team", 1)) == 0 else "敌方"
	_unit_name_label.text = "%s · %s" % [String(info.get("name", "?")), side]
	_hp_label.text = "气血 %d / %d　（%d%%）" % [
		int(info.get("hp", 0)), int(info.get("hp_max", 1)),
		int(float(info.get("hp", 0)) / float(maxi(1, int(info.get("hp_max", 1)))) * 100.0),
	]
	var weapon_id := int(info.get("weapon", 0))
	_weapon_label.text = "兵器 %s（#%d）· 体型 %d" % [
		_weapon_name(weapon_id), weapon_id, int(info.get("body_size", 1)),
	]
	var states := PackedStringArray()
	if bool(info.get("defending", false)):
		states.append("防御中（受伤 -40%）")
	if bool(info.get("stunned", false)):
		states.append("眩晕（本回合跳过）")
	if bool(info.get("extracted", false)):
		states.append("已撤离")
	if bool(info.get("flying", false)):
		states.append("飞行")
	if bool(info.get("is_boss", false)):
		states.append("妖王")
	var status_line := "状态 " + (" · ".join(states) if states.size() > 0 else "正常")
	if int(info.get("hp", 0)) <= 0:
		status_line = "状态 倒地（失去战斗能力）"
	_state_label.text = status_line
	_refresh_skill_rows(info)


func _clear_skill_rows() -> void:
	for row in _skill_rows:
		var node: Node = row.get("node")
		if node != null and is_instance_valid(node):
			_skills_box.remove_child(node)
			node.queue_free()
	_skill_rows.clear()
	_skill_ids.clear()
	_selected_skill = -1


func _refresh_skill_rows(info: Dictionary) -> void:
	for row in _skill_rows:
		var node: Node = row.get("node")
		if node != null and is_instance_valid(node):
			_skills_box.remove_child(node)
			node.queue_free()
	_skill_rows.clear()
	_skill_ids.clear()
	if _battle == null:
		return
	var skills: PackedInt32Array = info.get("skills", PackedInt32Array())
	var count := mini(skills.size(), MAX_SKILL_SLOTS)
	for index in range(count):
		var skill_id := int(skills[index])
		_skill_ids.append(skill_id)
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 6)
		var name_button := Button.new()
		name_button.custom_minimum_size = Vector2(152, 30)
		name_button.text = "%d %s" % [index + 1, _skill_name(skill_id)]
		name_button.add_theme_font_size_override("font_size", 13)
		_apply_button_skin(name_button)
		name_button.pressed.connect(_on_skill_row_pressed.bind(skill_id))
		row.add_child(name_button)
		var status_label := Label.new()
		status_label.add_theme_font_size_override("font_size", 12)
		status_label.add_theme_color_override("font_color", SMOKE)
		status_label.size_flags_vertical = Control.SIZE_SHRINK_CENTER
		status_label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		status_label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		status_label.text = _skill_status_text(info, skill_id)
		row.add_child(status_label)
		_skills_box.add_child(row)
		_skill_rows.append({
			"node": row, "button": name_button, "skill_id": skill_id, "label": status_label,
		})
	if count == 0:
		var empty := Label.new()
		empty.text = "（无战技）"
		empty.add_theme_color_override("font_color", SMOKE)
		empty.add_theme_font_size_override("font_size", 12)
		_skills_box.add_child(empty)
		_skill_rows.append({"node": empty, "button": null, "skill_id": -1, "label": empty})
	_refresh_skill_selection()


func _refresh_skill_selection() -> void:
	for row in _skill_rows:
		var button: Button = row.get("button")
		if button == null:
			continue
		var selected := int(row.get("skill_id", -1)) == _selected_skill \
			and _mode == MODE_SKILL
		button.add_theme_stylebox_override("normal", _sb_active if selected else _sb_normal)
		button.add_theme_color_override("font_color", GOLD if selected else PAPER)


func _refresh_timeline() -> void:
	for node in _timeline_rows:
		var row_node: Node = node
		if is_instance_valid(row_node):
			_timeline_box.remove_child(row_node)
			row_node.queue_free()
	_timeline_rows.clear()
	if _battle == null:
		return
	var timeline: PackedInt32Array = _battle.timeline()
	var count := mini(TIMELINE_SLOTS, timeline.size() >> 1)
	var current_id := int(_battle.current_unit_id())
	for index in range(count):
		var unit_id := int(timeline[index * 2])
		var next_act := int(timeline[index * 2 + 1])
		var info := _unit_info(unit_id)
		var row := PanelContainer.new()
		var row_style := StyleBoxFlat.new()
		row_style.bg_color = Color(0.14, 0.115, 0.075, 0.92) if unit_id == current_id \
			else Color(0.10, 0.115, 0.125, 0.82)
		row_style.border_color = GOLD if unit_id == current_id else Color(GOLD.r, GOLD.g, GOLD.b, 0.22)
		row_style.set_border_width_all(1)
		row_style.set_corner_radius_all(3)
		row_style.content_margin_left = 7.0
		row_style.content_margin_top = 3.0
		row_style.content_margin_right = 7.0
		row_style.content_margin_bottom = 3.0
		row.add_theme_stylebox_override("panel", row_style)
		var hbox := HBoxContainer.new()
		hbox.add_theme_constant_override("separation", 6)
		row.add_child(hbox)
		var swatch := ColorRect.new()
		swatch.custom_minimum_size = Vector2(12, 12)
		swatch.color = (Color(0.831, 0.706, 0.459) if int(info.get("team", 1)) == 0
			else Color(0.784, 0.294, 0.192))
		swatch.mouse_filter = Control.MOUSE_FILTER_IGNORE
		hbox.add_child(swatch)
		var name_label := Label.new()
		name_label.add_theme_font_size_override("font_size", 13)
		name_label.add_theme_color_override("font_color", PAPER if unit_id == current_id else SMOKE)
		name_label.text = "%d %s" % [index + 1, String(info.get("name", "?"))]
		name_label.size_flags_horizontal = Control.SIZE_EXPAND_FILL
		hbox.add_child(name_label)
		var act_label := Label.new()
		act_label.add_theme_font_size_override("font_size", 11)
		act_label.add_theme_color_override("font_color", GOLD if unit_id == current_id else SMOKE)
		act_label.text = str(next_act)
		hbox.add_child(act_label)
		_timeline_box.add_child(row)
		_timeline_rows.append(row)


func _refresh_buttons() -> void:
	var can_control := _can_player_control()
	var finished := _battle == null or bool(_battle.finished())
	for button in [
		_move_button, _attack_button, _skill_button, _defend_button,
		_swap_button, _wait_button, _retreat_button,
	]:
		button.disabled = not can_control
	_ai_step_button.disabled = finished
	_auto_button.disabled = finished
	_pause_button.disabled = not _auto_mode
	_style_mode_buttons()


func _style_mode_buttons() -> void:
	if _move_button == null:
		return
	_move_button.add_theme_stylebox_override(
		"normal", _sb_active if _mode == MODE_MOVE else _sb_normal
	)
	_attack_button.add_theme_stylebox_override(
		"normal", _sb_active if _mode == MODE_ATTACK else _sb_normal
	)
	_skill_button.add_theme_stylebox_override(
		"normal", _sb_active if _mode == MODE_SKILL else _sb_normal
	)


# ---------------------------------------------------------------------------
# 指令层（UI 按钮 / 冒烟脚本共用）
# ---------------------------------------------------------------------------

## 移动（选中可达格后点格子；冒烟脚本直接调用）。
func press_move_to(x: int, y: int) -> bool:
	if not _can_player_control():
		return _refuse("移动")
	var unit_id := int(_battle.current_unit_id())
	var code := int(_battle.move(unit_id, x, y))
	return _handle_result("移动", code)


## 攻击（点敌方；冒烟脚本按 target unit id 直接调用）。
func press_attack_on(target_unit_id: int) -> bool:
	if not _can_player_control():
		return _refuse("攻击")
	var unit_id := int(_battle.current_unit_id())
	var code := int(_battle.attack(unit_id, target_unit_id))
	return _handle_result("攻击", code)


## 技能（先选技能再点目标格）。
func press_skill_at(skill_id: int, x: int, y: int) -> bool:
	if not _can_player_control():
		return _refuse("技能")
	var unit_id := int(_battle.current_unit_id())
	var code := int(_battle.use_skill(unit_id, skill_id, x, y))
	return _handle_result("技能「%s」" % _skill_name(skill_id), code)


func press_defend() -> bool:
	if not _can_player_control():
		return _refuse("防御")
	var code := int(_battle.defend(int(_battle.current_unit_id())))
	return _handle_result("防御", code)


func press_swap_weapon() -> bool:
	if not _can_player_control():
		return _refuse("换武器")
	var code := int(_battle.swap_weapon(int(_battle.current_unit_id())))
	return _handle_result("换武器", code)


func press_wait() -> bool:
	if not _can_player_control():
		return _refuse("待机")
	var code := int(_battle.wait_unit(int(_battle.current_unit_id())))
	return _handle_result("待机", code)


func press_retreat() -> bool:
	if not _can_player_control():
		return _refuse("撤离")
	var code := int(_battle.retreat(int(_battle.current_unit_id())))
	if code != 0:
		_set_status("撤离 · 失败（%s）：只有站在棋盘边缘的金菱撤离格才能撤离。" % _error_name(code), CINNABAR)
		return false
	return _handle_result("撤离", code)


## AI 替当前单位执行一步（敌方回合 / 我方兜底）。
func press_ai_step() -> bool:
	if _battle == null or bool(_battle.finished()):
		return false
	var code := int(_battle.ai_step())
	if code != 0:
		_set_status("AI 一步 · 失败（错误码 %d：%s）" % [code, _error_name(code)], CINNABAR)
		return false
	_last_action = "AI 一步"
	_last_code = 0
	_set_status("AI 一步 · %s" % _events_summary(), SMOKE)
	_after_action()
	return true


## 自动战斗（同步跑完整场；冒烟验收要求调用后 finished()==true）。
func press_auto_battle() -> bool:
	if _battle == null or bool(_battle.finished()):
		return _battle != null and bool(_battle.finished())
	_auto_mode = false
	var total := 0
	for _round in range(AUTO_BATTLE_ROUNDS):
		if bool(_battle.finished()):
			break
		var actions := int(_battle.auto_battle(AUTO_BATTLE_ACTIONS))
		if actions <= 0:
			break
		total += actions
	_last_action = "自动战斗"
	_last_code = 0
	_set_status("自动战斗完成：执行 %d 个动作，%s。" % [
		total, "战斗结束" if bool(_battle.finished()) else "已达动作上限",
	], GOLD)
	_after_action()
	return bool(_battle.finished())


func _handle_result(action: String, code: int) -> bool:
	_last_action = action
	_last_code = code
	if code == 0:
		_set_status("%s · 成功%s" % [action, _events_summary()], JADE)
		_after_action()
		return true
	var text := "%s · 失败（错误码 %d：%s）" % [action, code, _error_name(code)]
	var detail := String(_battle.last_error())
	if not detail.is_empty():
		text += "　[%s]" % detail
	_set_status(text, CINNABAR)
	return false


func _after_action() -> void:
	if _battle == null:
		return
	_mode = MODE_IDLE
	_selected_skill = -1
	_hex.clear_skill_highlight()
	_selected_unit_id = int(_battle.current_unit_id())
	_refresh_all()
	if bool(_battle.finished()):
		_show_result()


func _can_player_control() -> bool:
	if _battle == null or bool(_battle.finished()):
		return false
	var unit_id := int(_battle.current_unit_id())
	if unit_id < 0:
		return false
	var info := _unit_info(unit_id)
	return not info.is_empty() and int(info.get("team", 1)) == 0


func _refuse(action: String) -> bool:
	if _battle == null:
		_set_status("%s · 尚未建场。" % action, CINNABAR)
	elif bool(_battle.finished()):
		_set_status("%s · 战斗已结束。" % action, CINNABAR)
	else:
		_set_status("%s · 现在轮到敌方行动，请点「AI 一步」或「自动战斗」。" % action, CINNABAR)
	return false


func _events_summary() -> String:
	if _battle == null:
		return ""
	var events: Array = _battle.events()
	if events.is_empty():
		return ""
	var parts := PackedStringArray()
	for index in range(mini(3, events.size())):
		var entry: Dictionary = events[index]
		var action_name := String(EVENT_ACTION_NAMES.get(
			String(entry.get("action", "")), String(entry.get("action", "?"))
		))
		var piece := action_name
		if int(entry.get("damage", 0)) > 0:
			piece += " 伤害 %d" % int(entry.get("damage", 0))
		if bool(entry.get("killed", false)):
			piece += "（击倒）"
		if action_name == "移动":
			piece += " 至 (%d,%d)" % [int(entry.get("x", 0)), int(entry.get("y", 0))]
		parts.append(piece)
	return "：" + " / ".join(parts)


# ---------------------------------------------------------------------------
# 模式 / 点击 / 悬停
# ---------------------------------------------------------------------------

func _on_move_button() -> void:
	if not _can_player_control():
		_refuse("移动")
		return
	_mode = MODE_MOVE if _mode != MODE_MOVE else MODE_IDLE
	_selected_skill = -1
	_hex.clear_skill_highlight()
	_refresh_buttons()
	if _mode == MODE_MOVE:
		_set_status("移动：点击翠玉高亮格（可达范围按当前 AP 计算）。", JADE)
	else:
		_set_status("已取消移动。", SMOKE)


func _on_attack_button() -> void:
	if not _can_player_control():
		_refuse("攻击")
		return
	_mode = MODE_ATTACK if _mode != MODE_ATTACK else MODE_IDLE
	_selected_skill = -1
	_hex.clear_skill_highlight()
	_refresh_buttons()
	if _mode == MODE_ATTACK:
		_set_status("攻击：点击朱砂射程内的敌方单位（射程按当前武器算）。", CINNABAR)
	else:
		_set_status("已取消攻击。", SMOKE)


func _on_skill_button() -> void:
	if not _can_player_control():
		_refuse("技能")
		return
	if _skill_ids.is_empty():
		_set_status("当前武器没有可用战技。", CINNABAR)
		return
	if _mode == MODE_SKILL:
		_mode = MODE_IDLE
		_selected_skill = -1
		_hex.clear_skill_highlight()
		_refresh_buttons()
		_refresh_skill_selection()
		_set_status("已取消技能。", SMOKE)
		return
	_on_skill_row_pressed(int(_skill_ids[0]))


func _on_skill_row_pressed(skill_id: int) -> void:
	if not _can_player_control():
		_refuse("技能")
		return
	_selected_skill = skill_id
	_mode = MODE_SKILL
	var unit_id := int(_battle.current_unit_id())
	_hex.set_skill_highlight(_skill_cells(unit_id, skill_id))
	_refresh_buttons()
	_refresh_skill_selection()
	_set_status("技能「%s」：点击紫色范围格施放；右键 / Esc 取消。" % _skill_name(skill_id), PURPLE)


func _skill_cells(unit_id: int, skill_id: int) -> PackedInt32Array:
	var cells := PackedInt32Array()
	var info := _unit_info(unit_id)
	if info.is_empty():
		return cells
	var origin_x := int(info.get("x", 0))
	var origin_y := int(info.get("y", 0))
	var width := int(_battle.width())
	var height := int(_battle.height())
	for y in range(height):
		for x in range(width):
			var distance: int = _hex.hex_distance(origin_x, origin_y, x, y)
			if distance <= 0 or distance > 6:
				continue
			var preview: Dictionary = _battle.skill_preview(unit_id, skill_id, x, y)
			if bool(preview.get("valid", false)):
				cells.append(x)
				cells.append(y)
	return cells


func _on_tile_clicked(x: int, y: int) -> void:
	if _battle == null or bool(_battle.finished()):
		return
	match _mode:
		MODE_MOVE:
			if press_move_to(x, y):
				_mode = MODE_IDLE
				_refresh_buttons()
		MODE_ATTACK:
			var target := _unit_at(x, y)
			if target.is_empty() or int(target.get("team", 0)) == 0:
				_set_status("攻击：该格没有敌方单位（(%d,%d)）。" % [x, y], CINNABAR)
				return
			if press_attack_on(int(target.get("id", -1))):
				_mode = MODE_IDLE
				_refresh_buttons()
		MODE_SKILL:
			if _selected_skill < 0:
				_set_status("技能：先选一个战技。", CINNABAR)
				return
			if press_skill_at(_selected_skill, x, y):
				_mode = MODE_IDLE
				_selected_skill = -1
				_refresh_buttons()
		_:
			var info := _unit_at(x, y)
			if not info.is_empty():
				_selected_unit_id = int(info.get("id", -1))
				_hex.set_highlight(_selected_unit_id)
				_refresh_unit_panel()
				_update_preview(x, y)
			else:
				var tile: Dictionary = _battle.tile_info(x, y)
				_set_status("空地 (%d,%d)：%s · 高 %d · %s · 移动消耗 %d" % [
					x, y,
					String(HEX_TERRAIN_NAMES[int(tile.get("terrain", 0))]) \
						if tile.has("terrain") else "?",
					int(tile.get("height", 0)),
					String(HEX_ELEMENT_NAMES[int(tile.get("element", 0))]) \
						if tile.has("element") else "?",
					int(tile.get("move_cost", 0)),
				], SMOKE)


func _on_tile_hovered(x: int, y: int) -> void:
	_hover = Vector2i(x, y)
	_update_preview(x, y)


## 底部预览行：悬停格详情 + skill_preview（命中率 / 伤害区间 / 元素）。
func _update_preview(x: int, y: int) -> void:
	if _battle == null:
		return
	if x < 0 or y < 0:
		_set_preview("")
		return
	var parts := PackedStringArray()
	var hover_info := _unit_at(x, y)
	var current_id := int(_battle.current_unit_id())
	if not hover_info.is_empty():
		parts.append("%s HP %d/%d" % [
			String(hover_info.get("name", "?")),
			int(hover_info.get("hp", 0)),
			int(hover_info.get("hp_max", 1)),
		])
		var team := int(hover_info.get("team", 1))
		parts.append("我方" if team == 0 else "敌方")
	if _battle != null and not bool(_battle.finished()) and current_id >= 0:
		var info := _unit_info(current_id)
		if not info.is_empty() and int(info.get("team", 1)) == 0:
			var skill_id := 0
			var label := "普攻"
			if _mode == MODE_SKILL and _selected_skill >= 0:
				skill_id = _selected_skill
				label = "技能「%s」" % _skill_name(skill_id)
			var preview: Dictionary = _battle.skill_preview(current_id, skill_id, x, y)
			parts.append(_format_preview(label, preview))
	if parts.is_empty() or (parts.size() == 1 and hover_info.is_empty()):
		var tile: Dictionary = _battle.tile_info(x, y)
		if not tile.is_empty():
			var terrain := int(tile.get("terrain", 0))
			parts.append("%s · 高 %d · %s · 消耗 %d" % [
				String(HEX_TERRAIN_NAMES[clampi(terrain, 0, HEX_TERRAIN_NAMES.size() - 1)]),
				int(tile.get("height", 0)),
				String(HEX_ELEMENT_NAMES[clampi(int(tile.get("element", 0)), 0,
					HEX_ELEMENT_NAMES.size() - 1)]),
				int(tile.get("move_cost", 0)),
			])
			if int(tile.get("move_cost", 0)) >= 255:
				parts.append("不可通行")
			if _mode == MODE_MOVE and _can_player_control():
				var reachable: PackedInt32Array = _battle.reachable(current_id)
				var can_reach := false
				var index := 0
				while index + 1 < reachable.size():
					if reachable[index] == x and reachable[index + 1] == y:
						can_reach = true
						break
					index += 2
				parts.append("可达" if can_reach else "不可达")
	_set_preview(" · ".join(parts))


func _format_preview(label: String, preview: Dictionary) -> String:
	if bool(preview.get("valid", false)):
		var element := int(preview.get("element", 0))
		var element_name: String = ELEMENT_NAMES[clampi(element, 0, ELEMENT_NAMES.size() - 1)]
		var text := "%s：命中 %d%% · 伤害 %d–%d · %s" % [
			label,
			int(float(preview.get("hit_chance", 0)) / 10.0),
			int(preview.get("damage_min", 0)),
			int(preview.get("damage_max", 0)),
			element_name,
		]
		if int(preview.get("damage_max", 0)) <= 0:
			text += "（范围 / 功能技）"
		return text
	return "%s：%s" % [label, _preview_reason_text(String(preview.get("reason", "invalid")))]


func _preview_reason_text(reason: String) -> String:
	match reason:
		"ok":
			return "可施放"
		"out_of_range":
			return "射程外"
		"no_target":
			return "该格没有敌方目标"
		"not_enough_ap":
			return "AP 不足"
		"skill_on_cooldown":
			return "冷却中"
		"skill_not_available":
			return "该武器未掌握此战技"
		"not_current_unit":
			return "不是当前单位"
		"target_out_of_bounds":
			return "目标越界"
		_:
			return "不可用（%s）" % reason


func _skill_status_text(info: Dictionary, skill_id: int) -> String:
	if _battle == null:
		return "—"
	var unit_id := int(info.get("id", -1))
	if unit_id < 0 or int(info.get("hp", 0)) <= 0:
		return "—"
	if int(_battle.current_unit_id()) != unit_id or int(info.get("team", 1)) != 0:
		return "待命"
	var target := _nearest_enemy_tile(info)
	var target_x := int(target.x)
	var target_y := int(target.y)
	if target.x < 0:
		target_x = int(info.get("x", 0))
		target_y = int(info.get("y", 0))
	var preview: Dictionary = _battle.skill_preview(unit_id, skill_id, target_x, target_y)
	if bool(preview.get("valid", false)):
		return "可用"
	var reason := String(preview.get("reason", ""))
	match reason:
		"skill_on_cooldown":
			return "冷却中"
		"not_enough_ap":
			return "AP 不足"
		"out_of_range":
			return "射程外"
		"no_target":
			return "需目标"
		"skill_not_available":
			return "未掌握"
		_:
			return "不可用"


# ---------------------------------------------------------------------------
# 自动战斗循环（按钮启动，逐 tick 推进；_process 只做计时，不重建棋盘）
# ---------------------------------------------------------------------------

func _process(delta: float) -> void:
	if not _auto_mode or _paused:
		return
	if _battle == null or bool(_battle.finished()):
		_auto_mode = false
		return
	_auto_accum += delta
	if _auto_accum < AUTO_STEP_INTERVAL:
		return
	_auto_accum = 0.0
	if int(_battle.ai_step()) != 0:
		_auto_mode = false
		_set_status("自动战斗中断：%s" % String(_battle.last_error()), CINNABAR)
		_refresh_buttons()
		return
	_refresh_all()
	if bool(_battle.finished()):
		_auto_mode = false
		_show_result()


func _on_auto_button() -> void:
	if _battle == null or bool(_battle.finished()):
		return
	_auto_mode = not _auto_mode
	_auto_accum = 0.0
	if _auto_mode:
		_paused = false
		_set_status("自动战斗：每 %.2f 秒执行 1 个 AI 动作（再点一次停止）。" % AUTO_STEP_INTERVAL, GOLD)
	else:
		_set_status("已停止自动战斗。", SMOKE)
	_refresh_buttons()


func _on_pause_button() -> void:
	_paused = not _paused
	_set_status(
		"自动战斗已暂停（手动指令仍可用）。" if _paused else "继续自动战斗。",
		SMOKE
	)


# ---------------------------------------------------------------------------
# 结算
# ---------------------------------------------------------------------------

func _show_result() -> void:
	if _battle == null or _result_visible:
		return
	_result_visible = true
	_auto_mode = false
	var winner := int(_battle.winner())
	var win := winner == 0
	var turns := int(_battle.turns())
	var player_alive := 0
	var enemy_alive := 0
	for info in _unit_infos:
		if int(info.get("hp", 0)) <= 0 or bool(info.get("extracted", false)):
			continue
		if int(info.get("team", 1)) == 0:
			player_alive += 1
		else:
			enemy_alive += 1
	var kind_name: String = KIND_NAMES[clampi(kind, 0, KIND_NAMES.size() - 1)]
	var size_name: String = SIZE_NAMES[clampi(_infer_size_index(), 0, SIZE_NAMES.size() - 1)]
	_result_title.text = "胜" if win else "负"
	_result_title.add_theme_color_override("font_color", GOLD if win else CINNABAR)
	_result_detail.text = "%s · %s　共 %d 回合\n我方存活 %d 人 · 敌方存活 %d 人" % [
		kind_name, size_name, turns, player_alive, enemy_alive,
	]
	_result_text = "%s · %s · %d 回合 · 我方 %d / 敌方 %d" % [
		"胜" if win else "负", size_name, turns, player_alive, enemy_alive,
	]
	_result_overlay.show()
	_set_status("战斗结束：%s（%s）。点「返回世界壳」离开沙盒战。" % [
		"我方胜" if win else "敌方胜", size_name,
	], GOLD if win else CINNABAR)
	_refresh_buttons()


## 返回世界壳：覆盖层模式只发 closed 信号（由 world_shell 释放并保持世界状态）；
## 独立运行时直接切回 world_shell.tscn（Q35 沙盒战，世界状态不变）。
func return_to_world_shell() -> void:
	_result_overlay.hide()
	var result := {
		"winner": int(_battle.winner()) if _battle != null else -1,
		"turns": int(_battle.turns()) if _battle != null else 0,
		"finished": bool(_battle.finished()) if _battle != null else false,
	}
	if get_tree().current_scene == self:
		get_tree().change_scene_to_file("res://scenes/world_shell.tscn")
		return
	closed.emit(result)


# ---------------------------------------------------------------------------
# 退出 / 键盘 / 右键
# ---------------------------------------------------------------------------

func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventKey:
		var key := event as InputEventKey
		if not key.pressed or key.echo:
			return
		match key.keycode:
			KEY_ESCAPE:
				if _mode != MODE_IDLE or _selected_skill >= 0:
					_cancel_mode()
				else:
					return_to_world_shell()
				get_viewport().set_input_as_handled()
			KEY_1, KEY_2, KEY_3, KEY_4:
				if _mode != MODE_SKILL:
					_on_skill_button()
					if _mode != MODE_SKILL:
						return
				var index := int(key.keycode - KEY_1)
				if index < _skill_ids.size():
					_on_skill_row_pressed(int(_skill_ids[index]))
					get_viewport().set_input_as_handled()
			KEY_SPACE:
				press_ai_step()
				get_viewport().set_input_as_handled()
			KEY_F:
				press_auto_battle()
				get_viewport().set_input_as_handled()
	elif event is InputEventMouseButton:
		var button := event as InputEventMouseButton
		if button.pressed and button.button_index == MOUSE_BUTTON_RIGHT:
			_cancel_mode()
			get_viewport().set_input_as_handled()


func _cancel_mode() -> void:
	_mode = MODE_IDLE
	_selected_skill = -1
	_selected_unit_id = int(_battle.current_unit_id()) if _battle != null else -1
	if _hex != null:
		_hex.clear_skill_highlight()
		if _selected_unit_id >= 0:
			_hex.set_highlight(_selected_unit_id)
	_refresh_buttons()
	_refresh_skill_selection()
	_set_status("已取消当前操作。", SMOKE)


# ---------------------------------------------------------------------------
# 小工具
# ---------------------------------------------------------------------------

func _display_unit_info() -> Dictionary:
	if _selected_unit_id >= 0:
		var info := _unit_info(_selected_unit_id)
		if not info.is_empty():
			return info
	var current := int(_battle.current_unit_id()) if _battle != null else -1
	return _unit_info(current)


func _unit_info(unit_id: int) -> Dictionary:
	if _unit_map.has(unit_id):
		return _unit_map[unit_id]
	if _battle == null or unit_id < 0:
		return {}
	var count := int(_battle.unit_count())
	for index in range(count):
		var info = _battle.unit_info(index)
		if int(info.get("id", -1)) == unit_id:
			return info
	return {}


func _unit_at(tile_x: int, tile_y: int) -> Dictionary:
	for info in _unit_infos:
		if int(info.get("x", -1)) == tile_x and int(info.get("y", -1)) == tile_y:
			if int(info.get("hp", 0)) > 0 or bool(info.get("extracted", false)):
				return info
	return {}


func _nearest_enemy_tile(from_info: Dictionary) -> Vector2i:
	var best := Vector2i(-1, -1)
	var best_distance := 0x7FFFFFFF
	for info in _unit_infos:
		if int(info.get("team", 1)) == 0:
			continue
		if int(info.get("hp", 0)) <= 0 or bool(info.get("extracted", false)):
			continue
		var distance: int = _hex.hex_distance(
			int(from_info.get("x", 0)), int(from_info.get("y", 0)),
			int(info.get("x", 0)), int(info.get("y", 0))
		)
		if distance < best_distance:
			best_distance = distance
			best = Vector2i(int(info.get("x", 0)), int(info.get("y", 0)))
	return best


func _infer_size_index() -> int:
	if _battle == null:
		return clampi(battle_size, 0, SIZE_NAMES.size() - 1)
	var width := int(_battle.width())
	var height := int(_battle.height())
	if width == 13 and height == 11:
		return 0
	if width == 21 and height == 17:
		return 2
	return 1


func _weapon_name(weapon_id: int) -> String:
	if weapon_id >= 0 and weapon_id < WEAPON_NAMES.size():
		return String(WEAPON_NAMES[weapon_id])
	return "武器#%d" % weapon_id


func _skill_name(skill_id: int) -> String:
	if skill_id >= 0 and skill_id < SKILL_NAMES.size():
		return String(SKILL_NAMES[skill_id])
	return "战技#%d" % skill_id


func _error_name(code: int) -> String:
	if ERROR_NAMES.has(code):
		return String(ERROR_NAMES[code])
	return "未知错误码 %d" % code


func _set_status(text: String, color: Color = PAPER) -> void:
	_last_status = "状态：" + text
	if _status_label != null:
		_status_label.text = _last_status
		_status_label.add_theme_color_override("font_color", color)


func _set_preview(text: String) -> void:
	_preview_text = text
	if _preview_label != null:
		_preview_label.text = ("预览：" + text) if not text.is_empty() else "预览：—"


# ---------------------------------------------------------------------------
# 供 headless 冒烟 / 截图脚本读取的状态 & 操作
# ---------------------------------------------------------------------------

func hex_view_node() -> Node:
	return _hex


func battle_node():
	return _battle


func timeline_row_count() -> int:
	return _timeline_rows.size()


func status_text() -> String:
	return _last_status


func last_result() -> Dictionary:
	return {"action": _last_action, "code": _last_code, "status": _last_status}


func preview_text() -> String:
	return _preview_text


func result_visible() -> bool:
	return _result_visible


func result_text() -> String:
	return _result_text


func mode_name() -> String:
	match _mode:
		MODE_MOVE:
			return "move"
		MODE_ATTACK:
			return "attack"
		MODE_SKILL:
			return "skill"
		_:
			return "idle"


func selected_skill() -> int:
	return _selected_skill


func unit_snapshot(unit_id: int) -> Dictionary:
	return _unit_info(unit_id)


func unit_at(tile_x: int, tile_y: int) -> Dictionary:
	return _unit_at(tile_x, tile_y)


## 截图用：进入模式 / 选中技能 / 聚焦格子。
func enter_attack_mode() -> void:
	_on_attack_button()


func enter_move_mode() -> void:
	_on_move_button()


func select_skill_for_shot(skill_index: int = 0) -> bool:
	if _skill_ids.is_empty():
		return false
	var index := clampi(skill_index, 0, _skill_ids.size() - 1)
	_on_skill_row_pressed(int(_skill_ids[index]))
	return _mode == MODE_SKILL


func focus_tile_for_shot(tile_x: int, tile_y: int, zoom: float = 1.0) -> void:
	_hex.center_on_tile(tile_x, tile_y, zoom)


func fit_board_for_shot() -> void:
	_fit_board()


func hover_tile_for_shot(tile_x: int, tile_y: int) -> String:
	_on_tile_hovered(tile_x, tile_y)
	return _preview_text
