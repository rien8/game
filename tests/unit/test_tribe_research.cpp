// P1.4 出口门: 科技研究。
//   1) 前置未满足 / 已点亮 / 时代门槛的拒绝路径；
//   2) 研究完成后 tech_mask 置位、进度清空、researching 归 Count；
//   3) 尤里卡恰好 +50% 成本进度且不超过成本；
//   4) 成本随主干时代单调递增，巫祝/工匠倾向 ×0.9；
//   5) culture_per_day 随科研劳力线性，且只统计本部落聚落。

#include "test_framework.h"

#include "base/error.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"
#include "tribe/policy.h"
#include "tribe/research.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using core::HumanId;
using core::SettlementId;
using core::TribeId;
using namespace core::tribe;

namespace {

namespace data = core::data;

[[nodiscard]] Tribe make_tribe() {
	Tribe tribe{};
	tribe.id = TribeId::from(1);
	tribe.is_player = true;
	return tribe;
}

[[nodiscard]] uint64_t tech_bit(data::Tech tech) noexcept {
	return static_cast<uint64_t>(data::bit_of(data::index_of(tech)));
}

[[nodiscard]] Settlement make_settlement(TribeId owner, uint16_t research_workers) {
	Settlement settlement{};
	settlement.id = SettlementId::from(1);
	settlement.owner = owner;
	settlement.population = research_workers;
	settlement.labor = LaborPolicy{.weights = {0, 0, 1000, 0, 0}};
	settlement.jobs.reserve(research_workers);
	for (uint16_t index = 0; index < research_workers; ++index) {
		settlement.jobs.push_back(JobAssignment{
			.human = HumanId::from(static_cast<uint32_t>(index) + 1u),
			.channel = LaborChannel::Research,
		});
	}
	return settlement;
}

[[nodiscard]] bool researching_is_count(const Tribe& tribe) noexcept {
	return tribe.researching == data::Tech::Count;
}

} // namespace

TEST_CASE(tribe_research, prerequisites_and_unlock_gate) {
	Tribe tribe = make_tribe();
	// 蒙昧纪：T1 无前置可研究；T2 缺前置；T4 远未开放。
	ASSERT_TRUE(can_research(tribe, data::Tech::FlintKnapping));
	ASSERT_FALSE(can_research(tribe, data::Tech::BoneCarving));
	ASSERT_FALSE(can_research(tribe, data::Tech::MeteoricSoulforge));

	// 已点亮的科技不能再研究（is_unlocked 语义，Q12）。
	tribe.tech_mask |= tech_bit(data::Tech::FlintKnapping);
	ASSERT_FALSE(can_research(tribe, data::Tech::FlintKnapping));
	// 前置满足后 T2 可研究。
	ASSERT_TRUE(can_research(tribe, data::Tech::BoneCarving));
	ASSERT_FALSE(can_research(tribe, data::Tech::BronzeCasting)); // 还差 T2 前置

	// 非法枚举值安全返回 false。
	ASSERT_FALSE(can_research(tribe, static_cast<data::Tech>(99)));
}

TEST_CASE(tribe_research, set_research_error_paths) {
	Tribe tribe = make_tribe();

	const auto missing = set_research(tribe, data::Tech::BoneCarving);
	ASSERT_FALSE(missing.has_value());
	ASSERT_TRUE(missing.error() == core::Error::PrerequisiteMissing);

	ASSERT_OK(set_research(tribe, data::Tech::FlintKnapping));
	ASSERT_TRUE(tribe.researching == data::Tech::FlintKnapping);
	ASSERT_NEAR(tribe.research_progress, 0.0f, 0.0001f);

	// 已点亮 → AlreadyExists。
	tribe.tech_mask |= tech_bit(data::Tech::FlintKnapping);
	const auto already = set_research(tribe, data::Tech::FlintKnapping);
	ASSERT_FALSE(already.has_value());
	ASSERT_TRUE(already.error() == core::Error::AlreadyExists);

	// 换目标时清空旧进度。
	tribe.tech_mask = 0;
	tribe.researching = data::Tech::FlintKnapping;
	tribe.research_progress = 12.0f;
	ASSERT_OK(set_research(tribe, data::Tech::HerbIdentification));
	ASSERT_TRUE(tribe.researching == data::Tech::HerbIdentification);
	ASSERT_NEAR(tribe.research_progress, 0.0f, 0.0001f);

	// 非法科技位 → InvalidArgument。
	const auto invalid = set_research(tribe, static_cast<data::Tech>(99));
	ASSERT_FALSE(invalid.has_value());
	ASSERT_TRUE(invalid.error() == core::Error::InvalidArgument);
}

TEST_CASE(tribe_research, era_gate) {
	Tribe tribe = make_tribe();
	// 萌芽时代（蒙昧纪）：当前可研究 T1 与下一时代的 T2，但 T3/T4 关闭。
	ASSERT_TRUE(tech_available_in_era(tribe, data::Tech::FlintKnapping));
	ASSERT_TRUE(tech_available_in_era(tribe, data::Tech::BoneCarving));
	ASSERT_FALSE(tech_available_in_era(tribe, data::Tech::BronzeCasting));
	ASSERT_FALSE(tech_available_in_era(tribe, data::Tech::MeteoricSoulforge));

	// 点亮任一 T2 科技 → 薪火纪，开放 T3。
	tribe.tech_mask |= tech_bit(data::Tech::BoneCarving);
	ASSERT_TRUE(tech_available_in_era(tribe, data::Tech::BronzeCasting));
	ASSERT_FALSE(tech_available_in_era(tribe, data::Tech::MeteoricSoulforge));

	// 再点 T3 → 戮妖纪，开放 T4。
	tribe.tech_mask |= tech_bit(data::Tech::BronzeCasting);
	ASSERT_TRUE(tech_available_in_era(tribe, data::Tech::MeteoricSoulforge));

	// 戮妖纪可研究下一时代的神农 T4，但前置未齐 → can_research 仍然拒绝。
	ASSERT_TRUE(tech_available_in_era(tribe, data::Tech::BeastDomestication));
	ASSERT_FALSE(can_research(tribe, data::Tech::BeastDomestication));

	ASSERT_FALSE(tech_available_in_era(tribe, static_cast<data::Tech>(99)));
}

TEST_CASE(tribe_research, step_research_completes_and_sets_mask) {
	Tribe tribe = make_tribe();
	ASSERT_OK(set_research(tribe, data::Tech::FlintKnapping));

	ResearchContext context{};
	context.culture_points = 10;
	context.speed_mul = 1000;

	// 成本 40：第 3 天进度 30 未完成，第 4 天完成。
	for (int day = 0; day < 3; ++day) {
		const auto stepped = step_research(tribe, context);
		ASSERT_OK(stepped);
		ASSERT_FALSE(*stepped);
	}
	ASSERT_NEAR(tribe.research_progress, 30.0f, 0.0001f);
	const auto final_step = step_research(tribe, context);
	ASSERT_OK(final_step);
	ASSERT_TRUE(*final_step);
	ASSERT_TRUE(core::data::is_unlocked(static_cast<uint32_t>(tribe.tech_mask), data::Tech::FlintKnapping));
	ASSERT_TRUE(researching_is_count(tribe));
	ASSERT_NEAR(tribe.research_progress, 0.0f, 0.0001f);

	// 没有在研项目时推进返回 false，不是错误。
	const auto idle = step_research(tribe, context);
	ASSERT_OK(idle);
	ASSERT_FALSE(*idle);

	// 非法 researching 值返回 InvalidArgument。
	tribe.researching = static_cast<data::Tech>(99);
	const auto invalid = step_research(tribe, context);
	ASSERT_FALSE(invalid.has_value());
	ASSERT_TRUE(invalid.error() == core::Error::InvalidArgument);
}

TEST_CASE(tribe_research, speed_multiplier_scales_progress) {
	Tribe tribe = make_tribe();
	ASSERT_OK(set_research(tribe, data::Tech::HerbIdentification)); // 成本 45

	ResearchContext context{};
	context.culture_points = 10;
	context.speed_mul = 2000; // ×2 → 每天 20 点

	const auto day_one = step_research(tribe, context);
	ASSERT_OK(day_one);
	ASSERT_FALSE(*day_one);
	ASSERT_NEAR(tribe.research_progress, 20.0f, 0.0001f);
	const auto day_two = step_research(tribe, context);
	ASSERT_OK(day_two);
	ASSERT_FALSE(*day_two); // 40 < 45，第三天收尾
	const auto day_three = step_research(tribe, context);
	ASSERT_OK(day_three);
	ASSERT_TRUE(*day_three);
}

TEST_CASE(tribe_research, research_cost_monotonic_and_focus_discount) {
	Tribe tribe = make_tribe();
	const std::array<data::Tech, 4> artificer = {
		data::Tech::FlintKnapping,
		data::Tech::BoneCarving,
		data::Tech::BronzeCasting,
		data::Tech::MeteoricSoulforge,
	};
	for (std::size_t index = 0; index < artificer.size(); ++index) {
		ASSERT_EQ(
			research_cost(tribe, artificer[index]),
			data::TECH_DEFS[data::index_of(artificer[index])].cost
		);
		if (index > 0) {
			ASSERT_TRUE(
				research_cost(tribe, artificer[index - 1]) < research_cost(tribe, artificer[index])
			);
		}
	}
	const std::array<data::Tech, 4> shennong = {
		data::Tech::HerbIdentification,
		data::Tech::SlashAndBurn,
		data::Tech::SpiritCultivation,
		data::Tech::BeastDomestication,
	};
	for (std::size_t index = 0; index < shennong.size(); ++index) {
		if (index > 0) {
			ASSERT_TRUE(
				research_cost(tribe, shennong[index - 1]) < research_cost(tribe, shennong[index])
			);
		}
	}

	// 巫祝 / 工匠倾向 ×0.9；农耕不打折。
	tribe.focus = data::DevFocus::Crafting;
	ASSERT_EQ(research_cost(tribe, data::Tech::FlintKnapping), 36);
	ASSERT_EQ(research_cost(tribe, data::Tech::HerbIdentification), 41); // 45 ×0.9 = 40.5 → 41
	tribe.focus = data::DevFocus::Shaman;
	ASSERT_EQ(research_cost(tribe, data::Tech::FlintKnapping), 36);
	tribe.focus = data::DevFocus::Farming;
	ASSERT_EQ(research_cost(tribe, data::Tech::FlintKnapping), 40);

	// 非法科技位返回 0（不抛异常）。
	ASSERT_EQ(research_cost(tribe, static_cast<data::Tech>(99)), 0u);
}

TEST_CASE(tribe_research, eureka_is_half_cost_capped) {
	Tribe tribe = make_tribe();
	// 空闲状态下吃尤里卡：直接起研，并给 50% 成本进度。
	grant_eureka(tribe, data::Tech::FlintKnapping);
	ASSERT_TRUE(tribe.researching == data::Tech::FlintKnapping);
	ASSERT_NEAR(tribe.research_progress, 20.0f, 0.0001f); // 40 ×50%

	// 再来一次 → 40，达到上限；第三次仍不超过成本。
	grant_eureka(tribe, data::Tech::FlintKnapping);
	ASSERT_NEAR(tribe.research_progress, 40.0f, 0.0001f);
	grant_eureka(tribe, data::Tech::FlintKnapping);
	ASSERT_NEAR(tribe.research_progress, 40.0f, 0.0001f);

	// 奇数成本 45：+50% = 23（四舍五入），第二次夹到 45。
	Tribe odd = make_tribe();
	ASSERT_OK(set_research(odd, data::Tech::HerbIdentification));
	grant_eureka(odd, data::Tech::HerbIdentification);
	ASSERT_NEAR(odd.research_progress, 23.0f, 0.0001f);
	grant_eureka(odd, data::Tech::HerbIdentification);
	ASSERT_NEAR(odd.research_progress, 45.0f, 0.0001f);

	// 已点亮的科技不吃尤里卡。
	Tribe unlocked = make_tribe();
	unlocked.tech_mask |= tech_bit(data::Tech::FlintKnapping);
	grant_eureka(unlocked, data::Tech::FlintKnapping);
	ASSERT_TRUE(researching_is_count(unlocked));
	ASSERT_NEAR(unlocked.research_progress, 0.0f, 0.0001f);

	// 契约留白：当前在研别的科技时，没有 per-tech 进度槽，这次尤里卡丢弃。
	Tribe busy = make_tribe();
	busy.tech_mask |= tech_bit(data::Tech::FlintKnapping);
	ASSERT_OK(set_research(busy, data::Tech::BoneCarving));
	const data::Tech before = busy.researching;
	const float progress_before = busy.research_progress;
	grant_eureka(busy, data::Tech::BronzeCasting);
	ASSERT_TRUE(busy.researching == before);
	ASSERT_NEAR(busy.research_progress, progress_before, 0.0001f);
}

TEST_CASE(tribe_research, culture_per_day_is_linear_in_research_workers) {
	Tribe tribe = make_tribe();
	tribe.focus = data::DevFocus::Farming; // 农耕对科研通道无加成

	std::array<Settlement, 1> settlements = {{make_settlement(tribe.id, 0)}};
	ASSERT_EQ(culture_per_day(tribe, settlements), 0u);

	for (uint16_t workers : {uint16_t{1}, uint16_t{5}, uint16_t{10}, uint16_t{23}}) {
		settlements[0] = make_settlement(tribe.id, workers);
		ASSERT_EQ(culture_per_day(tribe, settlements), static_cast<uint32_t>(workers));
	}

	// 巫祝倾向：科研通道 +200 per-mille → 1.2 倍（10 人 = 12 点）。
	tribe.focus = data::DevFocus::Shaman;
	settlements[0] = make_settlement(tribe.id, 10);
	ASSERT_EQ(culture_per_day(tribe, settlements), 12u);

	// 只统计本部落（owner 匹配）的聚落。
	Tribe other = make_tribe();
	other.id = TribeId::from(2);
	tribe.focus = data::DevFocus::Farming;
	std::array<Settlement, 2> mixed = {{
		make_settlement(tribe.id, 4),
		make_settlement(other.id, 100),
	}};
	ASSERT_EQ(culture_per_day(other, mixed), 100u);
	ASSERT_EQ(culture_per_day(tribe, mixed), 4u);

	// 没有 jobs 时按政令把人口分到科研通道（与 step_settlement 的回退口径一致）。
	Settlement fallback{};
	fallback.owner = tribe.id;
	fallback.population = 30;
	fallback.labor = LaborPolicy{.weights = {0, 0, 200, 0, 0}};
	std::array<Settlement, 1> unassigned = {{fallback}};
	ASSERT_EQ(culture_per_day(tribe, unassigned), 30u);
}
