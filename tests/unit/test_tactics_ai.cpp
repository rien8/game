#include "test_framework.h"

// P2.5 异兽战棋 AI + 妖王部位单测（15 条）：
//   威胁表（伤害/嘲讽/距离/弱点/高智残血）、决策确定性、移动/攻击/技能/防御撤离、
//   部位数量/独立血条/技能禁用/断翼禁飞/独立时间轴、24 种异兽矩阵合法性、决策耗时。
//
// 所有局面手工构造 HexBoard + BattleUnit 快照（不经过 BattleSim），与 battle_ai 的
// 「纯函数决策」接口一致；随机只来自显式 seed 的 core::Rng。

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <print>
#include <span>
#include <vector>

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/hex.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/species_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_ai.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_types.h"
#include "tactics/boss_part.h"

namespace {

using core::HexPos;
using core::tactics::AiAction;
using core::tactics::AiDecision;
using core::tactics::BattleSkillBar;
using core::tactics::BattleUnit;
using core::tactics::BattleUnitId;
using core::tactics::BossPart;
using core::tactics::BossPartSetup;
using core::tactics::HexBoard;
using core::tactics::Team;

constexpr std::size_t ATTR_STR = static_cast<std::size_t>(core::data::Attr::Str);
constexpr std::size_t ATTR_CON = static_cast<std::size_t>(core::data::Attr::Con);
constexpr std::size_t ATTR_AGI = static_cast<std::size_t>(core::data::Attr::Agi);
constexpr std::size_t ATTR_SPI = static_cast<std::size_t>(core::data::Attr::Spi);

[[nodiscard]] HexPos at(int32_t col, int32_t row) noexcept {
	return core::hex_from_offset(col, row);
}

[[nodiscard]] HexBoard make_board(uint32_t width, uint32_t height) {
	HexBoard board;
	board.reset(width, height);
	return board;
}

// 标准战斗单位：单手短兵 + 同副手（技能栏只含主手 3 技），低智普通兽。
[[nodiscard]] BattleUnit make_unit(uint32_t raw_id, Team team, HexPos pos) {
	return BattleUnit{
		.id = BattleUnitId::from(raw_id),
		.team = team,
		.pos = pos,
		.hp = 200,
		.hp_max = 200,
		.ap = 4,
		.ap_max = 4,
		.speed = 20,
		.attrs = {40, 20, 30, 30, 0, 0},
		.main_hand = core::data::Weapon::BoneSplittingAxe,
		.off_hand = core::data::Weapon::BoneSplittingAxe,
		.facing = 0,
		.stance = 100,
		.stance_max = 100,
		.alive = true,
		.intelligence = 1,
		.aggression = 50,
	};
}

void set_attrs(BattleUnit& unit, int16_t str, int16_t con, int16_t agi, int16_t spi) {
	unit.attrs[ATTR_STR] = str;
	unit.attrs[ATTR_CON] = con;
	unit.attrs[ATTR_AGI] = agi;
	unit.attrs[ATTR_SPI] = spi;
}

void set_low_hp(BattleUnit& unit) {
	unit.hp = 20;
	unit.hp_max = 200;
}

[[nodiscard]] bool player_side(Team team) noexcept {
	return team == Team::Player || team == Team::Ally;
}

[[nodiscard]] bool same_side(Team lhs, Team rhs) noexcept {
	return player_side(lhs) == player_side(rhs);
}

[[nodiscard]] bool hostile_side(Team lhs, Team rhs) noexcept {
	return !same_side(lhs, rhs);
}

[[nodiscard]] bool on_board_edge(const HexBoard& board, HexPos pos) noexcept {
	const int32_t col = core::hex_offset_col(pos);
	const int32_t row = core::hex_offset_row(pos);
	if (col < 0 || row < 0) {
		return false;
	}
	const int32_t width = static_cast<int32_t>(board.width());
	const int32_t height = static_cast<int32_t>(board.height());
	if (col >= width || row >= height) {
		return false;
	}
	return col == 0 || row == 0 || col == width - 1 || row == height - 1;
}

[[nodiscard]] const BattleUnit* find_unit(
	std::span<const BattleUnit> units,
	uint32_t raw_id
) noexcept {
	for (const BattleUnit& unit : units) {
		if (unit.id.raw() == raw_id) {
			return &unit;
		}
	}
	return nullptr;
}

[[nodiscard]] BossPartSetup build_parts(
	core::data::Species species,
	BattleUnit& unit,
	uint64_t seed
) {
	const auto made =
		core::tactics::make_boss_parts(core::data::species_def(species), unit, seed);
	if (!made.has_value()) {
		return BossPartSetup{};
	}
	return *made;
}

// 决策合法性校验（测试 14 矩阵与各决策测试共用）：
//   action 合法；move_to 在界内且对该单位可通行；Attack/Skill 的目标真实存在、
//   存活、敌对且在界内；Move 的目标存在；Flee 落在边缘撤离格；skill_index 合法。
[[nodiscard]] bool decision_is_valid(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	const BattleUnit& actor,
	const BossPartSetup* parts,
	const AiDecision& decision
) {
	if (static_cast<std::size_t>(decision.action)
		>= static_cast<std::size_t>(AiAction::Count)) {
		return false;
	}
	if (!board.in_bounds(decision.move_to)) {
		return false;
	}
	const bool flying = actor.flying && !actor.flight_disabled;
	if (board.move_cost(decision.move_to, flying)
		== core::tactics::IMPASSABLE_MOVE_COST) {
		return false;
	}
	if (decision.part_index != core::tactics::AI_NO_PART) {
		if (parts == nullptr) {
			return false;
		}
		if (!core::tactics::boss_part_index_valid(*parts, decision.part_index)) {
			return false;
		}
	}
	switch (decision.action) {
		case AiAction::Attack:
		case AiAction::Skill: {
			const BattleUnit* target = find_unit(units, decision.target_unit);
			if (target == nullptr || target->id == actor.id) {
				return false;
			}
			if (!target->alive || !hostile_side(actor.team, target->team)) {
				return false;
			}
			if (!board.in_bounds(target->pos)) {
				return false;
			}
			break;
		}
		case AiAction::Move: {
			const BattleUnit* target = find_unit(units, decision.target_unit);
			if (target == nullptr || !target->alive) {
				return false;
			}
			if (decision.move_to == actor.pos) {
				return false;
			}
			break;
		}
		case AiAction::Flee:
			if (!on_board_edge(board, decision.move_to)) {
				return false;
			}
			break;
		case AiAction::Defend:
			break;
		case AiAction::Count:
			return false;
	}
	if (decision.action == AiAction::Skill) {
		if (decision.part_index == core::tactics::AI_NO_PART) {
			const BattleSkillBar bar = core::tactics::skill_bar(actor);
			if (decision.skill_index >= bar.count) {
				return false;
			}
		} else {
			const BossPart& part = parts->parts[decision.part_index];
			if (part.destroyed || decision.skill_index >= part.skill_count) {
				return false;
			}
			if (part.skill_ids[decision.skill_index] >= core::data::SKILL_COUNT) {
				return false;
			}
		}
	}
	return true;
}

// 由物种数据装配 BattleUnit（P2.6 战场装配的最小替身）：
// 六维/体型/AGI 速度/智力档/攻击性来自 SpeciesDef，武器按阶位选（妖王以上法杖，其余短兵）。
[[nodiscard]] BattleUnit make_species_unit(
	core::data::Species species,
	Team team,
	HexPos pos,
	uint32_t raw_id
) {
	const core::data::SpeciesDef& def = core::data::species_def(species);
	BattleUnit unit = make_unit(raw_id, team, pos);
	unit.body_size = def.body_size;
	unit.attrs[ATTR_STR] = static_cast<int16_t>(def.base_str);
	unit.attrs[ATTR_CON] = static_cast<int16_t>(def.base_con);
	unit.attrs[ATTR_AGI] = static_cast<int16_t>(def.base_agi);
	unit.attrs[ATTR_SPI] = static_cast<int16_t>(def.base_spi);
	unit.intelligence = core::tactics::species_intelligence(species);
	unit.aggression = def.aggression;
	unit.speed = def.base_agi == 0 ? uint8_t{1} : static_cast<uint8_t>(def.base_agi);
	if (def.tier == core::data::BeastTier::YaoKing
		|| def.tier == core::data::BeastTier::Calamity) {
		unit.main_hand = core::data::Weapon::DragonChantThunderStaff;
		unit.off_hand = core::data::Weapon::DragonChantThunderStaff;
	} else {
		unit.main_hand = core::data::Weapon::BoneSplittingAxe;
		unit.off_hand = core::data::Weapon::BoneSplittingAxe;
	}
	return unit;
}

enum class MatrixSituation : uint8_t {
	OutOfRange = 0, // 目标远处：应移动/防御
	InRange = 1,    // 目标相邻：应攻击/技能
	LowHp = 2,      // 低血：应防御/撤离
};

// 24 种异兽 × 3 局面的单例校验：构造快照 → 决策 → 合法性校验。
[[nodiscard]] bool species_matrix_case(
	core::data::Species species,
	MatrixSituation situation,
	const core::tactics::AiTuning& tuning
) {
	HexBoard board = make_board(9, 9);
	BattleUnit actor = make_species_unit(species, Team::Enemy, at(1, 1), 1u);
	if (situation == MatrixSituation::LowHp) {
		set_low_hp(actor);
	}

	BossPartSetup parts{};
	const BossPartSetup* parts_ptr = nullptr;
	if (actor.body_size == 3 || actor.body_size == 4 || actor.body_size == 7) {
		parts = build_parts(species, actor, 2026u);
		if (parts.part_count != actor.body_size) {
			return false;
		}
	}
	const HexPos enemy_pos =
		situation == MatrixSituation::OutOfRange ? at(7, 7) : at(2, 1);
	BattleUnit enemy = make_unit(2u, Team::Player, enemy_pos);
	std::vector<BattleUnit> units{actor, enemy};
	if (parts.part_count > 0) {
		parts.owner = &units[0];
		parts_ptr = &parts;
	}
	core::Rng rng{
		static_cast<uint64_t>(static_cast<uint32_t>(species)) * 7919u
		+ static_cast<uint64_t>(situation) * 104729u + 13u
	};
	const AiDecision decision =
		core::tactics::decide_unit_action(board, units, 1u, parts_ptr, tuning, rng);
	if (!decision_is_valid(board, units, units[0], parts_ptr, decision)) {
		return false;
	}
	if (situation == MatrixSituation::LowHp) {
		return decision.action == AiAction::Flee || decision.action == AiAction::Defend;
	}
	return true;
}

} // namespace

TEST_CASE(tactics_ai, threat_score_prefers_damage_and_taunt) {
	HexBoard board = make_board(9, 9);
	BattleUnit actor = make_unit(1u, Team::Enemy, at(4, 4));
	actor.intelligence = 2;
	set_attrs(actor, 60, 20, 30, 30);
	const core::tactics::AiTuning& tuning = core::tactics::default_ai_tuning();

	// 三个同距离(3)目标：软甲 / 重甲(Con=100 → 护甲 50) / 软甲+嘲讽。
	BattleUnit soft = make_unit(2u, Team::Player, at(4, 7));
	BattleUnit heavy = make_unit(3u, Team::Player, at(7, 4));
	heavy.attrs[ATTR_CON] = 100;
	BattleUnit taunting = make_unit(4u, Team::Player, at(4, 1));
	taunting.taunt = 500;
	BattleUnit near_target = make_unit(5u, Team::Player, at(4, 5)); // 距离 1
	BattleUnit far_target = make_unit(6u, Team::Player, at(4, 8));  // 距离 4

	const int32_t score_soft = core::tactics::threat_score(actor, soft, board, tuning);
	const int32_t score_heavy = core::tactics::threat_score(actor, heavy, board, tuning);
	const int32_t score_taunt = core::tactics::threat_score(actor, taunting, board, tuning);
	const int32_t score_near = core::tactics::threat_score(actor, near_target, board, tuning);
	const int32_t score_far = core::tactics::threat_score(actor, far_target, board, tuning);

	ASSERT_TRUE(score_soft > score_heavy);    // 期望伤害高 → 威胁高
	ASSERT_TRUE(score_taunt > score_soft);    // 嘲讽加权
	ASSERT_TRUE(score_near > score_far);      // 距离越近威胁越高
	ASSERT_EQ(score_near - score_far, tuning.distance_weight * 3);

	// 低智：只受嘲讽/距离影响，护甲（伤害）不进入威胁分。
	BattleUnit dull = actor;
	dull.intelligence = 1;
	ASSERT_EQ(
		core::tactics::threat_score(dull, soft, board, tuning),
		core::tactics::threat_score(dull, heavy, board, tuning)
	);
	ASSERT_TRUE(
		core::tactics::threat_score(dull, taunting, board, tuning)
		> core::tactics::threat_score(dull, soft, board, tuning)
	);
}

TEST_CASE(tactics_ai, threat_score_prefers_weak_targets) {
	HexBoard board = make_board(9, 9);
	BattleUnit actor = make_unit(1u, Team::Enemy, at(4, 4));
	actor.intelligence = 2;
	set_attrs(actor, 60, 20, 30, 30);
	const core::tactics::AiTuning& tuning = core::tactics::default_ai_tuning();

	// 同距离(3)、同护甲：一个满血、一个 10% 残血 → 残血威胁更高。
	BattleUnit full = make_unit(2u, Team::Player, at(4, 7));
	BattleUnit weak = make_unit(3u, Team::Player, at(4, 1));
	weak.hp = 20;
	const int32_t score_full = core::tactics::threat_score(actor, full, board, tuning);
	const int32_t score_weak = core::tactics::threat_score(actor, weak, board, tuning);
	ASSERT_TRUE(score_weak > score_full);
	// 弱点项 100*900/1000 = 90，高智残血加成 200*900/1000 = 180。
	ASSERT_EQ(score_weak - score_full, 270);

	// 低智完全不看弱点（残血不再加分）。
	BattleUnit dull = actor;
	dull.intelligence = 1;
	ASSERT_EQ(
		core::tactics::threat_score(dull, weak, board, tuning),
		core::tactics::threat_score(dull, full, board, tuning)
	);

	// 元素弱点：雷克水 → 水系武器目标额外弱点权重（同血量/距离）。
	BattleUnit thunder_actor = actor;
	thunder_actor.main_hand = core::data::Weapon::DragonChantThunderStaff;
	thunder_actor.off_hand = thunder_actor.main_hand;
	BattleUnit water_target = full;
	water_target.id = BattleUnitId::from(4u);
	water_target.main_hand = core::data::Weapon::QuadHornRainStaff;
	water_target.off_hand = water_target.main_hand;
	BattleUnit plain_target = full;
	plain_target.id = BattleUnitId::from(5u);
	plain_target.pos = at(4, 1);
	ASSERT_TRUE(
		core::tactics::threat_score(thunder_actor, water_target, board, tuning)
		> core::tactics::threat_score(thunder_actor, plain_target, board, tuning)
	);
}

TEST_CASE(tactics_ai, high_intelligence_targets_squishy_low_intelligence_nearest) {
	HexBoard board = make_board(9, 9);
	BattleUnit smart = make_unit(1u, Team::Enemy, at(4, 4));
	smart.intelligence = 3;
	BattleUnit full = make_unit(2u, Team::Player, at(6, 4));    // 距离 2、满血
	BattleUnit squishy = make_unit(3u, Team::Player, at(2, 4)); // 距离 2、残血
	squishy.hp = 20;
	std::vector<BattleUnit> smart_units{smart, full, squishy};
	core::Rng smart_rng{7u};
	const AiDecision smart_decision = core::tactics::decide_unit_action(
		board,
		smart_units,
		1u,
		nullptr,
		core::tactics::default_ai_tuning(),
		smart_rng
	);
	// 短兵射程 1，两个目标都在 2 格外 → 移动靠近残血目标（目标选择走威胁表）。
	ASSERT_EQ(
		static_cast<uint8_t>(smart_decision.action),
		static_cast<uint8_t>(AiAction::Move)
	);
	ASSERT_EQ(smart_decision.target_unit, 3u);
	ASSERT_TRUE(
		core::hex_distance(smart_decision.move_to, squishy.pos)
		< core::hex_distance(smart.pos, squishy.pos)
	);

	// 低智：只按距离选最近目标，忽略远处的残血脆皮。
	BattleUnit dull = make_unit(4u, Team::Enemy, at(4, 4));
	dull.intelligence = 1;
	BattleUnit nearest = make_unit(5u, Team::Player, at(5, 4));   // 距离 1
	BattleUnit far_weak = make_unit(6u, Team::Player, at(7, 4));  // 距离 3、残血
	far_weak.hp = 20;
	std::vector<BattleUnit> dull_units{dull, nearest, far_weak};
	core::Rng dull_rng{7u};
	const AiDecision dull_decision = core::tactics::decide_unit_action(
		board,
		dull_units,
		4u,
		nullptr,
		core::tactics::default_ai_tuning(),
		dull_rng
	);
	ASSERT_EQ(dull_decision.target_unit, 5u);
	ASSERT_TRUE(
		dull_decision.action == AiAction::Attack
		|| dull_decision.action == AiAction::Skill
	);
}

TEST_CASE(tactics_ai, ai_decision_is_deterministic) {
	HexBoard board = make_board(9, 9);
	BattleUnit actor = make_unit(1u, Team::Enemy, at(4, 4));
	actor.intelligence = 2;
	// 两个完全相同的敌对目标 → 威胁分并列 → 平局随机从 rng 取。
	BattleUnit left = make_unit(2u, Team::Player, at(3, 4));
	BattleUnit right = make_unit(3u, Team::Player, at(5, 4));
	std::vector<BattleUnit> units{actor, left, right};
	const core::tactics::AiTuning& tuning = core::tactics::default_ai_tuning();

	core::Rng rng_a{424242u};
	core::Rng rng_b{424242u};
	const AiDecision a = core::tactics::decide_unit_action(
		board, units, 1u, nullptr, tuning, rng_a);
	const AiDecision b = core::tactics::decide_unit_action(
		board, units, 1u, nullptr, tuning, rng_b);
	ASSERT_EQ(static_cast<uint8_t>(a.action), static_cast<uint8_t>(b.action));
	ASSERT_EQ(a.target_unit, b.target_unit);
	ASSERT_EQ(a.skill_index, b.skill_index);
	ASSERT_EQ(a.part_index, b.part_index);
	ASSERT_EQ(a.move_to.q, b.move_to.q);
	ASSERT_EQ(a.move_to.r, b.move_to.r);
	ASSERT_EQ(rng_a.calls(), rng_b.calls());
	ASSERT_TRUE(rng_a.calls() > 0u); // 平局确实消费了 rng

	// 同局面第三次（新 rng 同 seed）逐位一致。
	core::Rng rng_c{424242u};
	const AiDecision c = core::tactics::decide_unit_action(
		board, units, 1u, nullptr, tuning, rng_c);
	ASSERT_EQ(c.action, a.action);
	ASSERT_EQ(c.target_unit, a.target_unit);
	ASSERT_EQ(c.skill_index, a.skill_index);
	ASSERT_EQ(c.move_to.q, a.move_to.q);
	ASSERT_EQ(c.move_to.r, a.move_to.r);
}

TEST_CASE(tactics_ai, ai_moves_toward_target_when_out_of_range) {
	HexBoard board = make_board(13, 11);
	BattleUnit actor = make_unit(1u, Team::Enemy, at(1, 1));
	BattleUnit target = make_unit(2u, Team::Player, at(10, 8));
	std::vector<BattleUnit> units{actor, target};
	core::Rng rng{11u};
	const AiDecision decision = core::tactics::decide_unit_action(
		board, units, 1u, nullptr, core::tactics::default_ai_tuning(), rng);
	ASSERT_EQ(static_cast<uint8_t>(decision.action), static_cast<uint8_t>(AiAction::Move));
	ASSERT_EQ(decision.target_unit, 2u);
	ASSERT_TRUE(board.in_bounds(decision.move_to));
	ASSERT_NE(board.move_cost(decision.move_to), core::tactics::IMPASSABLE_MOVE_COST);
	ASSERT_TRUE(
		core::hex_distance(decision.move_to, target.pos)
		< core::hex_distance(actor.pos, target.pos)
	);
	ASSERT_TRUE(
		core::hex_distance(decision.move_to, actor.pos) <= static_cast<int32_t>(actor.ap)
	);
}

TEST_CASE(tactics_ai, ai_attacks_when_in_range) {
	// 场景 1：赤尾鼓三个技能全是 power=0 的功能技 → 只能普攻。
	{
		HexBoard board = make_board(9, 9);
		BattleUnit actor = make_unit(1u, Team::Enemy, at(4, 4));
		actor.main_hand = core::data::Weapon::CrimsonTailDrum;
		actor.off_hand = core::data::Weapon::CrimsonTailDrum;
		BattleUnit target = make_unit(2u, Team::Player, at(5, 4));
		std::vector<BattleUnit> units{actor, target};
		core::Rng rng{21u};
		const AiDecision decision = core::tactics::decide_unit_action(
			board, units, 1u, nullptr, core::tactics::default_ai_tuning(), rng);
		ASSERT_EQ(
			static_cast<uint8_t>(decision.action),
			static_cast<uint8_t>(AiAction::Attack)
		);
		ASSERT_EQ(decision.target_unit, 2u);
		ASSERT_EQ(decision.part_index, core::tactics::AI_NO_PART);
		ASSERT_EQ(decision.move_to.q, actor.pos.q);
		ASSERT_EQ(decision.move_to.r, actor.pos.r);
	}
	// 场景 2：全部武器技能在冷却 → 退回普攻。
	{
		HexBoard board = make_board(9, 9);
		BattleUnit actor = make_unit(1u, Team::Enemy, at(4, 4));
		BattleUnit target = make_unit(2u, Team::Player, at(5, 4));
		const BattleSkillBar bar = core::tactics::skill_bar(actor);
		for (uint8_t slot = 0; slot < bar.count; ++slot) {
			actor.cooldowns[static_cast<std::size_t>(bar.skills[slot])] = 2;
		}
		std::vector<BattleUnit> units{actor, target};
		core::Rng rng{22u};
		const AiDecision decision = core::tactics::decide_unit_action(
			board, units, 1u, nullptr, core::tactics::default_ai_tuning(), rng);
		ASSERT_EQ(
			static_cast<uint8_t>(decision.action),
			static_cast<uint8_t>(AiAction::Attack)
		);
		ASSERT_EQ(decision.target_unit, 2u);
	}
}

TEST_CASE(tactics_ai, ai_uses_skill_when_affordable) {
	const core::tactics::AiTuning& tuning = core::tactics::default_ai_tuning();
	HexBoard board = make_board(9, 9);
	const auto make_caster = []() {
		BattleUnit actor = make_unit(1u, Team::Enemy, at(2, 4));
		actor.main_hand = core::data::Weapon::BiFangFireFan;
		actor.off_hand = core::data::Weapon::BiFangFireFan;
		set_attrs(actor, 30, 30, 40, 60);
		actor.ap = 4;
		return actor;
	};
	BattleUnit target = make_unit(2u, Team::Player, at(5, 4)); // 距离 3，法扇 1-7 内

	// 伤害最高的可用技能 = 天火术（190 威力）。
	{
		BattleUnit actor = make_caster();
		std::vector<BattleUnit> units{actor, target};
		core::Rng rng{31u};
		const AiDecision decision =
			core::tactics::decide_unit_action(board, units, 1u, nullptr, tuning, rng);
		ASSERT_EQ(
			static_cast<uint8_t>(decision.action),
			static_cast<uint8_t>(AiAction::Skill)
		);
		ASSERT_EQ(decision.target_unit, 2u);
		ASSERT_EQ(decision.part_index, core::tactics::AI_NO_PART);
		const BattleSkillBar bar = core::tactics::skill_bar(units[0]);
		ASSERT_TRUE(decision.skill_index < bar.count);
		ASSERT_EQ(bar.skills[decision.skill_index], core::data::Skill::SkyFire);
		ASSERT_EQ(
			units[0].cooldowns[static_cast<std::size_t>(core::data::Skill::SkyFire)],
			uint8_t{0}
		);
	}
	// 天火术进冷却 → 选次高伤技能（燎原火鸦），不会选冷却中的天火术。
	{
		BattleUnit actor = make_caster();
		actor.cooldowns[static_cast<std::size_t>(core::data::Skill::SkyFire)] = 1;
		std::vector<BattleUnit> units{actor, target};
		core::Rng rng{32u};
		const AiDecision decision =
			core::tactics::decide_unit_action(board, units, 1u, nullptr, tuning, rng);
		ASSERT_EQ(
			static_cast<uint8_t>(decision.action),
			static_cast<uint8_t>(AiAction::Skill)
		);
		const BattleSkillBar bar = core::tactics::skill_bar(units[0]);
		ASSERT_TRUE(decision.skill_index < bar.count);
		ASSERT_EQ(bar.skills[decision.skill_index], core::data::Skill::FireCrow);
	}
	// AP 不足（技能 >=2 AP、普攻 1 AP）→ 普攻。
	{
		BattleUnit actor = make_caster();
		actor.ap = 1;
		std::vector<BattleUnit> units{actor, target};
		core::Rng rng{33u};
		const AiDecision decision =
			core::tactics::decide_unit_action(board, units, 1u, nullptr, tuning, rng);
		ASSERT_EQ(
			static_cast<uint8_t>(decision.action),
			static_cast<uint8_t>(AiAction::Attack)
		);
		ASSERT_EQ(decision.target_unit, 2u);
	}
}

TEST_CASE(tactics_ai, low_hp_unit_defends_or_flees) {
	// 远离边缘且 4 AP 内到不了撤离格 → 防御。
	{
		HexBoard board = make_board(13, 11);
		BattleUnit actor = make_unit(1u, Team::Enemy, at(6, 5));
		set_low_hp(actor);
		BattleUnit target = make_unit(2u, Team::Player, at(11, 9));
		std::vector<BattleUnit> units{actor, target};
		core::Rng rng{41u};
		const AiDecision decision = core::tactics::decide_unit_action(
			board, units, 1u, nullptr, core::tactics::default_ai_tuning(), rng);
		ASSERT_EQ(
			static_cast<uint8_t>(decision.action),
			static_cast<uint8_t>(AiAction::Defend)
		);
	}
	// 靠近边缘且 AP 可达撤离格 → 撤离到边缘格。
	{
		HexBoard board = make_board(7, 7);
		BattleUnit actor = make_unit(1u, Team::Enemy, at(1, 1));
		set_low_hp(actor);
		BattleUnit target = make_unit(2u, Team::Player, at(5, 5));
		std::vector<BattleUnit> units{actor, target};
		core::Rng rng{42u};
		const AiDecision decision = core::tactics::decide_unit_action(
			board, units, 1u, nullptr, core::tactics::default_ai_tuning(), rng);
		ASSERT_EQ(
			static_cast<uint8_t>(decision.action),
			static_cast<uint8_t>(AiAction::Flee)
		);
		ASSERT_TRUE(on_board_edge(board, decision.move_to));
		ASSERT_EQ(decision.target_unit, core::tactics::AI_NO_TARGET);
	}
}

TEST_CASE(tactics_ai, boss_parts_count_matches_body_size) {
	struct Row {
		core::data::Species species;
		uint8_t body_size;
		uint8_t expected_parts;
	};
	const std::array<Row, 4> rows{{
		{.species = core::data::Species::QiongQi, .body_size = 3, .expected_parts = 3},
		{.species = core::data::Species::BaShe, .body_size = 4, .expected_parts = 4},
		{.species = core::data::Species::TaoTie, .body_size = 7, .expected_parts = 7},
		// 体型 1 的祥兽/凶兽没有独立部位。
		{.species = core::data::Species::Zheng, .body_size = 1, .expected_parts = 0},
	}};
	for (const Row& row : rows) {
		BattleUnit unit = make_unit(1u, Team::Enemy, at(1, 1));
		const auto made =
			core::tactics::make_boss_parts(core::data::species_def(row.species), unit, 9001u);
		ASSERT_OK(made);
		ASSERT_EQ(made->part_count, row.expected_parts);
		ASSERT_EQ(core::data::species_def(row.species).body_size, row.body_size);
		ASSERT_TRUE(made->part_count <= core::tactics::BOSS_PART_CAPACITY);
		for (uint8_t index = 0; index < made->part_count; ++index) {
			const BossPart& part = made->parts[index];
			ASSERT_EQ(part.index, index);
			ASSERT_EQ(part.body_slot, index);
			ASSERT_TRUE(part.hp > 0);
			ASSERT_EQ(part.hp, part.hp_max);
			ASSERT_TRUE(part.speed > 0);
			ASSERT_TRUE(part.skill_count >= 1u);
			ASSERT_FALSE(part.destroyed);
			ASSERT_EQ(
				part.next_act,
				static_cast<uint16_t>(1000u / static_cast<uint32_t>(part.speed))
			);
			for (uint8_t slot = 0; slot < part.skill_count; ++slot) {
				ASSERT_TRUE(part.skill_ids[slot] < core::data::SKILL_COUNT);
			}
		}
	}
	// 同 (species, seed) 生成逐位一致。
	{
		BattleUnit unit_a = make_unit(1u, Team::Enemy, at(1, 1));
		BattleUnit unit_b = make_unit(1u, Team::Enemy, at(1, 1));
		const auto a = core::tactics::make_boss_parts(
			core::data::species_def(core::data::Species::TaoTie), unit_a, 777u);
		const auto b = core::tactics::make_boss_parts(
			core::data::species_def(core::data::Species::TaoTie), unit_b, 777u);
		ASSERT_OK(a);
		ASSERT_OK(b);
		ASSERT_EQ(a->part_count, b->part_count);
		for (uint8_t index = 0; index < a->part_count; ++index) {
			ASSERT_EQ(a->parts[index].hp_max, b->parts[index].hp_max);
			ASSERT_EQ(a->parts[index].speed, b->parts[index].speed);
			ASSERT_EQ(a->parts[index].skill_count, b->parts[index].skill_count);
		}
	}
	// 非法体型（2 格）→ Error::InvalidArgument。
	{
		core::data::SpeciesDef custom{};
		custom.body_size = 2;
		BattleUnit unit = make_unit(1u, Team::Enemy, at(1, 1));
		const auto made = core::tactics::make_boss_parts(custom, unit, 1u);
		ASSERT_ERR(made);
		ASSERT_EQ(made.error(), core::Error::InvalidArgument);
	}
}

TEST_CASE(tactics_ai, boss_part_damage_destroys_and_disables_skill) {
	BattleUnit boss = make_unit(1u, Team::Enemy, at(3, 3));
	BossPartSetup setup = build_parts(core::data::Species::QiongQi, boss, 5150u);
	ASSERT_EQ(setup.part_count, uint8_t{3});

	const uint8_t part_index = 1;
	ASSERT_FALSE(setup.parts[part_index].destroyed);
	ASSERT_TRUE(setup.parts[part_index].skill_count >= 1u);
	const uint32_t skill_id = setup.parts[part_index].skill_ids[0];
	ASSERT_TRUE(
		core::tactics::boss_part_skill_available(setup, part_index, skill_id)
	);
	ASSERT_TRUE(core::tactics::boss_skill_available(setup, skill_id));

	// 差 1 点伤害：未破坏，技能仍可用。
	const int32_t hp_before = setup.parts[part_index].hp;
	ASSERT_FALSE(
		core::tactics::damage_boss_part(setup, part_index, hp_before - 1)
	);
	ASSERT_EQ(setup.parts[part_index].hp, int32_t{1});
	ASSERT_FALSE(setup.parts[part_index].destroyed);
	ASSERT_TRUE(
		core::tactics::boss_part_skill_available(setup, part_index, skill_id)
	);

	// 补 1 点：部位破坏 → hp=0、技能禁用（唯一驱动部位）。
	ASSERT_TRUE(core::tactics::damage_boss_part(setup, part_index, 1));
	ASSERT_TRUE(setup.parts[part_index].destroyed);
	ASSERT_EQ(setup.parts[part_index].hp, int32_t{0});
	ASSERT_FALSE(
		core::tactics::boss_part_skill_available(setup, part_index, skill_id)
	);
	ASSERT_FALSE(core::tactics::boss_skill_available(setup, skill_id));
	// 其它部位技能仍然可用。
	ASSERT_TRUE(
		core::tactics::boss_skill_available(setup, setup.parts[2].skill_ids[0])
	);
	// 已毁部位重复结算幂等（true），不再扣血。
	ASSERT_TRUE(core::tactics::damage_boss_part(setup, part_index, 999));
	ASSERT_EQ(setup.parts[part_index].hp, int32_t{0});
	// 非法下标 → false。
	ASSERT_FALSE(
		core::tactics::damage_boss_part(setup, setup.part_count, 10)
	);
	ASSERT_FALSE(
		core::tactics::damage_boss_part(setup, core::tactics::BOSS_PART_NONE, 10)
	);
}

TEST_CASE(tactics_ai, destroyed_flight_part_disables_flight) {
	// 穷奇 signature 含「双翼/飞行」→ 初始会飞，断翼部位破坏后禁飞。
	BattleUnit boss = make_unit(1u, Team::Enemy, at(3, 3));
	BossPartSetup setup = build_parts(core::data::Species::QiongQi, boss, 6161u);
	ASSERT_TRUE(core::tactics::species_is_flying(core::data::Species::QiongQi));
	ASSERT_TRUE(boss.flying);
	ASSERT_FALSE(boss.flight_disabled);
	const uint8_t flight_part = core::tactics::boss_flight_part(setup);
	ASSERT_NE(flight_part, core::tactics::BOSS_PART_NONE);
	ASSERT_TRUE(setup.parts[flight_part].disables_flight);
	ASSERT_TRUE(core::tactics::damage_boss_part(
		setup,
		flight_part,
		setup.parts[flight_part].hp
	));
	ASSERT_TRUE(setup.owner != nullptr);
	ASSERT_FALSE(setup.owner->flying);
	ASSERT_TRUE(setup.owner->flight_disabled);
	ASSERT_FALSE(boss.flying); // owner 指针指向同一单位

	// 不会飞的妖王（夔牛）→ 没有断翼部位。
	BattleUnit ox = make_unit(2u, Team::Enemy, at(3, 3));
	BossPartSetup ox_setup = build_parts(core::data::Species::KuiNiu, ox, 6162u);
	ASSERT_EQ(ox_setup.part_count, uint8_t{7});
	ASSERT_FALSE(ox.flying);
	ASSERT_EQ(core::tactics::boss_flight_part(ox_setup), core::tactics::BOSS_PART_NONE);

	// 体型 1 的飞禽（蛊雕）：没有部位，但仍标记飞行供 P2.6 装配复用。
	BattleUnit bird = make_unit(3u, Team::Enemy, at(3, 3));
	BossPartSetup bird_setup = build_parts(core::data::Species::GuDiao, bird, 6163u);
	ASSERT_EQ(bird_setup.part_count, uint8_t{0});
	ASSERT_TRUE(bird.flying);
}

TEST_CASE(tactics_ai, boss_part_timeline_advances_independently) {
	BattleUnit boss = make_unit(1u, Team::Enemy, at(3, 3));
	BossPartSetup setup = build_parts(core::data::Species::QiongQi, boss, 7171u);
	ASSERT_EQ(setup.part_count, uint8_t{3});
	// 手动设定：慢 50(间隔 20) / 中 100(间隔 10) / 快 200(间隔 5)。
	setup.parts[0].speed = 100;
	setup.parts[0].next_act = 10;
	setup.parts[1].speed = 50;
	setup.parts[1].next_act = 20;
	setup.parts[2].speed = 200;
	setup.parts[2].next_act = 5;
	setup.clock = 0;
	std::array<uint32_t, 8> acts{};
	std::array<uint16_t, 8> initial{};
	for (uint8_t index = 0; index < setup.part_count; ++index) {
		initial[index] = setup.parts[index].next_act;
	}
	for (uint32_t tick = 0; tick < 40; ++tick) {
		const uint8_t acted = core::tactics::step_boss_part_timeline(setup, 1);
		if (acted == core::tactics::BOSS_PART_NONE) {
			continue;
		}
		ASSERT_TRUE(acted < setup.part_count);
		++acts[acted];
	}
	ASSERT_TRUE(acts[2] > acts[1]); // 快部位行动更频繁
	ASSERT_TRUE(acts[2] > acts[0]);
	ASSERT_TRUE(acts[0] + acts[1] + acts[2] >= 8u);
	// 各部位 next_act 独立推进：初值 + 行动次数 × 自身间隔。
	for (uint8_t index = 0; index < setup.part_count; ++index) {
		const uint32_t interval =
			1000u / static_cast<uint32_t>(setup.parts[index].speed);
		ASSERT_EQ(
			setup.parts[index].next_act,
			static_cast<uint16_t>(initial[index] + acts[index] * interval)
		);
	}
	ASSERT_EQ(setup.clock, uint32_t{40});

	// 部位破坏 → 该部位不再调度；其它部位继续按自身时间轴推进。
	const uint16_t destroyed_next = setup.parts[0].next_act;
	ASSERT_TRUE(core::tactics::damage_boss_part(setup, 0, setup.parts[0].hp));
	for (uint32_t tick = 0; tick < 10; ++tick) {
		const uint8_t acted = core::tactics::step_boss_part_timeline(setup, 1);
		ASSERT_NE(acted, uint8_t{0});
	}
	ASSERT_EQ(setup.parts[0].next_act, destroyed_next);
	ASSERT_TRUE(setup.clock > uint32_t{40});

	// tick_advance=0 且没有到期部位 → 不行动。
	BattleUnit fresh = make_unit(2u, Team::Enemy, at(3, 3));
	BossPartSetup fresh_setup = build_parts(core::data::Species::QiongQi, fresh, 7172u);
	ASSERT_EQ(
		core::tactics::step_boss_part_timeline(fresh_setup, 0),
		core::tactics::BOSS_PART_NONE
	);
}

TEST_CASE(tactics_ai, ai_never_targets_dead_or_out_of_board_units) {
	HexBoard board = make_board(7, 7);
	BattleUnit actor = make_unit(1u, Team::Enemy, at(3, 3));
	BattleUnit dead = make_unit(2u, Team::Player, at(3, 4));
	dead.alive = false;
	BattleUnit out_of_board =
		make_unit(3u, Team::Player, HexPos{.q = 500, .r = -500});
	ASSERT_FALSE(board.in_bounds(out_of_board.pos));
	BattleUnit alive_far = make_unit(4u, Team::Player, at(0, 0));
	std::vector<BattleUnit> units{actor, dead, out_of_board, alive_far};
	core::Rng rng{51u};
	const AiDecision decision = core::tactics::decide_unit_action(
		board, units, 1u, nullptr, core::tactics::default_ai_tuning(), rng);
	ASSERT_NE(decision.target_unit, 2u);
	ASSERT_NE(decision.target_unit, 3u);
	ASSERT_EQ(decision.target_unit, 4u);
	ASSERT_EQ(static_cast<uint8_t>(decision.action), static_cast<uint8_t>(AiAction::Move));

	// 没有合法敌对目标 → 防御且 target = AI_NO_TARGET。
	BattleUnit lonely = make_unit(5u, Team::Enemy, at(2, 2));
	std::vector<BattleUnit> no_target_units{lonely, dead};
	core::Rng no_target_rng{52u};
	const AiDecision idle = core::tactics::decide_unit_action(
		board, no_target_units, 5u, nullptr, core::tactics::default_ai_tuning(), no_target_rng);
	ASSERT_EQ(static_cast<uint8_t>(idle.action), static_cast<uint8_t>(AiAction::Defend));
	ASSERT_EQ(idle.target_unit, core::tactics::AI_NO_TARGET);
}

TEST_CASE(tactics_ai, species_matrix_decisions_are_valid) {
	const core::tactics::AiTuning& tuning = core::tactics::default_ai_tuning();
	for (std::size_t index = 0; index < core::data::SPECIES_DEFS.size(); ++index) {
		const auto species = static_cast<core::data::Species>(index);
		for (std::uint8_t mode = 0; mode < 3; ++mode) {
			const auto situation = static_cast<MatrixSituation>(mode);
			const bool ok = species_matrix_case(species, situation, tuning);
			if (!ok) {
				std::println(
					"[tactics_ai] matrix failure: species={} situation={}",
					static_cast<int>(index),
					static_cast<int>(mode)
				);
			}
			ASSERT_TRUE(ok);
		}
	}
}

TEST_CASE(tactics_ai, ai_decision_time_budget) {
	HexBoard board = make_board(13, 11);
	BattleUnit actor = make_unit(1u, Team::Enemy, at(0, 0));
	BattleUnit target = make_unit(2u, Team::Player, at(12, 10));
	std::vector<BattleUnit> units{actor, target};
	const core::tactics::AiTuning& tuning = core::tactics::default_ai_tuning();
	core::Rng rng{77u};
	const auto started = std::chrono::steady_clock::now();
	for (uint32_t iteration = 0; iteration < 1000; ++iteration) {
		const AiDecision decision =
			core::tactics::decide_unit_action(board, units, 1u, nullptr, tuning, rng);
		if (iteration == 0) {
			ASSERT_EQ(
				static_cast<uint8_t>(decision.action),
				static_cast<uint8_t>(AiAction::Move)
			);
		}
	}
	const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - started
	);
	std::println("[tactics_ai] 1000 decisions in {} ms", elapsed.count());
	ASSERT_TRUE(elapsed.count() <= 20);
}
