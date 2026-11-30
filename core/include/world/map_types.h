#pragma once

#include <cstdint>
#include <string_view>

namespace core::world {

inline constexpr uint32_t DEFAULT_MAP_WIDTH = 128;
inline constexpr uint32_t DEFAULT_MAP_HEIGHT = 128;
inline constexpr uint32_t CHUNK_SIZE = 16;
inline constexpr uint32_t TICKS_PER_YEAR = 360;

enum class MapError : uint8_t {
	InvalidDimensions = 0,
	OutOfBounds,
	UnpassableTerrain,
	InvalidSettlementTransition,
	GenerationFailed,
};

[[nodiscard]] constexpr std::string_view to_string(MapError err) noexcept {
	switch (err) {
		case MapError::InvalidDimensions: return "InvalidDimensions";
		case MapError::OutOfBounds: return "OutOfBounds";
		case MapError::UnpassableTerrain: return "UnpassableTerrain";
		case MapError::InvalidSettlementTransition: return "InvalidSettlementTransition";
		case MapError::GenerationFailed: return "GenerationFailed";
	}
	return "Unknown";
}

// 底层 6 类生态地形
enum class Biome : uint8_t {
	Water = 0,         // 水域：湖泊与蜿蜒河流，不可通行，无陆生食物
	Wasteland = 1,     // 荒地：干旱龟裂黄土，完全无食物产出
	Plains = 2,        // 普通草原：疏草平原，草类较高、肉类较低
	LushGrassland = 3, // 富饶草地：水草丰美，草类极高、肉类中等
	Forest = 4,        // 森林：底图林草 + 立面树簇，肉类最高、草类中等
	Mountain = 5,      // 山脉：底图山石 + 立面群峰，肉类中低、草类极低
};

// 人类聚落四阶段状态机
enum class SettlementState : uint8_t {
	None = 0,
	SmallActive = 1, // 初建小型聚落（茅屋与篝火）
	LargeActive = 2, // 繁荣大型聚落（木栅栏围合村寨）
	SmallRuined = 3, // 小型聚落破败废墟
	LargeRuined = 4, // 大型聚落破败废墟
};

// 地表特殊状态位掩码
namespace SurfaceFlag {
	inline constexpr uint8_t NONE = 0u;
	inline constexpr uint8_t SPIRIT_VEIN = 1u << 0;     // 灵脉奇观
	inline constexpr uint8_t BLIGHT_RIFT = 1u << 1;     // 煞气裂隙源头
	inline constexpr uint8_t BLIGHT_SCORCHED = 1u << 2; // 重度煞气焦土
	inline constexpr uint8_t RIFT_SUPPRESSED = 1u << 3; // 裂隙被天雷暂时封印
	inline constexpr uint8_t SANCTUARY = 1u << 4;       // 上古结界（灵脉域出生保底）
	inline constexpr uint8_t RELIC_SITE = 1u << 5;      // 古战场遗骸（瘴渊域出生保底）
	inline constexpr uint8_t HOT_SPRING = 1u << 6;      // 地热温泉眼（瘴渊域出生保底）
	inline constexpr uint8_t ORE_DEPOSIT = 1u << 7;     // 露天矿脉（山林域出生保底）
}

// 2.5D 立面地物簇种类（顺序与 props_atlas.png 3x3 索引 0..8 严格对齐）
enum class PropKind : uint8_t {
	MountainInk = 0,
	MountainCluster = 1,
	ForestEvergreen = 2,
	ForestAutumnPine = 3,
	SpiritCrystal = 4,
	SettlementSmall = 5,
	SettlementLarge = 6,
	SettlementRuinedS = 7,
	SettlementRuinedL = 8,
};

enum class ActivityKind : uint8_t {
	Overgraze = 0, // 过度采食/啃噬（加速草地退化为普通草原/荒地）
	Deforest = 1,  // 伐木开垦（加速森林退化为草原）
	Trample = 2,   // 踩踏践踏（加速草地/森林向荒地退化）
	Fertilize = 3, // 休养生息/灵兽瑞泽（加速荒地/草原向富饶草地/森林演替）
};

enum class DivineMapPower : uint8_t {
	GatherQi = 0,      // 聚灵：注入灵气与水汽，催生灵脉与生态复苏
	HeavenThunder = 1, // 天雷：净煞封隙，内圈林木焦毁
};

enum class MapCalamityKind : uint8_t {
	BlightEruption = 0,   // 煞潮喷发
	GreatDrought = 1,     // 赤地大旱
	Deluge = 2,           // 洪泽漫溢
	MountainUpheaval = 3, // 地龙翻身/山崩
};

enum class MapOverlayMode : uint8_t {
	Combined = 0,
	Qi = 1,
	Blight = 2,
	HerbFood = 3,
	MeatFood = 4,
};

enum class MapChangeReason : uint8_t {
	NaturalSuccession = 0,
	ActivityPressure = 1,
	SettlementFounded = 2,
	SettlementUpgraded = 3,
	SettlementDowngraded = 4,
	SettlementRuined = 5,
	SettlementAssimilated = 6,
	DivineIntervention = 7,
	SpiritVeinPulse = 8,
	BlightErosion = 9,
	Calamity = 10,
};

struct MapTile {
	Biome biome = Biome::Plains;
	SettlementState settlement = SettlementState::None;
	uint8_t surface_flags = SurfaceFlag::NONE;
	Biome target_biome = Biome::Plains;

	float elevation = 0.5f;
	float moisture = 0.5f;
	float qi = 25.0f;
	float blight = 0.0f;

	float herb_food = 0.0f;
	float meat_food = 0.0f;

	float succession_progress = 0.0f;
	float settlement_decay = 0.0f;
	uint16_t rift_suppress_ticks = 0;
	uint32_t owner_settlement_id = 0;
};

struct MapPropInstance {
	PropKind kind = PropKind::ForestEvergreen;
	float world_x = 0.0f;
	float world_y = 0.0f;
	float scale = 1.0f;
	bool flip_x = false;
	uint16_t anchor_tx = 0;
	uint16_t anchor_ty = 0;
};

struct MapChangeRecord {
	uint64_t tick = 0;
	uint32_t year = 1;
	uint16_t x = 0;
	uint16_t y = 0;
	Biome old_biome = Biome::Plains;
	Biome new_biome = Biome::Plains;
	SettlementState old_settlement = SettlementState::None;
	SettlementState new_settlement = SettlementState::None;
	MapChangeReason reason = MapChangeReason::NaturalSuccession;
};

struct MapRevisions {
	uint64_t terrain_revision = 0;
	uint64_t prop_revision = 0;
	uint64_t dirty_chunk_mask = 0;
	// 地图分块 > 64 时，dirty_chunk_mask 装不下，置位表示“掩码已截断”（调用方应回退到整图刷新）
	bool dirty_chunks_truncated = false;
};

struct MapSummaryStats {
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t water_tiles = 0;
	uint32_t wasteland_tiles = 0;
	uint32_t plains_tiles = 0;
	uint32_t lush_tiles = 0;
	uint32_t forest_tiles = 0;
	uint32_t mountain_tiles = 0;
	uint32_t active_settlements = 0;
	uint32_t ruined_settlements = 0;
	uint32_t spirit_veins = 0;
	uint32_t blight_rifts = 0;
	uint32_t min_land_patch_tiles = 0;
	float main_land_ratio = 0.0f;
	double total_herb_food = 0.0;
	double total_meat_food = 0.0;
};

} // namespace core::world
