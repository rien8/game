class_name TutorialGlossary
extends RefCounted
## 专有名词悬浮辞典：为引导文案与核心面板提供一句话白话释义。

const TERMS := {
	"聚灵": "聚灵：天地清气与灵植在野外周期汇聚的机缘之地，能滋养灵气并引来异兽争夺。",
	"煞气": "煞气：荒野浊气与血战积怨所凝，过浓会削弱族人状态并诱发狂暴异兽。",
	"天罚": "天罚：强者或异兽突破桎梏时引动的雷劫，仅锁定渡劫个体，绝不会劈毁聚落建筑。",
	"空器之躯": "空器之躯：洪荒人族本无固定职业与天赋上限，全凭所持兵器与铭刻血脉/兽纹定型。",
	"先遣者": "先遣者：由主聚落抽调精锐与粮草组建的开拓小队，可奔赴荒野良地建立分聚落。",
	"弑兽夺能": "弑兽夺能：猎杀山海异兽后取其兽血、骨角与内丹，用于锻造神兵或铭刻强化族人。",
	"灵气": "灵气：天地清灵之气，滋养聚落与灵植；高灵气区域更易诞生天材地宝与高阶异兽。",
}

const ORDERED_TERMS := [
	"聚灵",
	"煞气",
	"天罚",
	"空器之躯",
	"先遣者",
	"弑兽夺能",
	"灵气",
]


static func get_definition(term: String) -> String:
	return String(TERMS.get(term, ""))


static func decorate_bbcode(text: String) -> String:
	var result := text
	for term in ORDERED_TERMS:
		if result.contains(term):
			var link := "[url=glossary:%s][color=#D4B475][u]%s[/u][/color][/url]" % [term, term]
			result = result.replace(term, link)
	return result


static func extract_tooltip_summary(text: String) -> String:
	var lines := PackedStringArray()
	for term in ORDERED_TERMS:
		if text.contains(term):
			lines.append(String(TERMS[term]))
	return "\n".join(lines)


static func apply_tooltip(control: Control, terms: PackedStringArray, base_tip: String = "") -> void:
	if control == null:
		return
	var parts := PackedStringArray()
	if not base_tip.is_empty():
		parts.append(base_tip)
	for term in terms:
		var def := get_definition(String(term))
		if not def.is_empty():
			parts.append(def)
	if not parts.is_empty():
		attach_text(control, "\n".join(parts))


static func attach_text(control: Control, text: String) -> void:
	if control == null:
		return
	var tree: SceneTree = control.get_tree() if control.is_inside_tree() else (Engine.get_main_loop() as SceneTree)
	if tree != null and tree.root != null:
		var mgr := tree.root.get_node_or_null("TutorialManager")
		if mgr != null and mgr.has_method("attach_hover_tooltip"):
			mgr.attach_hover_tooltip(control, text)
			return
	control.tooltip_text = text
