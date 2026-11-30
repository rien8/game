#pragma once

// AI 天道的事件类型数据 (plan §2.2): 随机聚灵 QiSurge + 个体天罚 Tribulation.
//
// 硬约束 (plan §2.2 / 验收 A5): 落雷只作用于个体。`Tribulation::target` 是
// `EntityRef`，接口层面拿不到建筑或地块句柄；建筑哈希不变量由调用方在结算
// 前后比对（settlement.h 的 building_hash）。

#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/defs_common.h"

#include <array>
#include <cstdint>

namespace core::heaven {

// 聚灵潮汐三阶段 (plan §2.2: 预警 3 天 → 爆发 → 消退).
enum class SurgePhase : uint8_t {
	Warning = 0,
	Active = 1,
	Fading = 2,
	Done = 3,
	Count = 4,
};

// 聚灵点产出的天材地宝，与 data::Item 一一对应（见 loot_defs / item_defs）。
enum class TreasureKind : uint8_t {
	VermilionFruit = 0,   // 朱果
	NineLeafGanoderma = 1, // 九叶灵芝
	StoneMilk = 2,        // 万年石乳
	SpiritCrystal = 3,    // 灵石髓（聚灵阵眼用）
	Count = 4,
};

inline constexpr std::size_t TREASURE_SLOTS = 4;
inline constexpr uint8_t SURGE_RADIUS_MIN = 3;
inline constexpr uint8_t SURGE_RADIUS_MAX = 5;

struct QiSurge {
	QiSurgeId id{};
	TilePos center{};
	uint8_t radius{};        // 3..5
	uint16_t warn_ticks{3};  // 预警期（五色祥云）
	uint16_t active_ticks{};
	uint16_t elapsed{};
	SurgePhase phase{SurgePhase::Warning};
	std::array<TreasureKind, TREASURE_SLOTS> treasures{};
	uint8_t treasure_count{};
	uint8_t contested_by{}; // 争夺该聚灵点的势力数（记录用）
};

// 三九 / 六九 (plan §2.2 TribulationTier).
enum class TribulationTier : uint8_t {
	Minor3 = 0, // 三九：3 道落雷
	Major6 = 1, // 六九：6 道落雷
	Count = 2,
};

enum class TribulationCause : uint8_t {
	StatBreakthrough = 0, // 六维任意一项 ≥ 80
	BloodlineTier = 1,    // 血脉到达三阶门槛
	BeastEvolve = 2,      // 异兽进化出新突变词条
	BeastRankUp = 3,      // 异兽阶位跃升（凶兽 → 妖王）
	Count = 4,
};

// 预警期内玩家的准备动作 (plan §2.2).
enum class TribulationResponse : uint8_t {
	None = 0,
	GearSwapped = 1,      // 换装（雷抗装备）
	ShamanBuff = 2,       // 巫祝增益
	LightningWard = 3,    // 竖避雷图腾
	MovedToPlatform = 4,  // 迁到渡劫台
	Count = 5,
};

struct Tribulation {
	TribulationId id{};
	EntityRef target{}; // 只引用个体（Human / Beast）
	TribulationTier tier{TribulationTier::Minor3};
	TribulationCause cause{TribulationCause::StatBreakthrough};
	TribulationResponse response{TribulationResponse::None};
	uint16_t warn_ticks{7}; // 7 天劫云
	uint16_t elapsed{};
	uint8_t bolts_left{};
	uint8_t bolts_total{};
	int32_t bolt_power{};
	int32_t accumulated_damage{};
	bool resolved{};
	bool succeeded{};
};

inline constexpr uint16_t TRIBULATION_WARN_TICKS = 7;
inline constexpr uint8_t MINOR3_BOLTS = 3;
inline constexpr uint8_t MAJOR6_BOLTS = 6;

[[nodiscard]] constexpr uint8_t bolt_count(TribulationTier tier) noexcept {
	return tier == TribulationTier::Major6 ? MAJOR6_BOLTS : MINOR3_BOLTS;
}

} // namespace core::heaven
