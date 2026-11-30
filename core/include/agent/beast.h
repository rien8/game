#pragma once

// 《山海经》异兽个体（plan §2.5 / P1.3 生态层）。
//
// 阶位、体型、栖息域、寿元、攻击性等静态属性一律读 data/species_defs.h；
// 本结构只保存个体状态，因此生态层与战棋层（Phase 2）可以共用同一份图鉴。
// Phase 1 的 mutation_mask 只记录突变词条位，不下效果（Phase 5 血脉/进化扩展）。

#include "base/grid.h"
#include "base/ids.h"
#include "data/species_defs.h"

#include <cstdint>

namespace core::agent {

struct Beast {
	BeastId id{};
	core::data::Species species{};
	TilePos pos{};
	TilePos territory_center{};
	uint8_t territory_radius{}; // 1..6（Chebyshev），游荡不得离开领地
	uint32_t hp{};
	uint32_t hp_max{};
	uint16_t age_years{};
	uint16_t kills{};         // 累计击杀（进化 / 天罚阈值）
	uint16_t mutation_mask{}; // 突变词条位（Phase 1 只记录，不下效果）
	bool alive{};
};

// 个体生命上限：体魄为主、力量为辅（P1.3 初始值；难度倍率由生态层 / 天罚另乘）。
// 该公式在分阶区间上严格递增：祥兽 < 凶兽 < 妖王 < 灾厄。
[[nodiscard]] constexpr uint32_t beast_max_hp(core::data::Species species) noexcept {
	const core::data::SpeciesDef& def = core::data::species_def(species);
	const uint32_t hp = 30u + static_cast<uint32_t>(def.base_con) * 5u + static_cast<uint32_t>(def.base_str) * 2u;
	return hp;
}

// 凶兽 / 妖王 / 太古灾厄 = 掠食者（会主动攻击人类聚落与个体）；祥兽不是。
[[nodiscard]] constexpr bool is_predator(core::data::Species species) noexcept {
	switch (core::data::species_def(species).tier) {
		case core::data::BeastTier::Auspicious:
			return false;
		case core::data::BeastTier::Fierce:
		case core::data::BeastTier::YaoKing:
		case core::data::BeastTier::Calamity:
			return true;
		case core::data::BeastTier::Count:
			return false; // 不可达：防御性分支
	}
	return false;
}

} // namespace core::agent
