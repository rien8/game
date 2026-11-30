// P1.4 出口门: 劳力政令 -> 工人分配 -> 总督宏观指令。
//   1) distribute_workers 总和严格等于输入工人数（0/1/极端权重全覆盖）；
//   2) 归一化后权重总和恒为 1000，比例正确；
//   3) 总督指令改变政令权重，委任模式重排建造顺序；
//   4) DevFocus 通道加成表。

#include "test_framework.h"

#include "base/error.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"
#include "tribe/policy.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using core::HumanId;

namespace {

namespace data = core::data;
using namespace core::tribe;

[[nodiscard]] uint32_t share_sum(const ChannelShare& share) noexcept {
	uint32_t total = 0;
	for (const uint16_t workers : share.workers) {
		total += workers;
	}
	return total;
}

[[nodiscard]] std::vector<HumanId> make_humans(uint16_t count) {
	std::vector<HumanId> humans{};
	humans.reserve(count);
	for (uint16_t index = 0; index < count; ++index) {
		humans.push_back(HumanId::from(static_cast<uint32_t>(index) + 1u));
	}
	return humans;
}

[[nodiscard]] bool weights_equal(const LaborPolicy& policy, std::array<uint16_t, LABOR_CHANNEL_COUNT> expected)
	noexcept {
	for (std::size_t channel = 0; channel < LABOR_CHANNEL_COUNT; ++channel) {
		if (policy.weights[channel] != expected[channel]) {
			return false;
		}
	}
	return true;
}

} // namespace

TEST_CASE(tribe_policy, distribute_workers_sum_is_exact) {
	const std::array<LaborPolicy, 6> policies = {{
		LaborPolicy{.weights = {20, 30, 20, 20, 10}},
		LaborPolicy{.weights = {1000, 0, 0, 0, 0}},
		LaborPolicy{.weights = {0, 0, 0, 0, 1000}},
		LaborPolicy{.weights = {65535, 0, 0, 0, 0}},
		LaborPolicy{.weights = {1, 2, 3, 4, 5}},
		LaborPolicy{.weights = {200, 200, 200, 200, 200}},
	}};

	for (const LaborPolicy& policy : policies) {
		for (uint16_t workers = 0; workers <= 300; ++workers) {
			const ChannelShare share = distribute_workers(workers, policy);
			ASSERT_EQ(share_sum(share), static_cast<uint32_t>(workers));
			ASSERT_EQ(share.total, workers);
		}
	}
	// 全零政令非法：保底全员采集，但总和仍然守恒。
	const LaborPolicy zero{.weights = {0, 0, 0, 0, 0}};
	const ChannelShare fallback = distribute_workers(7, zero);
	ASSERT_EQ(share_sum(fallback), 7u);
	ASSERT_EQ(fallback.workers[index_of(LaborChannel::Forage)], 7);
	ASSERT_FALSE(policy_valid(zero));
}

TEST_CASE(tribe_policy, distribute_workers_ratio_is_correct) {
	const LaborPolicy policy{.weights = {20, 30, 20, 20, 10}};

	// 1000 人时最大余数法与权重完全对齐。
	const ChannelShare full = distribute_workers(1000, policy);
	ASSERT_EQ(full.workers[index_of(LaborChannel::Forage)], 200);
	ASSERT_EQ(full.workers[index_of(LaborChannel::Produce)], 300);
	ASSERT_EQ(full.workers[index_of(LaborChannel::Research)], 200);
	ASSERT_EQ(full.workers[index_of(LaborChannel::Guard)], 200);
	ASSERT_EQ(full.workers[index_of(LaborChannel::Hunt)], 100);

	// 7 人：floor 后余 2 个名额，先补余数最大的狩猎（70），再按下标补采集（40）。
	const ChannelShare small = distribute_workers(7, policy);
	ASSERT_EQ(small.workers[index_of(LaborChannel::Forage)], 2);
	ASSERT_EQ(small.workers[index_of(LaborChannel::Produce)], 2);
	ASSERT_EQ(small.workers[index_of(LaborChannel::Research)], 1);
	ASSERT_EQ(small.workers[index_of(LaborChannel::Guard)], 1);
	ASSERT_EQ(small.workers[index_of(LaborChannel::Hunt)], 1);

	// 1 人全部押在单一通道。
	const ChannelShare single = distribute_workers(1, LaborPolicy{.weights = {1000, 0, 0, 0, 0}});
	ASSERT_EQ(single.workers[index_of(LaborChannel::Forage)], 1);
	ASSERT_EQ(share_sum(single), 1u);

	// 0 人全零。
	const ChannelShare none = distribute_workers(0, policy);
	ASSERT_EQ(share_sum(none), 0u);
	ASSERT_EQ(none.total, 0);
}

TEST_CASE(tribe_policy, normalize_policy_hits_1000) {
	std::array<LaborPolicy, 4> policies = {{
		LaborPolicy{.weights = {1, 1, 1, 1, 1}},
		LaborPolicy{.weights = {0, 0, 7, 0, 0}},
		LaborPolicy{.weights = {65535, 65535, 65535, 65535, 65535}},
		LaborPolicy{.weights = {1, 2, 3, 4, 5}},
	}};
	for (LaborPolicy& policy : policies) {
		normalize_policy(policy);
		uint32_t total = 0;
		for (const uint16_t weight : policy.weights) {
			total += weight;
		}
		ASSERT_EQ(total, POLICY_WEIGHT_TOTAL);
	}

	LaborPolicy balanced{.weights = {1, 1, 1, 1, 1}};
	normalize_policy(balanced);
	ASSERT_EQ(balanced.weight(LaborChannel::Forage), 200);
	ASSERT_EQ(balanced.weight(LaborChannel::Hunt), 200);

	LaborPolicy research_only{.weights = {0, 0, 7, 0, 0}};
	normalize_policy(research_only);
	ASSERT_EQ(research_only.weight(LaborChannel::Research), 1000);
	ASSERT_EQ(research_only.weight(LaborChannel::Forage), 0);

	// 全零政令不合法：归一化保持原样，交给调用方拒绝。
	LaborPolicy zero{.weights = {0, 0, 0, 0, 0}};
	normalize_policy(zero);
	uint32_t zero_total = 0;
	for (const uint16_t weight : zero.weights) {
		zero_total += weight;
	}
	ASSERT_EQ(zero_total, 0u);
}

TEST_CASE(tribe_policy, policy_validity_and_weight_setting) {
	const LaborPolicy default_policy{};
	ASSERT_TRUE(policy_valid(default_policy));
	ASSERT_FALSE(policy_valid(LaborPolicy{.weights = {0, 0, 0, 0, 0}}));

	LaborPolicy policy{};
	ASSERT_OK(set_policy_weight(policy, LaborChannel::Hunt, 0));
	ASSERT_EQ(policy.weight(LaborChannel::Hunt), 0);
	ASSERT_OK(set_policy_weight(policy, LaborChannel::Research, 500));
	ASSERT_EQ(policy.weight(LaborChannel::Research), 500);
	ASSERT_TRUE(policy_valid(policy));

	const auto bad_channel = set_policy_weight(policy, static_cast<LaborChannel>(7), 10);
	ASSERT_FALSE(bad_channel.has_value());
	ASSERT_TRUE(bad_channel.error() == core::Error::InvalidArgument);
}

TEST_CASE(tribe_policy, assign_jobs_replaces_and_distributes) {
	Settlement settlement{};
	settlement.labor = LaborPolicy{.weights = {20, 30, 20, 20, 10}};

	const std::vector<HumanId> ten = make_humans(10);
	const auto first = assign_jobs(settlement, ten);
	ASSERT_OK(first);
	ASSERT_EQ(settlement.jobs.size(), 10u);
	ASSERT_EQ(first->total, 10);
	ASSERT_EQ(settlement.jobs.size(), static_cast<std::size_t>(share_sum(*first)));

	std::array<uint16_t, LABOR_CHANNEL_COUNT> expected{};
	for (const JobAssignment& job : settlement.jobs) {
		const std::size_t channel = index_of(job.channel);
		ASSERT_TRUE(channel < LABOR_CHANNEL_COUNT);
		++expected[channel];
	}
	const ChannelShare share = distribute_workers(10, settlement.labor);
	for (std::size_t channel = 0; channel < LABOR_CHANNEL_COUNT; ++channel) {
		ASSERT_EQ(expected[channel], share.workers[channel]);
	}

	// 第二次指派整体替换旧表。
	const std::vector<HumanId> three = make_humans(3);
	const auto second = assign_jobs(settlement, three);
	ASSERT_OK(second);
	ASSERT_EQ(settlement.jobs.size(), 3u);
	ASSERT_EQ(share_sum(*second), 3u);
}

TEST_CASE(tribe_policy, channel_bonus_follows_dev_focus) {
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Forage, data::DevFocus::Farming), 200);
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Produce, data::DevFocus::Farming), 100);
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Research, data::DevFocus::Farming), 0);
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Produce, data::DevFocus::Crafting), 200);
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Research, data::DevFocus::Shaman), 200);
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Guard, data::DevFocus::Martial), 200);
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Hunt, data::DevFocus::Frontier), 200);
	// 越界值安全返回 0（不抛异常）。
	ASSERT_EQ(channel_bonus_per_mille(static_cast<LaborChannel>(9), data::DevFocus::Farming), 0);
	ASSERT_EQ(channel_bonus_per_mille(LaborChannel::Forage, static_cast<data::DevFocus>(9)), 0);
}

TEST_CASE(tribe_policy, governor_order_rewrites_weights) {
	Settlement settlement{};
	ASSERT_TRUE(weights_equal(settlement.labor, {20, 30, 20, 20, 10}));

	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::Fortify));
	ASSERT_TRUE(settlement.governor_order == GovernorOrder::Fortify);
	ASSERT_EQ(settlement.labor.weight(LaborChannel::Guard), 40);
	ASSERT_EQ(settlement.labor.weight(LaborChannel::Forage), 10);

	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::MaxGrain));
	ASSERT_EQ(settlement.labor.weight(LaborChannel::Forage), 40);
	ASSERT_TRUE(settlement.labor.weight(LaborChannel::Forage) > 20);

	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::MaxOre));
	ASSERT_EQ(settlement.labor.weight(LaborChannel::Produce), 55);
	for (std::size_t channel = 0; channel < LABOR_CHANNEL_COUNT; ++channel) {
		if (channel == index_of(LaborChannel::Produce)) {
			continue;
		}
		ASSERT_TRUE(settlement.labor.weights[channel] < 55);
	}

	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::Colonize));
	ASSERT_EQ(settlement.labor.weight(LaborChannel::Produce), 40);
	ASSERT_EQ(settlement.labor.weight(LaborChannel::Forage), 30);

	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::Balanced));
	ASSERT_TRUE(weights_equal(settlement.labor, {20, 30, 20, 20, 10}));

	const auto bad_order = apply_governor_order(settlement, static_cast<GovernorOrder>(9));
	ASSERT_FALSE(bad_order.has_value());
	ASSERT_TRUE(bad_order.error() == core::Error::InvalidArgument);
}

TEST_CASE(tribe_policy, governor_order_rules_delegated_build_queue) {
	Settlement settlement{};
	settlement.mode = GovernorMode::Delegated;
	settlement.build_queue.push_back(BuildOrder{.building = data::Building::ThatchHut, .work_days_done = 0, .completed = false});
	settlement.build_queue.push_back(BuildOrder{.building = data::Building::MeteoriteMine, .work_days_done = 0, .completed = false});
	settlement.build_queue.push_back(BuildOrder{.building = data::Building::LumberCamp, .work_days_done = 0, .completed = false});

	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::MaxOre));
	ASSERT_EQ(settlement.build_queue.size(), 3u);
	ASSERT_TRUE(settlement.build_queue[0].building == data::Building::MeteoriteMine);
	ASSERT_TRUE(settlement.build_queue[1].building == data::Building::ThatchHut);
	ASSERT_TRUE(settlement.build_queue[2].building == data::Building::LumberCamp);

	settlement.build_queue.clear();
	settlement.build_queue.push_back(BuildOrder{.building = data::Building::ThatchHut, .work_days_done = 0, .completed = false});
	settlement.build_queue.push_back(BuildOrder{.building = data::Building::Granary, .work_days_done = 0, .completed = false});
	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::Colonize));
	ASSERT_TRUE(settlement.build_queue[0].building == data::Building::Granary);
	ASSERT_TRUE(settlement.build_queue[1].building == data::Building::ThatchHut);

	// 直辖模式：权重照改，但玩家自己排的建造顺序不动。
	settlement.mode = GovernorMode::Direct;
	settlement.build_queue.clear();
	settlement.build_queue.push_back(BuildOrder{.building = data::Building::ThatchHut, .work_days_done = 0, .completed = false});
	settlement.build_queue.push_back(BuildOrder{.building = data::Building::MeteoriteMine, .work_days_done = 0, .completed = false});
	ASSERT_OK(apply_governor_order(settlement, GovernorOrder::MaxOre));
	ASSERT_TRUE(settlement.build_queue[0].building == data::Building::ThatchHut);
	ASSERT_TRUE(settlement.build_queue[1].building == data::Building::MeteoriteMine);
	ASSERT_EQ(settlement.labor.weight(LaborChannel::Produce), 55);
}
