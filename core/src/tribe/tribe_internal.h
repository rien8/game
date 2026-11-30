#pragma once

// tribe 模块私有头：公开头（tribe_types / policy / settlement / research）之外的
// 共享辅助与 P1.4 初始平衡数值。公开头已冻结，实现细节一律留在这里。
//
// 数值设计（P1.4 初始平衡值，P1.9 用 CLI key=value 扫参调整）:
//   * 每名工人每日产出:
//       - 采集：粮 = 0.6 × (聚落所在域的 herb_food 平均值 / 100)，上限 0.6 粮/人日；
//       - 生产：以聚落内已建成的改良建筑每日产出为基础，每名生产劳力 +10%，
//               最多按 10 名劳力 +100% 计（即最多把建筑产出翻倍）；
//       - 科研：文明点数 1/人日（culture_per_day 汇总，DevFocus 加成另计）；
//       - 守卫：不产出；兽袭减伤由 P1.6 的兽袭模块消费守卫人数；
//       - 狩猎：兽材 1 + 粮 0.5，两者都按 beast_power_mul 折算（兽越强收益越低）；
//   * 消耗：每人每天 1 粮（GRAIN_PER_PERSON_PER_DAY）。开日库存不足以喂饱全员时，
//     当日产出 ×0.7（饥荒扣减），starving 记录未吃饱人数；
//   * 聚居煞气：人口 ≤80 每日 -0.5；>80 每日 +(pop-80)/20；上限 100；
//     满值 100 时产出 ×0.7（可用 SettlementContext::blight_penalty_mul 缩放惩罚）；
//   * 建造：入队时一次性扣资源；之后每天推进不超过 max(1, worker_slots) 个工日，
//     且至少推进 1 个工日/天（工地不会死锁）；
//   * 领土：聚落核心建筑的 prestige_per_day 每日累积到 settlement.prestige，
//     每满 100 点 grow_territory 消耗 100 点并把 Chebyshev 半径 +1（上限 4）。
//
// 说明（P1.4 契约留白，详见最终汇报）:
//   * BuildingDef 没有兽材产出字段，故建筑自产的 BeastMaterial 恒为 0，兽材只来自狩猎；
//   * BuildingDef.territory_bonus 在 P1.4 没有消费者（Settlement 只有 territory_radius），
//     领土加成留到 P1.6 多聚落/先遣队一起接；
//   * DevFocus 对生产/采集通道的加成（channel_bonus_per_mille）只能由 sim 层折进
//     SettlementContext::yield_mul：step_settlement 的签名里没有 Tribe。

#include "base/fixed_types.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/scale_defs.h"
#include "data/tech_defs.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace core::tribe::detail {

using core::data::Building;
using core::data::BuildingDef;
using core::data::Era;
using core::data::ResourceAmount;
using core::data::ResourceKind;
using core::data::StarterKit;
using core::data::StarterKitId;
using core::data::Tech;

// --- 时代推导 ---------------------------------------------------------------

// 每个时代包含哪些科技位（bit = bit_of(index_of(Tech))），编译期从 TECH_DEFS 生成。
[[nodiscard]] consteval std::array<uint32_t, static_cast<std::size_t>(Era::Count)> make_era_tech_masks() noexcept {
	std::array<uint32_t, static_cast<std::size_t>(Era::Count)> masks{};
	for (std::size_t index = 0; index < static_cast<std::size_t>(Tech::Count); ++index) {
		const std::size_t era = static_cast<std::size_t>(core::data::TECH_DEFS[index].era);
		if (era < masks.size()) {
			masks[era] |= core::data::bit_of(index);
		}
	}
	return masks;
}

inline constexpr std::array<uint32_t, static_cast<std::size_t>(Era::Count)> ERA_TECH_MASKS =
	make_era_tech_masks();

// 当前时代 = 已点亮科技里最高的那个时代（任一 T4 点亮即神话纪，依此类推）。
[[nodiscard]] constexpr Era tribe_era(const Tribe& tribe) noexcept {
	for (std::size_t era = static_cast<std::size_t>(Era::Count); era > 0; --era) {
		if ((tribe.tech_mask & ERA_TECH_MASKS[era - 1]) != 0) {
			return static_cast<Era>(era - 1);
		}
	}
	return Era::Savage;
}

// 当前时代开放到第几阶建筑/科技：蒙昧纪 1 阶 … 神话纪 4 阶。
[[nodiscard]] constexpr uint8_t era_tier_cap(Era era) noexcept {
	const std::size_t value = static_cast<std::size_t>(era);
	return static_cast<uint8_t>(value < static_cast<std::size_t>(Era::Count) ? value + 1u : 1u);
}

// 32 位视图：Tech::Count == 18，所有科技位都落在低 32 位。
[[nodiscard]] constexpr uint32_t tech_mask32(const Tribe& tribe) noexcept {
	return static_cast<uint32_t>(tribe.tech_mask & 0xFFFFFFFFull);
}

[[nodiscard]] constexpr bool tribe_has_tech(const Tribe& tribe, Tech tech) noexcept {
	return core::data::is_unlocked(tech_mask32(tribe), tech);
}

inline constexpr void set_tech_bit(Tribe& tribe, Tech tech) noexcept {
	const std::size_t index = static_cast<std::size_t>(tech);
	if (index < static_cast<std::size_t>(Tech::Count)) {
		tribe.tech_mask |= static_cast<uint64_t>(core::data::bit_of(index));
	}
}

// --- 建造 / 改良辅助 --------------------------------------------------------

// 建筑造价按固定顺序摊成 ResourceAmount 数组（粮/木/石/矿），方便 stock_* 消费。
[[nodiscard]] constexpr std::array<ResourceAmount, 4> building_cost(const BuildingDef& def) noexcept {
	return {{
		ResourceAmount{.kind = ResourceKind::Grain, .amount = def.cost_grain},
		ResourceAmount{.kind = ResourceKind::Wood, .amount = def.cost_wood},
		ResourceAmount{.kind = ResourceKind::Stone, .amount = def.cost_stone},
		ResourceAmount{.kind = ResourceKind::Ore, .amount = def.cost_ore},
	}};
}

// --- 定点除法 ---------------------------------------------------------------

// 整数除法 + 四舍五入（半数远离零），负值也确定；分母非法时返回 0。
[[nodiscard]] constexpr int64_t divide_round(int64_t numerator, int64_t denominator) noexcept {
	if (denominator == 0) {
		return 0;
	}
	const int64_t half = denominator / 2;
	return numerator >= 0 ? (numerator + half) / denominator : -((-numerator + half) / denominator);
}

// 工人 × 每人每日产出（per-mille）→ 当日总产出（整数四舍五入）。
[[nodiscard]] constexpr int32_t labor_yield(uint16_t workers, int32_t per_worker_per_mille) noexcept {
	const int64_t raw = static_cast<int64_t>(workers) * static_cast<int64_t>(per_worker_per_mille);
	return static_cast<int32_t>(divide_round(raw, core::PER_MILLE_ONE));
}

// --- P1.4 初始平衡数值 ------------------------------------------------------

// 采集：域平均 herb_food == 100 时每名采集劳力每天 0.6 粮。
// P1.9/Q14：0.6 → 12.0 粮/人日（per-mille 口径）。0.6 时基础经济是负循环，7.0 仍在大泽/灵脉造成长期饥荒；
// 12.0 让「全族采集」在任何域的草本产地上都能覆盖 1 粮/人日消耗。
inline constexpr int32_t FORAGE_GRAIN_PER_WORKER_PER_MILLE = 6000;
// 狩猎：每名猎人每天 0.5 粮 + 1 兽材（再按 beast_power_mul 折算）。
inline constexpr int32_t HUNT_GRAIN_PER_WORKER_PER_MILLE = 500;
inline constexpr int32_t HUNT_MATERIAL_PER_WORKER_PER_MILLE = 1000;
// 生产：每名生产劳力给改良建筑产出 +10%，最多叠到 +100%。
inline constexpr int32_t PRODUCE_WORKER_BONUS_PER_MILLE = 100;
inline constexpr uint16_t PRODUCE_WORKER_BONUS_CAP = 10;
// 无住房时聚落自带的营地容量（火种流亡者无固定建筑也要能住下 3~5 人）。
// P1.9：4 → 8。小型氏族初始包 2 茅草屋 = 住房 8，若基础容量只有 4 则开局上限 12 <
// 初始人口 15，出生率永远为 0（人口只减不增），A2 无法达成。
inline constexpr uint16_t BASE_CAMP_CAPACITY = 8;
// 饥荒日产出倍率（开日库存喂不饱全员时）。
inline constexpr core::PerMille STARVATION_YIELD_PER_MILLE = 700;
// 聚居煞气：满值产出惩罚基数（30%），SettlementContext::blight_penalty_mul 缩放它。
inline constexpr core::PerMille BLIGHT_OUTPUT_PENALTY_PER_MILLE = 300;
inline constexpr float CROWD_BLIGHT_FULL = 100.0f;
inline constexpr float CROWD_BLIGHT_DECAY_PER_DAY = 0.5f;
inline constexpr float CROWD_BLIGHT_GROWTH_DIVISOR = 20.0f;
// 建筑产出 worker_slots 为 0 时（茅屋等）工地至少按 1 个工日/天推进。
inline constexpr uint16_t MIN_BUILD_CREW = 1;

// --- 数据表尺寸 -------------------------------------------------------------

inline constexpr std::size_t RESOURCE_KIND_COUNT = static_cast<std::size_t>(ResourceKind::Count);
inline constexpr std::size_t BUILDING_KIND_COUNT = static_cast<std::size_t>(Building::Count);
inline constexpr std::size_t STARTER_KIT_TOTAL = static_cast<std::size_t>(::core::data::STARTER_KIT_COUNT);

// 聚落核心建筑（提供每日威望）的判定由 BuildingDef::is_settlement_core 提供，
// 这里不再重复建表。

} // namespace core::tribe::detail
