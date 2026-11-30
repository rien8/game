// 科技研究实现 (plan §2.6 / design doc §4.1): 四主干 × 四时代 + 尤里卡加速。
//
// 数值口径（P1.4 初始平衡值，P1.9 扫参）:
//   * 成本直接取 TECH_DEFS 的 cost（T1 40~55、T2 130~180、T3 340~400、T4 760~880）；
//     DevFocus 为巫祝（Shaman）或工匠（Crafting）时 ×0.9（per-mille 900）；
//   * 科研劳力（LaborChannel::Research）：每人每天 1 文明点数，DevFocus 对科研通道
//     的 per-mille 加成（channel_bonus_per_mille）会放大这个产出（巫祝 +20%）；
//   * step_research 把 culture_points × speed_mul（integer per-mille 先取整）累加到
//     research_progress，达到成本即点亮 tech_mask、清空进度、researching 归 Count；
//   * 尤里卡一次性给指定科技 +50% 成本进度，上限不超过成本，不直接点亮。
//
// 时代门槛: 当前时代 = tech_mask 里已点亮的最高时代。「当前时代 + 1」以内的科技可研究
// （蒙昧纪可研究 T1/T2；点亮任一 T2 科技后进入薪火纪，可继续点 T3，依此类推）。允许跨
// 主干，但跨主干科技仍必须满足 TECH_DEFS 的前置位（has_prereq）。
//
// Q12 约定: 可研究性判定用 has_prereq（前置是否齐），「是否已点亮」用 is_unlocked，
// 两者不混用。
//
// 契约留白: Tribe 只有单一 (researching, research_progress) 槽位，grant_eureka 无法为
// 「非当前在研」的科技储存进度。P1.4 的处理是：空闲则直接以该科技起研并给 50% 进度；
// 当前在研别的科技时丢弃这次尤里卡（见最终汇报，建议 P1.9 前给 Tribe 加 per-tech 槽）。

#include "tribe/research.h"

#include "tribe_internal.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "data/tech_defs.h"
#include "tribe/policy.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace core::tribe {
namespace {

inline constexpr core::PerMille FOCUS_RESEARCH_COST_PER_MILLE = 900;

[[nodiscard]] constexpr std::size_t tech_index(core::data::Tech tech) noexcept {
	return static_cast<std::size_t>(tech);
}

[[nodiscard]] constexpr bool tech_valid(core::data::Tech tech) noexcept {
	return tech_index(tech) < static_cast<std::size_t>(core::data::Tech::Count);
}

[[nodiscard]] constexpr bool is_researching(const Tribe& tribe, core::data::Tech tech) noexcept {
	return tribe.researching == tech;
}

// 该聚落里的科研劳力（与 settlement.cpp 的 jobs 回退规则保持一致）。
[[nodiscard]] uint32_t research_workers_in(const Settlement& settlement) noexcept {
	if (settlement.jobs.empty() || settlement.jobs.size() > settlement.population) {
		return distribute_workers(settlement.population, settlement.labor)
			.workers[index_of(LaborChannel::Research)];
	}
	uint32_t count = 0;
	for (const JobAssignment& job : settlement.jobs) {
		if (job.channel == LaborChannel::Research && count < 0xFFFFu) {
			++count;
		}
	}
	return count;
}

} // namespace

bool can_research(const Tribe& tribe, core::data::Tech tech) noexcept {
	if (!tech_valid(tech)) {
		return false;
	}
	const uint32_t mask = detail::tech_mask32(tribe);
	if (core::data::is_unlocked(mask, tech)) {
		return false;
	}
	if (!core::data::has_prereq(mask, tech)) {
		return false;
	}
	return tech_available_in_era(tribe, tech);
}

std::expected<void, core::Error> set_research(Tribe& tribe, core::data::Tech tech) noexcept {
	if (!tech_valid(tech)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	const uint32_t mask = detail::tech_mask32(tribe);
	if (core::data::is_unlocked(mask, tech)) {
		return std::unexpected{core::Error::AlreadyExists};
	}
	// 前置缺失与时代门槛都按 PrerequisiteMissing 返回（与建筑 tier 门槛同一口径）。
	if (!core::data::has_prereq(mask, tech) || !tech_available_in_era(tribe, tech)) {
		return std::unexpected{core::Error::PrerequisiteMissing};
	}
	if (!is_researching(tribe, tech)) {
		// 单一进度槽：换目标即放弃旧进度（P1.4 规则；部分保留留待 P1.9）。
		tribe.researching = tech;
		tribe.research_progress = 0.0f;
	}
	return {};
}

uint32_t research_cost(const Tribe& tribe, core::data::Tech tech) noexcept {
	if (!tech_valid(tech)) {
		return 0;
	}
	const uint32_t base = core::data::TECH_DEFS[tech_index(tech)].cost;
	if (tribe.focus == core::data::DevFocus::Shaman || tribe.focus == core::data::DevFocus::Crafting) {
		const int64_t discounted =
			core::apply_per_mille(static_cast<int64_t>(base), FOCUS_RESEARCH_COST_PER_MILLE);
		return discounted <= 0 ? 0 : static_cast<uint32_t>(discounted);
	}
	return base;
}

std::expected<bool, core::Error> step_research(Tribe& tribe, const ResearchContext& context) noexcept {
	const std::size_t researching = tech_index(tribe.researching);
	if (researching == static_cast<std::size_t>(core::data::Tech::Count)) {
		return false; // 当前没有在研项目
	}
	if (researching > static_cast<std::size_t>(core::data::Tech::Count)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	const uint32_t mask = detail::tech_mask32(tribe);
	if (core::data::is_unlocked(mask, tribe.researching)) {
		// 外部已把目标点亮：清空研究槽，避免卡在已解锁科技上。
		tribe.researching = core::data::Tech::Count;
		tribe.research_progress = 0.0f;
		return false;
	}

	const core::PerMille speed = context.speed_mul < 0 ? 0 : context.speed_mul;
	const int64_t gain =
		core::apply_per_mille(static_cast<int64_t>(context.culture_points), speed);
	if (gain > 0) {
		tribe.research_progress += static_cast<float>(gain);
	}

	const uint32_t cost = research_cost(tribe, tribe.researching);
	if (cost == 0 || tribe.research_progress < static_cast<float>(cost)) {
		return false;
	}
	detail::set_tech_bit(tribe, tribe.researching);
	tribe.researching = core::data::Tech::Count;
	tribe.research_progress = 0.0f;
	return true;
}

void grant_eureka(Tribe& tribe, core::data::Tech tech) noexcept {
	if (!tech_valid(tech)) {
		return;
	}
	const uint32_t mask = detail::tech_mask32(tribe);
	if (core::data::is_unlocked(mask, tech)) {
		return; // 已点亮的科技不再吃尤里卡
	}
	if (!is_researching(tribe, tech)) {
		if (tribe.researching != core::data::Tech::Count) {
			return; // 当前在研别的科技：单进度槽无处存放，P1.4 丢弃（见文件头说明）
		}
		tribe.researching = tech;
		tribe.research_progress = 0.0f;
	}
	const uint32_t cost = research_cost(tribe, tech);
	if (cost == 0) {
		return;
	}
	const int64_t bonus =
		core::apply_per_mille(static_cast<int64_t>(cost), EUREKA_BONUS_PER_MILLE);
	tribe.research_progress += static_cast<float>(bonus);
	const float cap = static_cast<float>(cost);
	if (tribe.research_progress > cap) {
		tribe.research_progress = cap;
	}
}

uint32_t culture_per_day(const Tribe& tribe, std::span<const Settlement> settlements) noexcept {
	uint64_t workers = 0;
	for (const Settlement& settlement : settlements) {
		if (settlement.owner != tribe.id) {
			continue;
		}
		workers += static_cast<uint64_t>(research_workers_in(settlement));
	}
	const int16_t bonus = channel_bonus_per_mille(LaborChannel::Research, tribe.focus);
	const int64_t culture =
		core::apply_per_mille(static_cast<int64_t>(workers), core::PER_MILLE_ONE + bonus);
	return culture <= 0 ? 0 : static_cast<uint32_t>(culture);
}

bool tech_available_in_era(const Tribe& tribe, core::data::Tech tech) noexcept {
	if (!tech_valid(tech)) {
		return false;
	}
	// 当前时代可研究「下一时代」的科技：蒙昧纪能点 T1/T2（T2 还要满足前置），
	// 点亮任一 T2 后进入薪火纪，可继续点 T3，依此类推。
	const uint8_t tier_cap = detail::era_tier_cap(detail::tribe_era(tribe));
	return static_cast<uint8_t>(core::data::TECH_DEFS[tech_index(tech)].era) <= tier_cap;
}

} // namespace core::tribe
