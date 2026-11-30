#pragma once

// 科技研究 (plan §2.6 / design doc §4.1): 四主干 × 四时代 + 尤里卡加速.
//
// 系统里没有任何"启迪/天道权柄"入口 (acceptance A9): 研究进度只能来自
// 聚落里的科研劳力（文明点数）与战斗/探索触发的尤里卡。

#include "base/error.h"
#include "base/fixed_types.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"
#include "tribe/tribe_types.h"

#include <cstdint>
#include <expected>
#include <span>

namespace core::tribe {

inline constexpr PerMille EUREKA_BONUS_PER_MILLE = 500; // 首次击杀新物种 +50% 进度

struct ResearchContext {
	uint32_t culture_points{};
	PerMille speed_mul{1000}; // 难度/血脉修正
};

[[nodiscard]] bool can_research(const Tribe& tribe, core::data::Tech tech) noexcept;

// 前置未满足 → PrerequisiteMissing；已点亮 → AlreadyExists。
[[nodiscard]] std::expected<void, core::Error> set_research(
	Tribe& tribe,
	core::data::Tech tech
) noexcept;

// 研究成本：T1 40 ~ T4 880，发展倾向为巫祝/工匠时略有折扣。
[[nodiscard]] uint32_t research_cost(const Tribe& tribe, core::data::Tech tech) noexcept;

// 推进研究；返回 true 表示本 tick 完成。
[[nodiscard]] std::expected<bool, core::Error> step_research(
	Tribe& tribe,
	const ResearchContext& context
) noexcept;

// 尤里卡：给指定科技一次性 +50% 成本进度（不直接点亮）。
void grant_eureka(Tribe& tribe, core::data::Tech tech) noexcept;

// 聚落科研劳力每日产出的文明点数。
[[nodiscard]] uint32_t culture_per_day(
	const Tribe& tribe,
	std::span<const Settlement> settlements
) noexcept;

[[nodiscard]] bool tech_available_in_era(const Tribe& tribe, core::data::Tech tech) noexcept;

} // namespace core::tribe
