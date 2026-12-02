#pragma once

// 部落族人个体（plan §2.3 / §4.4 / P1.3）。
//
// 关键设计（plan §0 Q7 / §2.3）：
//   * 族人是独立 Utility AI 个体，首领只下聚落级政令，不直接控制个体；
//   * **没有职业枚举**：战斗定位由装备推导（equipment.h），持久状态只有六维、
//     血脉槽、武器熟练度、装备与伤病；
//   * 血脉三槽中 Phase 1 只启用第 1 槽（先天血脉），2/3 槽是 Phase 5 育种预留；
//   * 背包（item 实例）在 Phase 1 由 tribe 模块持有，Human 只保存穿戴 Loadout。
//
// human_stats() 是 AI 与抽象结算共用的派生量入口：先叠装备六维加成，再套基础
// 派生公式，最后乘装备战力/闪避倍率。

#include "agent/attributes.h"
#include "agent/equipment.h"
#include "agent/intent.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/defs_common.h"
#include "data/weapon_defs.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace core::agent {

enum class Sex : uint8_t {
	Male = 0,
	Female = 1,
	Count = 2,
};

// Dead 是终态，由 Human::alive 表达；因此 Count 只覆盖可行动状态
// （Healthy / Injured / Wounded / Incapacitated），保持与计划 §0 Q13 的
// "战棋倒地 = 重伤休养" 语义一致。
enum class HealthState : uint8_t {
	Healthy = 0,
	Injured,
	Wounded,
	Incapacitated,
	Dead,
	Count = 4,
};

inline constexpr std::size_t BLOODLINE_SLOT_COUNT = 3;
inline constexpr std::size_t PROFICIENCY_COUNT = static_cast<std::size_t>(core::data::WeaponCategory::Count);

// 先天/变异特质位掩码 (DOD bitmask, 供代际遗传与演化使用).
namespace HumanTrait {
	inline constexpr uint32_t NONE            = 0u;
	inline constexpr uint32_t BLIGHT_RESIST   = 1u << 0; // 耐瘴：煞气伤害与压力减半
	inline constexpr uint32_t DIVINE_STRENGTH = 1u << 1; // 神力：先天膂力非凡
	inline constexpr uint32_t LONGEVITY       = 1u << 2; // 长寿：自然寿元 +15 年
	inline constexpr uint32_t SPIRIT_ATTUNED  = 1u << 3; // 灵慧：亲和灵气
	inline constexpr uint32_t SWIFT_FOOT      = 1u << 4; // 神行：身法矫健
	inline constexpr uint32_t IRON_WILL       = 1u << 5; // 道心：意志坚定
	inline constexpr uint32_t TRAIT_COUNT     = 6u;
}

struct Human {
	HumanId id{};
	TribeId tribe{};
	SettlementId settlement{};
	TilePos pos{};
	uint16_t age_years{};
	uint16_t age_days{}; // 年内天数 0..359
	uint16_t generation{1};
	Sex sex{};
	AttrBlock attrs{};
	std::array<core::data::Bloodline, BLOODLINE_SLOT_COUNT> bloodline_slots{}; // 仅第 1 槽启用（Phase 1）
	Loadout loadout{};
	int32_t hp{};
	HealthState health{};
	uint16_t injury_days{};
	uint32_t traits{HumanTrait::NONE};
	std::array<uint8_t, PROFICIENCY_COUNT> proficiency{}; // 各武器类别熟练度 0..100
	IntentState intent{};
	bool alive{};
};

// 个体派生量 = 六维 + 装备加成（完整公式见 attributes.h / equipment.h）。
// 纯函数：不读全局、不落状态，同输入同输出，可用于单测与 state_hash。
[[nodiscard]] constexpr DerivedStats human_stats(const Human& human) noexcept {
	const EquipmentBonus bonus = equip_bonus(human.loadout);

	AttrBlock effective = human.attrs;
	for (std::size_t i = 0; i < ATTR_COUNT; ++i) {
		effective.values[i] = static_cast<int16_t>(effective.values[i] + bonus.attr_bonus[i]);
	}

	DerivedStats stats = derive_stats(effective);
	stats.power = apply_per_mille_32(stats.power, bonus.power_mul);
	// 护甲折算进 Phase 1 抽象战力；Phase 2 由 tactics 单独消费 EquipmentBonus::armor。
	stats.power += static_cast<int32_t>(bonus.armor) * 4;
	stats.dodge = apply_per_mille_32(stats.dodge, bonus.dodge_mul);
	if (stats.dodge < 0) {
		stats.dodge = 0;
	}
	if (stats.max_hp < 1) {
		stats.max_hp = 1;
	}
	return stats;
}

} // namespace core::agent
