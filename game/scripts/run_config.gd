class_name RunConfig
extends RefCounted
## P4.1 主菜单 → 世界壳的开局参数（只在一局开始时写入，跨场景保留）。

const DEFAULT_FATE_POINTS := 100
const RANDOM_DOMAIN_BONUS := 25

## 出生域：0..4 对应 DOMAIN_DEFS，-1 = 随机出生域（额外 +25 气运）。
static var domain: int = 0
static var scale: int = 1
static var population: int = 15
static var difficulty: int = 1
static var seed_value: int = 0
static var skip_tutorial: bool = false

## 天命气运收支（口径与 core::sim::validate_start_config 一致）。
static var fate_granted: int = DEFAULT_FATE_POINTS
static var fate_spent: int = 0
static var fate_remaining: int = DEFAULT_FATE_POINTS
## 已消费的 FATE_OPTION_DEFS 下标（P4.1 仅记录，桥接 create() 尚未透传）。
static var fate_option_indices: PackedInt32Array = PackedInt32Array()


## 是否随机出生域。
static func is_random_domain() -> bool:
	return domain < 0


## 重置为默认开局（主菜单启动时调用）。
static func reset() -> void:
	domain = 0
	scale = 1
	population = 15
	difficulty = 1
	seed_value = 0
	skip_tutorial = false
	fate_granted = DEFAULT_FATE_POINTS
	fate_spent = 0
	fate_remaining = DEFAULT_FATE_POINTS
	fate_option_indices = PackedInt32Array()
