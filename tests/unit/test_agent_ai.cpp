// agent/utility_ai.h —— Utility AI 出口门（P1.3 流 B）。
//
// 逐条覆盖计划 §4.4 / P1.3 出口门里 AI 的硬要求：
//   * 承诺期内不换目标（防抖）；
//   * 预约登记 / 冲突降级 / 过期释放（防占坑）；
//   * 超时熔断 → 临时黑名单 → 过期解除（并有 Idle 安全兜底）；
//   * 成功动作清零连续超时；
//   * decide 同输入同输出（确定性）。

#include "agent/utility_ai.h"
#include "base/grid.h"
#include "base/ids.h"
#include "test_framework.h"
#include "world/world_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace {

[[nodiscard]] core::agent::Human make_human(uint32_t id_value, core::TilePos pos) {
	core::agent::Human human{};
	human.id = core::HumanId::from(id_value);
	human.pos = pos;
	human.alive = true;
	human.health = core::agent::HealthState::Healthy;
	for (std::size_t i = 0; i < core::agent::ATTR_COUNT; ++i) {
		human.attrs.values[i] = 50;
	}
	human.hp = core::agent::human_stats(human).max_hp;
	return human;
}

[[nodiscard]] core::agent::AiWorldView make_home_view(core::TilePos home, core::Ticks tick) {
	core::agent::AiWorldView view{};
	view.tick = tick;
	view.home = home;
	return view;
}

} // namespace

// ---------------------------------------------------------------------------
// 承诺期（防抖）
// ---------------------------------------------------------------------------

TEST_CASE(agent_ai, commitment_keeps_current_target) {
	core::agent::UtilityAi ai{};
	const core::TilePos home{.x = 10, .y = 10};
	core::agent::Human human = make_human(1, home);
	human.intent.kind = core::agent::IntentKind::Guard;
	human.intent.target = core::TilePos{.x = 7, .y = 7};
	human.intent.committed_until = 100;

	const core::agent::AiWorldView view = make_home_view(home, 50);
	const core::agent::AiDecision decision = ai.decide(human, view);

	ASSERT_EQ(decision.intent.kind, core::agent::IntentKind::Guard);
	ASSERT_EQ(decision.intent.target.x, 7);
	ASSERT_EQ(decision.intent.target.y, 7);
	// 承诺期原样保留，不能被本次决策延长或改写。
	ASSERT_EQ(decision.intent.committed_until, 100u);
}

TEST_CASE(agent_ai, without_commitment_target_may_change) {
	core::agent::UtilityAi ai{};
	const core::TilePos home{.x = 10, .y = 10};
	core::agent::Human human = make_human(1, home);
	// 承诺期已过：AI 应重新评估并给出本轮默认最优（无地图时采集 home）。
	human.intent.kind = core::agent::IntentKind::Guard;
	human.intent.target = core::TilePos{.x = 7, .y = 7};
	human.intent.committed_until = 0;

	const core::agent::AiWorldView view = make_home_view(home, 50);
	const core::agent::AiDecision decision = ai.decide(human, view);

	ASSERT_NE(decision.intent.kind, core::agent::IntentKind::Guard);
	ASSERT_TRUE(decision.intent.committed_until > view.tick);
}

// ---------------------------------------------------------------------------
// 预约（防占坑）与过期
// ---------------------------------------------------------------------------

TEST_CASE(agent_ai, reservation_registered_and_expires) {
	core::agent::UtilityAi ai{core::agent::AiTuning{.reservation_ticks = 4}};
	const core::TilePos home{.x = 10, .y = 10};
	const core::agent::Human human = make_human(1, home);

	core::agent::AiWorldView view = make_home_view(home, 10);
	const core::agent::AiDecision decision = ai.decide(human, view);

	ASSERT_TRUE(ai.is_reserved(decision.intent.target));
	ASSERT_EQ(ai.reserved_count(), 1u);

	// 租约有效期 4 tick：tick 13 仍有效，tick 14 起失效。
	ai.begin_tick(13);
	ASSERT_TRUE(ai.is_reserved(decision.intent.target));
	ai.begin_tick(14);
	ASSERT_FALSE(ai.is_reserved(decision.intent.target));
	ASSERT_EQ(ai.reserved_count(), 0u);
}

TEST_CASE(agent_ai, reservation_conflict_applies_wait_penalty) {
	core::agent::UtilityAi ai{core::agent::AiTuning{.reservation_ticks = 4}};
	const core::TilePos home{.x = 10, .y = 10};
	const core::agent::Human first = make_human(1, home);
	const core::agent::Human second = make_human(2, home);
	const core::agent::AiWorldView view = make_home_view(home, 10);

	const core::agent::AiDecision first_decision = ai.decide(first, view);
	ASSERT_EQ(first_decision.scores.wait_penalty, 0);
	ASSERT_TRUE(ai.is_reserved(first_decision.intent.target));

	// 无地图时所有候选都退化到 home：第二个人必然吃到占坑惩罚。
	const core::agent::AiDecision second_decision = ai.decide(second, view);
	ASSERT_EQ(second_decision.scores.wait_penalty, -core::agent::AI_RESERVATION_PENALTY);
	ASSERT_TRUE(second_decision.scores.total < first_decision.scores.total);
}

TEST_CASE(agent_ai, reservation_conflict_prefers_free_tile) {
	core::world::WorldMap map;
	ASSERT_OK(map.generate(64u, 64u, 2024ull));

	core::agent::UtilityAi ai{core::agent::AiTuning{.reservation_ticks = 4}};
	const core::TilePos home{.x = 32, .y = 32};
	const core::agent::Human first = make_human(1, home);
	const core::agent::Human second = make_human(2, home);
	core::agent::AiWorldView view = make_home_view(home, 10);
	view.map = &map;

	const core::agent::AiDecision first_decision = ai.decide(first, view);
	const core::agent::AiDecision second_decision = ai.decide(second, view);

	// 第一人的目标保持被预约；第二人要么改去别的格子，要么明知冲突仍吃惩罚。
	ASSERT_TRUE(ai.is_reserved(first_decision.intent.target));
	const bool moved_to_free_tile = second_decision.intent.target != first_decision.intent.target;
	const bool accepted_penalty = second_decision.scores.wait_penalty < 0;
	ASSERT_TRUE(moved_to_free_tile || accepted_penalty);
}

TEST_CASE(agent_ai, reservation_expires_when_clock_advances_through_decide) {
	core::agent::UtilityAi ai{core::agent::AiTuning{.reservation_ticks = 4}};
	const core::TilePos home{.x = 10, .y = 10};
	const core::agent::Human first = make_human(1, home);
	const core::agent::Human second = make_human(2, home);

	const core::agent::AiDecision first_decision = ai.decide(first, make_home_view(home, 10));
	ASSERT_EQ(first_decision.scores.wait_penalty, 0);

	// 10 tick 后才轮到第二个人：旧租约（10 + 4）已过期，不应再吃惩罚。
	const core::agent::AiDecision second_decision = ai.decide(second, make_home_view(home, 20));
	ASSERT_EQ(second_decision.scores.wait_penalty, 0);
	ASSERT_EQ(second_decision.scores.total, first_decision.scores.total);
}

// ---------------------------------------------------------------------------
// 威胁感知 / 难度缩放
// ---------------------------------------------------------------------------

TEST_CASE(agent_ai, nearby_predator_triggers_flee) {
	core::agent::UtilityAi ai{};
	const core::TilePos home{.x = 20, .y = 20};
	const core::agent::Human human = make_human(1, home);

	core::agent::Beast predator{};
	predator.id = core::BeastId::from(1u);
	predator.species = core::data::Species::Zheng; // 凶兽 = 掠食者
	predator.pos = core::TilePos{.x = 23, .y = 20}; // 3 格 < 逃跑触发半径
	predator.alive = true;
	const std::array<core::agent::Beast, 1> beasts{predator};

	core::agent::AiWorldView view = make_home_view(home, 10);
	view.nearby_beasts = std::span<const core::agent::Beast>{beasts};
	const core::agent::AiDecision decision = ai.decide(human, view);

	ASSERT_EQ(decision.intent.kind, core::agent::IntentKind::Flee);
	ASSERT_TRUE(decision.scores.safety > 0); // 逃跑的安全分量压过普通需求
}

TEST_CASE(agent_ai, difficulty_scales_threat_safety_penalty) {
	const core::TilePos home{.x = 20, .y = 20};
	core::agent::Human human = make_human(1, home);
	// 固定意图（承诺期）隔离打分：只比较同一候选在不同难度下的安全分。
	human.intent.kind = core::agent::IntentKind::Forage;
	human.intent.target = home;
	human.intent.committed_until = 100;

	core::agent::Beast predator{};
	predator.id = core::BeastId::from(2u);
	predator.species = core::data::Species::Zheng;
	predator.pos = core::TilePos{.x = 28, .y = 20}; // 8 格：在 12 格感知半径内
	predator.alive = true;
	const std::array<core::agent::Beast, 1> beasts{predator};

	core::agent::AiWorldView view = make_home_view(home, 10);
	view.nearby_beasts = std::span<const core::agent::Beast>{beasts};

	core::agent::UtilityAi easy_ai{};
	view.difficulty_beast_power = 1000;
	const core::agent::AiDecision easy = easy_ai.decide(human, view);

	core::agent::UtilityAi hard_ai{};
	view.difficulty_beast_power = 2000;
	const core::agent::AiDecision hard = hard_ai.decide(human, view);

	ASSERT_TRUE(hard.scores.safety < easy.scores.safety);
}

// ---------------------------------------------------------------------------
// 超时熔断 / 临时黑名单
// ---------------------------------------------------------------------------

TEST_CASE(agent_ai, timeout_blacklists_after_max_failures) {
	core::agent::UtilityAi ai{core::agent::AiTuning{
		.max_timeouts = 3,
		.blacklist_ticks = 20,
		.blacklist_penalty = 4000,
	}};
	const core::TilePos home{.x = 5, .y = 5};
	const core::agent::Human human = make_human(7, home);
	ai.begin_tick(10);

	ai.report_action_result(human.id, false, 10);
	ai.report_action_result(human.id, false, 10);
	ASSERT_FALSE(ai.is_blacklisted(human.id));

	// 第三次连续失败 → 熔断进黑名单。
	ai.report_action_result(human.id, false, 10);
	ASSERT_TRUE(ai.is_blacklisted(human.id));
}

TEST_CASE(agent_ai, blacklisted_human_gets_idle_and_penalty) {
	core::agent::UtilityAi ai{core::agent::AiTuning{
		.max_timeouts = 1,
		.blacklist_ticks = 20,
		.blacklist_penalty = 4000,
	}};
	const core::TilePos home{.x = 5, .y = 5};
	const core::agent::Human human = make_human(7, home);
	ai.begin_tick(10);
	ai.report_action_result(human.id, false, 10);
	ASSERT_TRUE(ai.is_blacklisted(human.id));

	const core::agent::AiWorldView view = make_home_view(home, 10);
	const core::agent::AiDecision decision = ai.decide(human, view);

	ASSERT_EQ(decision.intent.kind, core::agent::IntentKind::Idle);
	ASSERT_EQ(decision.intent.target, human.pos);
	ASSERT_FALSE(decision.intent.target_entity.valid());
	ASSERT_EQ(decision.scores.wait_penalty, -4000);
	ASSERT_EQ(decision.scores.total, -4000);
	ASSERT_EQ(ai.reserved_count(), 0u); // 安全动作不登记预约
}

TEST_CASE(agent_ai, blacklist_expires_and_decisions_resume) {
	core::agent::UtilityAi ai{core::agent::AiTuning{
		.max_timeouts = 1,
		.blacklist_ticks = 20,
		.blacklist_penalty = 4000,
	}};
	const core::TilePos home{.x = 5, .y = 5};
	const core::agent::Human human = make_human(7, home);
	ai.begin_tick(10);
	ai.report_action_result(human.id, false, 10);

	// 黑名单到 tick 30 为止。
	ai.begin_tick(29);
	ASSERT_TRUE(ai.is_blacklisted(human.id));
	ai.begin_tick(30);
	ASSERT_FALSE(ai.is_blacklisted(human.id));

	const core::agent::AiWorldView view = make_home_view(home, 30);
	const core::agent::AiDecision decision = ai.decide(human, view);
	ASSERT_NE(decision.intent.kind, core::agent::IntentKind::Idle);
	ASSERT_EQ(decision.scores.wait_penalty, 0);
}

TEST_CASE(agent_ai, success_resets_consecutive_timeouts) {
	core::agent::UtilityAi ai{core::agent::AiTuning{.max_timeouts = 3}};
	const core::agent::Human human = make_human(9, core::TilePos{.x = 1, .y = 1});
	ai.begin_tick(10);

	ai.report_action_result(human.id, false, 10);
	ai.report_action_result(human.id, false, 10);
	ai.report_action_result(human.id, true, 10); // 成功：连续超时清零
	ai.report_action_result(human.id, false, 10);
	ai.report_action_result(human.id, false, 10);
	ASSERT_FALSE(ai.is_blacklisted(human.id));

	ai.report_action_result(human.id, false, 10);
	ASSERT_TRUE(ai.is_blacklisted(human.id));
}

TEST_CASE(agent_ai, timeout_streak_decays_after_idle_window) {
	// 连续超时只在 2 倍行动超时窗口内累计：隔很久以后的失败重新从 1 开始。
	core::agent::UtilityAi ai{core::agent::AiTuning{
		.max_timeouts = 3,
		.action_timeout_ticks = 12,
	}};
	const core::agent::Human human = make_human(11, core::TilePos{.x = 1, .y = 1});
	ai.begin_tick(10);
	ai.report_action_result(human.id, false, 10);
	ai.report_action_result(human.id, false, 10);

	ai.begin_tick(100); // 90 tick 没再失败 → 连续计数已过期
	ai.report_action_result(human.id, false, 100);
	ai.report_action_result(human.id, false, 100);
	ASSERT_FALSE(ai.is_blacklisted(human.id));

	ai.report_action_result(human.id, false, 100);
	ASSERT_TRUE(ai.is_blacklisted(human.id));
}

// ---------------------------------------------------------------------------
// 确定性 / 安全兜底
// ---------------------------------------------------------------------------

TEST_CASE(agent_ai, decide_is_deterministic_for_same_inputs) {
	const core::TilePos home{.x = 20, .y = 20};
	const core::agent::Human human = make_human(3, home);
	const core::agent::AiWorldView view = make_home_view(home, 40);

	core::agent::UtilityAi first_ai{};
	core::agent::UtilityAi second_ai{};
	const core::agent::AiDecision first = first_ai.decide(human, view);
	const core::agent::AiDecision second = second_ai.decide(human, view);

	ASSERT_EQ(first.intent.kind, second.intent.kind);
	ASSERT_EQ(first.intent.target, second.intent.target);
	ASSERT_EQ(first.intent.committed_until, second.intent.committed_until);
	ASSERT_EQ(first.scores.total, second.scores.total);
	ASSERT_EQ(first.scores.wait_penalty, second.scores.wait_penalty);

	// 同一实例重复同输入也必须是同一结果（自身预约不算冲突）。
	const core::agent::AiDecision repeated = first_ai.decide(human, view);
	ASSERT_EQ(repeated.intent.kind, first.intent.kind);
	ASSERT_EQ(repeated.intent.target, first.intent.target);
	ASSERT_EQ(repeated.scores.total, first.scores.total);
}

TEST_CASE(agent_ai, dead_human_returns_idle_without_reservation) {
	core::agent::UtilityAi ai{};
	core::agent::Human human = make_human(4, core::TilePos{.x = 3, .y = 3});
	human.alive = false;

	const core::agent::AiWorldView view = make_home_view(core::TilePos{.x = 3, .y = 3}, 10);
	const core::agent::AiDecision decision = ai.decide(human, view);

	ASSERT_EQ(decision.intent.kind, core::agent::IntentKind::Idle);
	ASSERT_EQ(decision.intent.target, human.pos);
	ASSERT_EQ(ai.reserved_count(), 0u);
}
