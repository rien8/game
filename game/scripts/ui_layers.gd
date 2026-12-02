class_name UiLayers
extends RefCounted
## 统一界面层级规范（0–99，允许同级，0 为最底层）。

const MIN_LAYER := 0
const MAX_LAYER := 99

const WORLD_BASE := 0        # 大地图与背景底层
const HUD_BASE := 10         # 常驻贴边 HUD（顶栏 / 天机纪事 / 滤镜 / 底部 Dock）
const HUD_INSPECTOR := 15    # 情境检视卡 / F12 调试面板
const HUD_QUEST := 15        # 右上「部族要务」追踪卡（与检视卡同级，低于主面板）
const HUD_HIGHLIGHT := 20    # 引导高亮框
const PANEL_MAIN := 40       # 首领全屏/大面板（政令坞 / 科技树 / 炼器坊 / 异兽志 / 先遣队）
const TACTICS_OVERLAY := 50  # 演武场 / 战棋覆盖层
const MODAL_DIALOG := 60     # 天道与引导模态弹窗
const SYSTEM_DIALOG := 70    # 系统确认 / 错误弹窗
const TOAST := 80            # 轻量提示
const TOOLTIP := 90          # 全局悬浮词条提示
const DEBUG_TOP := 99        # 最高层调试预留


static func clamp_layer(level: int) -> int:
	return clampi(level, MIN_LAYER, MAX_LAYER)


static func apply_canvas_layer(node: CanvasLayer, level: int) -> void:
	if node == null:
		return
	node.layer = clamp_layer(level)


static func apply_z_index(node: CanvasItem, level: int) -> void:
	if node == null:
		return
	node.z_index = clamp_layer(level)
