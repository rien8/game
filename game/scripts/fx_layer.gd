extends Node2D
class_name FxLayer
## P4.4 天罚 / 聚灵表现层（挂在 world_map.tscn 的 OverlayLayer 下）。
##
## 分工：
##   * 事件驱动：MapRenderer.set_overlay_events() 把 world.events() 转发到 on_events()，
##     本层按 EventKind 生成/更新特效；没有事件时完全静止，**不用 _process 逐帧重建**。
##   * 动画：每个特效只创建一次节点，Spline/Tween 负责显隐、缩放、旋转、压暗、闪烁；
##     云纹本身的时间演化交给 GPU（shader 里的 TIME），CPU 不做逐帧噪声计算。
##   * 坐标：全部使用地图世界像素坐标（格坐标 × 8px，与 map_renderer 完全一致）。
##     特效只读事件里的 pos_x / pos_y，**从不读取或修改实体位置**（A5 视觉不误伤）。
##   * 复用：聚灵按 pos 复用同一个祥云节点；天罚按目标（primary_kind/index）复用劫云，
##     落雷按次生成、0.25s 后回收，最多同时 3 道。
##
## 对外接口：
##   setup(world, tile_px = 8.0)  绑定世界与像素比例
##   set_camera(cam) / camera()   地图 Camera2D（fx 屏幕坐标换算用）
##   on_events(events: Array)     事件批次
##   active_count(kind: String)   "surge" | "tribulation" | "bolt" | "float" | "all"
##   clear_all()                  清空全部特效
##   stats() / last_event_count() / last_event_kinds()  供冒烟断言

const SURGE_SHADER := preload("res://shaders/surge_aura.gdshader")
const TRIBULATION_SHADER := preload("res://shaders/tribulation_cloud.gdshader")

const TILE_PX := 8.0
const WHITE_TEX_SIZE := 4

# core/include/sim/events.h EventKind（只列本层消费的天道事件）。
const EVENT_QI_SURGE_WARNED := 1
const EVENT_QI_SURGE_BURST := 2
const EVENT_QI_SURGE_FADED := 3
const EVENT_TRIBULATION_BEGUN := 4
const EVENT_TRIBULATION_STRUCK := 5
const EVENT_TRIBULATION_RESOLVED := 6

# 时序（秒）：远小于真实天数，只做「看得见」的表现时长。
const SURGE_FADE_IN := 3.0       # 聚灵预警：3 秒闪烁渐入
const SURGE_BURST_HOLD := 6.0    # 聚灵爆发：视觉持续 6 秒（需求允许把 20 秒缩短）
const SURGE_BURST_BRIGHT := 1.9  # 爆发时 shader u_intensity
const SURGE_FADE_OUT := 0.8      # 聚灵消散淡出
const SURGE_MAX_LIFE := 30.0     # 兜底：30 秒没等到 Faded 也自动淡出
const TRIBULATION_WARNING := 7.0 # 劫云预警 7 秒内旋转 / 压暗 / 中央闪烁
const TRIBULATION_FADE_OUT := 1.2
const BOLT_FLASH := 0.25         # 落雷闪白 0.25 秒
const BOLT_MAX_LIVE := 3         # 可叠加 2~3 道
const BOLT_SEGMENTS := 7
const BOLT_SPIN := TAU           # 劫云慢转整圈耗时
const TRIBULATION_SPIN_SECONDS := 24.0

# 设计色板（与 map_renderer / world_shell 同源）。
const JADE := Color("#4EA88F")
const GOLD := Color("#D4B475")
const CINNABAR := Color("#C84B31")
const SMOKE := Color("#9BA0A6")
const PAPER := Color("#F0EBE1")
const BOLT_CORE_COLOR := Color(0.96, 0.98, 1.0, 1.0)
const BOLT_GLOW_COLOR := Color(0.55, 0.68, 1.0, 0.55)

var _world = null
var _tile_px := TILE_PX
var _camera: Camera2D = null
var _white_tex: ImageTexture = null
var _font: Font = null

var _surges: Dictionary = {}        # key Vector2i(格) → entry
var _tribulations: Dictionary = {}  # key String(目标) → entry
var _bolts: Array = []              # Node2D，最多 BOLT_MAX_LIVE 道
var _floats: Array = []             # 飘字 Label
# 对象型 Tween 回调不能用 bind(节点)（节点先释放会让 Tween 回调类型转换报错），
# 统一按实例 id 记账，释放节点前先 kill 对应 Tween。
var _bolt_tweens: Dictionary = {}   # bolt instance_id → Tween
var _float_tweens: Dictionary = {}  # label instance_id → Tween

# 冒烟 / 调试统计。
var _last_event_count := 0
var _last_event_kinds := PackedInt32Array()
var _last_event_tick := -1
var _total_events := 0
var _surge_events := 0
var _tribulation_events := 0
var _bolt_events := 0

var _rng := RandomNumberGenerator.new()


func _ready() -> void:
	# 特效画在迷雾 / 地图边框之上：天象是"天"的层面，不应被迷雾完全吃掉。
	z_as_relative = true
	z_index = 3
	_rng.seed = 0x5A17  # 固定种子：截图与冒烟里落雷形状可复现。
	_ensure_white_texture()


func _exit_tree() -> void:
	clear_all()


# ---------------------------------------------------------------------------
# 对外接口
# ---------------------------------------------------------------------------
## 绑定世界与「每格多少像素」（与 map_renderer.TILE_PX 一致）。
func setup(world, tile_px: float = TILE_PX) -> void:
	_world = world
	if tile_px > 0.0:
		_tile_px = tile_px
	_ensure_white_texture()


func set_camera(cam: Camera2D) -> void:
	_camera = cam


## 地图 Camera2D；未显式注入时退回视口当前相机。
func camera() -> Camera2D:
	if _camera == null and is_inside_tree():
		_camera = get_viewport().get_camera_2d()
	return _camera


## 消费一个事件批次（world.events() / 冒烟合成事件）。
## 只按 kind 生成或更新特效；未知 kind 忽略。
func on_events(events: Array) -> void:
	_last_event_count = events.size()
	_last_event_kinds = PackedInt32Array()
	_last_event_kinds.resize(events.size())
	for index in range(events.size()):
		var raw = events[index]
		if raw is not Dictionary:
			continue
		var event: Dictionary = raw
		var kind := int(event.get("kind", 0))
		_last_event_kinds[index] = kind
		_last_event_tick = int(event.get("tick", _last_event_tick))
		_total_events += 1
		match kind:
			EVENT_QI_SURGE_WARNED:
				_surge_events += 1
				_apply_surge(event)
			EVENT_QI_SURGE_BURST:
				_surge_events += 1
				_apply_surge(event)
			EVENT_QI_SURGE_FADED:
				_surge_events += 1
				_fade_surge(event)
			EVENT_TRIBULATION_BEGUN:
				_tribulation_events += 1
				_begin_tribulation(event)
			EVENT_TRIBULATION_STRUCK:
				_tribulation_events += 1
				_bolt_events += 1
				_strike_tribulation(event)
			EVENT_TRIBULATION_RESOLVED:
				_tribulation_events += 1
				_resolve_tribulation(event)
			_:
				pass


## 当前存活的特效数量（冒烟断言用）。
##   "surge"        祥云光晕（含渐入 / 爆发 / 淡出中，淡出结束才归零）
##   "tribulation"  劫云（Begun 出现，Resolved 淡出结束归零）
##   "bolt"         落雷（Struck 立即 +1，0.25 秒闪白后归零）
##   "float"        飘字
##   "all"          以上总和
func active_count(kind: String) -> int:
	match kind:
		"surge":
			return _surges.size()
		"tribulation":
			return _tribulations.size()
		"bolt":
			return _bolts.size()
		"float":
			return _floats.size()
		"all":
			return _surges.size() + _tribulations.size() + _bolts.size() + _floats.size()
		_:
			return 0


func last_event_count() -> int:
	return _last_event_count


func last_event_kinds() -> PackedInt32Array:
	return _last_event_kinds


func last_event_tick() -> int:
	return _last_event_tick


func total_event_count() -> int:
	return _total_events


## 当前落雷的世界像素坐标（冒烟用于验证「只落在事件 pos」）。
func bolt_positions() -> Array:
	var result: Array = []
	for bolt in _bolts:
		if is_instance_valid(bolt):
			result.append((bolt as Node2D).position)
	return result


## 当前祥云中心（调试 / 冒烟）。
func surge_positions() -> Array:
	var result: Array = []
	for entry in _surges.values():
		result.append((entry["root"] as Node2D).position)
	return result


## 当前劫云中心（调试 / 冒烟）。
func tribulation_positions() -> Array:
	var result: Array = []
	for entry in _tribulations.values():
		result.append((entry["root"] as Node2D).position)
	return result


func stats() -> Dictionary:
	return {
		"surge": _surges.size(),
		"tribulation": _tribulations.size(),
		"bolt": _bolts.size(),
		"float": _floats.size(),
		"last_event_count": _last_event_count,
		"total_events": _total_events,
		"surge_events": _surge_events,
		"tribulation_events": _tribulation_events,
		"bolt_events": _bolt_events,
	}


## 清空全部特效并解除 Tween（切场景 / 冒烟复位用）。
func clear_all() -> void:
	for key in _surges.keys():
		_free_entry(_surges[key])
	_surges.clear()
	for key in _tribulations.keys():
		_free_entry(_tribulations[key])
	_tribulations.clear()
	for tween in _bolt_tweens.values():
		if tween is Tween and (tween as Tween).is_valid():
			(tween as Tween).kill()
	_bolt_tweens.clear()
	for tween in _float_tweens.values():
		if tween is Tween and (tween as Tween).is_valid():
			(tween as Tween).kill()
	_float_tweens.clear()
	for bolt in _bolts:
		if is_instance_valid(bolt):
			(bolt as Node).queue_free()
	_bolts.clear()
	for label in _floats:
		if is_instance_valid(label):
			(label as Node).queue_free()
	_floats.clear()


# ---------------------------------------------------------------------------
# 聚灵：祥云光晕（Warned → 渐入 / Burst → 变亮 + 扩散环 / Faded → 淡出删除）
# ---------------------------------------------------------------------------
func _apply_surge(event: Dictionary) -> void:
	var key := _event_tile(event)
	var radius_tiles := maxf(float(int(event.get("value", 0))), 2.0)
	var entry: Dictionary
	if _surges.has(key):
		entry = _surges[key]
		_resize_surge(entry, radius_tiles)
	else:
		entry = _make_surge(key, radius_tiles)
		_surges[key] = entry
	var kind := int(event.get("kind", 0))
	if kind == EVENT_QI_SURGE_BURST:
		_burst_surge(entry)
	else:
		_warn_surge(entry)


func _make_surge(key: Vector2i, radius_tiles: float) -> Dictionary:
	var root := Node2D.new()
	root.name = "Surge_%d_%d" % [key.x, key.y]
	root.position = _tile_to_px(key)
	add_child(root)

	var halo := Sprite2D.new()
	halo.texture = _white_tex
	halo.centered = true
	halo.modulate = Color(1.0, 1.0, 1.0, 0.0)
	var material := ShaderMaterial.new()
	material.shader = SURGE_SHADER
	material.set_shader_parameter("u_alpha", 1.0)
	material.set_shader_parameter("u_intensity", 0.55)
	material.set_shader_parameter("u_pulse", 0.0)
	halo.material = material
	root.add_child(halo)

	var entry := {
		"root": root,
		"halo": halo,
		"material": material,
		"tweens": [],
		"state": "new",
		"radius": radius_tiles,
		"key": key,
	}
	_resize_surge(entry, radius_tiles)
	return entry


func _resize_surge(entry: Dictionary, radius_tiles: float) -> void:
	entry["radius"] = radius_tiles
	var size_px := maxf(radius_tiles * _tile_px * 3.2, 54.0)
	(entry["halo"] as Sprite2D).scale = Vector2.ONE * (size_px / float(WHITE_TEX_SIZE))


func _warn_surge(entry: Dictionary) -> void:
	_kill_tweens(entry)
	var halo: Sprite2D = entry["halo"]
	halo.modulate.a = 0.0
	entry["material"].set_shader_parameter("u_intensity", 0.55)
	entry["state"] = "warn"

	var fade_in := create_tween()
	fade_in.tween_property(halo, "modulate:a", 1.0, SURGE_FADE_IN)
	entry["tweens"].append(fade_in)

	# 3 秒渐入期间闪烁：shader 脉冲参数来回 4 趟。
	var blink := create_tween()
	blink.set_loops(4)
	blink.tween_method(
		Callable(self, "_tween_shader").bind(entry["material"], "u_pulse"), 0.0, 1.0, 0.38
	)
	blink.tween_method(
		Callable(self, "_tween_shader").bind(entry["material"], "u_pulse"), 1.0, 0.0, 0.38
	)
	entry["tweens"].append(blink)


func _burst_surge(entry: Dictionary) -> void:
	_kill_tweens(entry)
	var halo: Sprite2D = entry["halo"]
	var material: ShaderMaterial = entry["material"]
	halo.modulate.a = 1.0
	material.set_shader_parameter("u_intensity", SURGE_BURST_BRIGHT)
	material.set_shader_parameter("u_pulse", 0.0)
	entry["state"] = "burst"

	var pulse := create_tween()
	var base_scale := halo.scale
	pulse.tween_property(halo, "scale", base_scale * 1.06, 0.45)
	pulse.tween_property(halo, "scale", base_scale, 0.85)
	entry["tweens"].append(pulse)

	_spawn_surge_rings(entry)
	# 飘字放在祥云正上方，避免压在光晕 / 光环上。
	var float_y := maxf(float(entry["radius"]) * _tile_px * 0.9 + 16.0, 44.0)
	_spawn_float((entry["root"] as Node2D).position - Vector2(0.0, float_y), "灵气汇聚", JADE)

	# 视觉上爆发持续 6 秒后回落到常亮祥云（真实 Faded 事件随后淡出）。
	var hold := create_tween()
	hold.tween_interval(SURGE_BURST_HOLD)
	hold.tween_method(
		Callable(self, "_tween_shader").bind(material, "u_intensity"),
		SURGE_BURST_BRIGHT, 0.75, 1.2
	)
	entry["tweens"].append(hold)

	# 兜底寿命：事件丢失时不至于永久占位。
	var life := create_tween()
	life.tween_interval(SURGE_MAX_LIFE)
	life.tween_callback(_auto_fade_surge.bind(entry["key"]))
	entry["tweens"].append(life)


func _spawn_surge_rings(entry: Dictionary) -> void:
	var radius_px := maxf(float(entry["radius"]) * _tile_px * 0.55, 10.0)
	var root: Node2D = entry["root"]
	for index in range(3):
		var ring := Line2D.new()
		ring.points = _circle_points(Vector2.ZERO, radius_px, 40)
		ring.width = 2.0
		ring.default_color = Color(JADE.r, JADE.g, JADE.b, 0.0)
		ring.antialiased = true
		root.add_child(ring)

		var tween := create_tween()
		tween.tween_interval(0.18 * float(index))
		tween.tween_callback(_show_ring.bind(ring))
		tween.tween_property(ring, "scale", Vector2.ONE * 1.9, 1.4)
		tween.parallel().tween_property(ring, "modulate:a", 0.0, 1.4)
		tween.tween_callback(_retire_ring.bind(ring))
		# 记进 entry：祥云淡出/清空时先 kill，避免节点已释放后回调炸类型转换。
		(entry["tweens"] as Array).append(tween)

func _show_ring(ring: Line2D) -> void:
	if not is_instance_valid(ring):
		return
	ring.modulate.a = 1.0
	ring.default_color = Color(JADE.r, JADE.g, JADE.b, 0.85)


func _retire_ring(ring: Line2D) -> void:
	if is_instance_valid(ring):
		ring.queue_free()


func _auto_fade_surge(key: Vector2i) -> void:
	if not _surges.has(key):
		return
	_fade_surge_key(key)


func _fade_surge(event: Dictionary) -> void:
	_fade_surge_key(_event_tile(event))


func _fade_surge_key(key: Vector2i) -> void:
	if not _surges.has(key):
		return
	var entry: Dictionary = _surges[key]
	_kill_tweens(entry)
	entry["state"] = "fading"
	(entry["material"] as ShaderMaterial).set_shader_parameter("u_intensity", 0.85)
	var tween := create_tween()
	tween.tween_property(entry["halo"], "modulate:a", 0.0, SURGE_FADE_OUT)
	tween.tween_callback(_remove_surge.bind(key))
	entry["tweens"].append(tween)


func _remove_surge(key: Vector2i) -> void:
	if not _surges.has(key):
		return
	var entry: Dictionary = _surges[key]
	_surges.erase(key)
	_free_entry(entry)


# ---------------------------------------------------------------------------
# 天罚：劫云（Begun → 7 秒旋转/压暗/中央闪烁；Resolved → 消散）
# ---------------------------------------------------------------------------
func _begin_tribulation(event: Dictionary) -> void:
	var key := _tribulation_key(event)
	var pos := _event_center_px(event)
	if _tribulations.has(key):
		# 同一目标重复 Begun：复用节点，只校正位置并重播预警。
		var existing: Dictionary = _tribulations[key]
		(existing["root"] as Node2D).position = pos
		existing["pos"] = pos
		_animate_tribulation(existing)
		return
	var entry := _make_tribulation(pos, int(event.get("value", 1)))
	entry["key"] = key
	_tribulations[key] = entry
	_animate_tribulation(entry)
	_spawn_float(pos - Vector2(0.0, 92.0), "劫云压顶", CINNABAR)


func _make_tribulation(pos: Vector2, bolt_count: int) -> Dictionary:
	_ensure_white_texture()
	var root := Node2D.new()
	root.name = "Tribulation"
	root.position = pos
	add_child(root)

	var cloud := Sprite2D.new()
	cloud.texture = _white_tex
	var cloud_px := 120.0 + 18.0 * float(clampi(bolt_count, 1, 3))
	cloud.scale = Vector2.ONE * (cloud_px / float(WHITE_TEX_SIZE))
	var material := ShaderMaterial.new()
	material.shader = TRIBULATION_SHADER
	material.set_shader_parameter("u_alpha", 1.0)
	material.set_shader_parameter("u_charge", 0.0)
	material.set_shader_parameter("u_flash", 0.0)
	cloud.material = material
	root.add_child(cloud)

	# 云心：加色混合的小光核，Tween 驱动「中央闪烁」。
	var core := Sprite2D.new()
	core.texture = _white_tex
	core.scale = Vector2.ONE * (20.0 / float(WHITE_TEX_SIZE))
	core.modulate = Color(0.55, 0.35, 0.85, 0.15)
	var add_material := CanvasItemMaterial.new()
	add_material.blend_mode = CanvasItemMaterial.BLEND_MODE_ADD
	core.material = add_material
	root.add_child(core)

	return {
		"root": root,
		"cloud": cloud,
		"core": core,
		"material": material,
		"tweens": [],
		"state": "warning",
		"pos": pos,
		"key": "",
	}


func _animate_tribulation(entry: Dictionary) -> void:
	_kill_tweens(entry)
	var root: Node2D = entry["root"]
	var material: ShaderMaterial = entry["material"]
	var core: Sprite2D = entry["core"]
	root.modulate.a = 1.0
	root.rotation = 0.0
	material.set_shader_parameter("u_charge", 0.0)
	material.set_shader_parameter("u_flash", 0.0)
	entry["state"] = "warning"

	# 慢速整圈旋转（GPU 之外只有 transform，无逐帧节点重建）。
	var spin := create_tween()
	spin.tween_property(root, "rotation", BOLT_SPIN, TRIBULATION_SPIN_SECONDS)
	spin.set_loops()
	entry["tweens"].append(spin)

	# 7 秒预警：云团逐步压暗。
	var charge := create_tween()
	charge.tween_method(
		Callable(self, "_tween_shader").bind(material, "u_charge"), 0.0, 1.0, TRIBULATION_WARNING
	)
	entry["tweens"].append(charge)

	# 中央闪烁：云核呼吸。
	var flash := create_tween()
	flash.set_loops()
	flash.tween_property(core, "modulate:a", 0.85, 0.32)
	flash.tween_property(core, "modulate:a", 0.12, 0.42)
	entry["tweens"].append(flash)


func _flash_tribulation(entry: Dictionary) -> void:
	var material: ShaderMaterial = entry["material"]
	var core: Sprite2D = entry["core"]
	material.set_shader_parameter("u_flash", 1.0)
	core.modulate.a = 1.0
	var tween := create_tween()
	tween.tween_method(
		Callable(self, "_tween_shader").bind(material, "u_flash"), 1.0, 0.0, 0.45
	)
	tween.parallel().tween_property(core, "modulate:a", 0.2, 0.45)
	entry["tweens"].append(tween)


func _resolve_tribulation(event: Dictionary) -> void:
	var key := _tribulation_key(event)
	if not _tribulations.has(key):
		# 合成事件可能没带目标，退化到唯一/最近的劫云。
		if _tribulations.size() == 1:
			key = String(_tribulations.keys()[0])
		else:
			return
	var entry: Dictionary = _tribulations[key]
	_kill_tweens(entry)
	entry["state"] = "resolved"
	var tween := create_tween()
	tween.tween_property(entry["root"], "modulate:a", 0.0, TRIBULATION_FADE_OUT)
	tween.tween_callback(_remove_tribulation.bind(key))
	entry["tweens"].append(tween)
	_spawn_float((entry["pos"] as Vector2) - Vector2(0.0, 70.0), "劫云散去", SMOKE)


func _remove_tribulation(key: String) -> void:
	if not _tribulations.has(key):
		return
	var entry: Dictionary = _tribulations[key]
	_tribulations.erase(key)
	_free_entry(entry)


# ---------------------------------------------------------------------------
# 天罚：落雷（Struck → 屏幕上方向目标劈下，0.25s 闪白；只落在事件目标位置）
# ---------------------------------------------------------------------------
func _strike_tribulation(event: Dictionary) -> void:
	var pos := _resolve_tribulation_position(event)
	if pos.x < -1000.0:
		return
	var key := _tribulation_key(event)
	if _tribulations.has(key):
		_flash_tribulation(_tribulations[key])
	_spawn_bolt(pos)
	_spawn_float(pos - Vector2(0.0, 18.0), "天雷", PAPER)


## 落雷位置：优先用事件 pos；真实 sim 的 Struck/Resolved 事件 pos=(0,0) 是哨兵
## （见 core/src/sim/world_sim.cpp step_heaven），此时回落到该目标 Begun 时记录的
## 劫云锚点——绝不去读实体位置（A5）。
func _resolve_tribulation_position(event: Dictionary) -> Vector2:
	var key := _tribulation_key(event)
	if _tribulations.has(key):
		return _tribulations[key]["pos"]
	var tile_x := int(event.get("pos_x", 0))
	var tile_y := int(event.get("pos_y", 0))
	if tile_x != 0 or tile_y != 0:
		return _event_center_px(event)
	if not _tribulations.is_empty():
		var keys := _tribulations.keys()
		return _tribulations[keys[keys.size() - 1]]["pos"]
	return Vector2(-100000.0, -100000.0)


func _spawn_bolt(pos: Vector2) -> void:
	while _bolts.size() >= BOLT_MAX_LIVE:
		var oldest = _bolts.pop_front()
		if is_instance_valid(oldest):
			var oldest_id: int = (oldest as Node).get_instance_id()
			if _bolt_tweens.has(oldest_id):
				var old_tween: Tween = _bolt_tweens[oldest_id]
				if old_tween.is_valid():
					old_tween.kill()
				_bolt_tweens.erase(oldest_id)
			(oldest as Node).queue_free()

	var bolt := Node2D.new()
	bolt.name = "Bolt"
	bolt.position = pos
	bolt.z_index = 4
	add_child(bolt)

	var points := _bolt_points()
	var glow := Line2D.new()
	glow.points = points
	glow.width = 9.0
	glow.default_color = BOLT_GLOW_COLOR
	glow.antialiased = true
	bolt.add_child(glow)

	var core := Line2D.new()
	core.points = points
	core.width = 3.0
	core.default_color = BOLT_CORE_COLOR
	core.antialiased = true
	bolt.add_child(core)

	# 落点雷环。
	var impact := Line2D.new()
	impact.points = _circle_points(Vector2.ZERO, 12.0, 24)
	impact.width = 2.4
	impact.default_color = Color(0.85, 0.90, 1.0, 0.85)
	impact.antialiased = true
	bolt.add_child(impact)

	var tween := create_tween()
	tween.tween_property(bolt, "modulate:a", 0.0, BOLT_FLASH)
	tween.tween_callback(_retire_bolt.bind(bolt))
	_bolt_tweens[bolt.get_instance_id()] = tween
	_bolts.append(bolt)


func _bolt_points() -> PackedVector2Array:
	var points := PackedVector2Array()
	var top := Vector2(
		_rng.randf_range(-20.0, 20.0),
		-_rng.randf_range(150.0, 240.0)
	)
	points.append(top)
	for index in range(1, BOLT_SEGMENTS):
		var t := float(index) / float(BOLT_SEGMENTS)
		var spread := 22.0 * (1.0 - t)
		points.append(Vector2(_rng.randf_range(-spread, spread), lerpf(top.y, 0.0, t)))
	points.append(Vector2.ZERO)
	return points


func _retire_bolt(bolt: Node2D) -> void:
	if not is_instance_valid(bolt):
		return
	_bolt_tweens.erase(bolt.get_instance_id())
	_bolts.erase(bolt)
	bolt.queue_free()


# ---------------------------------------------------------------------------
# 飘字（短文本上浮淡出；不参与地图逻辑）
# ---------------------------------------------------------------------------
func _spawn_float(pos: Vector2, text: String, color: Color) -> void:
	var label := Label.new()
	label.text = text
	label.size = Vector2(100.0, 22.0)
	label.position = pos - Vector2(50.0, 11.0)
	label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
	label.z_index = 5
	label.add_theme_font_override("font", _ensure_font())
	label.add_theme_font_size_override("font_size", 13)
	label.add_theme_color_override("font_color", color)
	label.add_theme_constant_override("outline_size", 2)
	label.add_theme_color_override("font_outline_color", Color(0.03, 0.04, 0.05, 0.82))
	label.modulate.a = 0.0
	add_child(label)
	_floats.append(label)

	var tween := create_tween()
	tween.tween_property(label, "modulate:a", 1.0, 0.15)
	tween.parallel().tween_property(label, "position:y", label.position.y - 26.0, 1.5)
	tween.tween_property(label, "modulate:a", 0.0, 0.7)
	tween.tween_callback(_retire_float.bind(label))
	_float_tweens[label.get_instance_id()] = tween


func _retire_float(label: Label) -> void:
	if not is_instance_valid(label):
		return
	_float_tweens.erase(label.get_instance_id())
	_floats.erase(label)
	label.queue_free()


# ---------------------------------------------------------------------------
# 工具
# ---------------------------------------------------------------------------
func _ensure_white_texture() -> void:
	if _white_tex != null:
		return
	var image := Image.create(WHITE_TEX_SIZE, WHITE_TEX_SIZE, false, Image.FORMAT_RGBA8)
	image.fill(Color.WHITE)
	_white_tex = ImageTexture.create_from_image(image)


func _ensure_font() -> Font:
	if _font != null:
		return _font
	var system_font := SystemFont.new()
	system_font.font_names = PackedStringArray([
		"Microsoft YaHei", "PingFang SC", "Noto Sans CJK SC", "SimHei", "SimSun", "sans-serif",
	])
	system_font.allow_system_fallback = true
	_font = system_font
	return _font


func _event_tile(event: Dictionary) -> Vector2i:
	return Vector2i(int(event.get("pos_x", 0)), int(event.get("pos_y", 0)))


func _tile_to_px(tile: Vector2i) -> Vector2:
	return Vector2(
		(float(tile.x) + 0.5) * _tile_px,
		(float(tile.y) + 0.5) * _tile_px
	)


func _event_center_px(event: Dictionary) -> Vector2:
	return _tile_to_px(_event_tile(event))


## 天罚按「目标」复用：同一目标（Human/Beast + index）只有一个劫云；
## 没有目标字段的合成事件退化为按格坐标区分。
func _tribulation_key(event: Dictionary) -> String:
	var primary_kind := int(event.get("primary_kind", 0))
	var primary_index := int(event.get("primary_index", 0))
	if primary_kind != 0 or primary_index != 0:
		return "target:%d:%d" % [primary_kind, primary_index]
	return "tile:%d:%d" % [int(event.get("pos_x", 0)), int(event.get("pos_y", 0))]


func _circle_points(center: Vector2, radius: float, segments: int) -> PackedVector2Array:
	var points := PackedVector2Array()
	points.resize(segments)
	for index in range(segments):
		var angle := TAU * float(index) / float(segments)
		points[index] = center + Vector2(cos(angle), sin(angle)) * radius
	return points


func _tween_shader(value: float, material: ShaderMaterial, param: String) -> void:
	if is_instance_valid(material):
		material.set_shader_parameter(param, value)


func _kill_tweens(entry: Dictionary) -> void:
	var tweens: Array = entry.get("tweens", [])
	for tween in tweens:
		if tween is Tween and (tween as Tween).is_valid():
			(tween as Tween).kill()
	tweens.clear()
	entry["tweens"] = tweens


func _free_entry(entry: Dictionary) -> void:
	_kill_tweens(entry)
	var root: Node = entry.get("root", null)
	if root != null and is_instance_valid(root):
		root.queue_free()
