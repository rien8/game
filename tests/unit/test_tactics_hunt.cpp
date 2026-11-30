#include "test_framework.h"

// P2.6 围猎与副本流程单测（15 条）：
//   建场装配 / 确定性 / 双方碾压 / 超时封顶 / 贡献度 / 妖王部位破坏 / 友军贡献 /
//   撤离与死亡口径 / 副本团灭停止 / 层间回复与倒地不复活 / 副本通关 / 非法输入 /
//   12v8 耗时预算 / 击杀物种回写。
//
// 所有局面都由 HuntSetup 程序化构造（不依赖 sim / world 模块），随机只来自
// BattleSim 内部 Tactics 流，因此断言全部是整数逐位比较。

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <print>

#include "base/error.h"
#include "base/hex.h"
#include "data/defs_common.h"
#include "data/species_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_ai.h"
#include "tactics/battle_types.h"
#include "tactics/battlefield.h"
#include "tactics/hunt_flow.h"

namespace {

using core::HexPos;
using core::tactics::BattleKind;
using core::tactics::Battlefield;
using core::tactics::build_hunt_battle;
using core::tactics::DungeonRunResult;
using core::tactics::DungeonRunSetup;
using core::tactics::FieldSize;
using core::tactics::FieldZone;
using core::tactics::HuntBattle;
using core::tactics::HuntContribution;
using core::tactics::HuntFighter;
using core::tactics::HuntResult;
using core::tactics::HuntSetup;
using core::tactics::run_dungeon;
using core::tactics::run_hunt;
using core::tactics::Team;

constexpr std::size_t ATTR_STR = static_cast<std::size_t>(core::data::Attr::Str);
constexpr std::size_t ATTR_CON = static_cast<std::size_t>(core::data::Attr::Con);
constexpr std::size_t ATTR_AGI = static_cast<std::size_t>(core::data::Attr::Agi);
constexpr std::size_t ATTR_SPI = static_cast<std::size_t>(core::data::Attr::Spi);

constexpr core::data::Weapon AXE = core::data::Weapon::BoneSplittingAxe;

// --- 参战者构造 -------------------------------------------------------------

[[nodiscard]] HuntFighter make_human(
	uint8_t squad,
	uint16_t hp,
	uint16_t hp_max,
	core::data::Weapon weapon,
	uint16_t str,
	uint16_t con,
	uint16_t agi,
	uint16_t spi
) {
	HuntFighter fighter{};
	fighter.squad = squad;
	fighter.team = Team::Player;
	fighter.species = core::data::Species::Count; // 人类
	fighter.body_size = 1;
	fighter.attrs = {str, con, agi, spi, 0, 0};
	fighter.hp = hp;
	fighter.hp_max = hp_max;
	fighter.weapon = weapon;
	return fighter;
}

[[nodiscard]] HuntFighter make_beast(
	core::data::Species species,
	uint16_t hp,
	uint16_t hp_max,
	core::data::Weapon weapon,
	bool is_boss = false
) {
	const core::data::SpeciesDef& def = core::data::species_def(species);
	HuntFighter fighter = make_human(
		0,
		hp,
		hp_max,
		weapon,
		def.base_str,
		def.base_con,
		def.base_agi,
		def.base_spi
	);
	fighter.team = Team::Enemy;
	fighter.species = species;
	fighter.body_size = def.body_size;
	fighter.is_boss = is_boss;
	return fighter;
}

void set_beast_attrs(HuntFighter& fighter, uint16_t str, uint16_t con, uint16_t agi, uint16_t spi) {
	fighter.attrs = {str, con, agi, spi, 0, 0};
}

[[nodiscard]] HuntFighter strong_human(uint8_t squad) {
	// 力 300：碎骨短斧伤害 ≈ 40 * (1000 + 3000) / 1000 = 160（未扣护甲）。
	return make_human(squad, 5000, 5000, AXE, 300, 120, 80, 100);
}

[[nodiscard]] HuntFighter weak_human(uint8_t squad, uint16_t hp, uint16_t hp_max) {
	return make_human(squad, hp, hp_max, AXE, 5, 5, 10, 5);
}

[[nodiscard]] HuntFighter weak_beast(core::data::Species species, uint16_t hp, uint16_t hp_max) {
	return make_beast(species, hp, hp_max, AXE);
}

[[nodiscard]] HuntFighter tank_beast(core::data::Species species) {
	HuntFighter fighter = make_beast(species, 5000, 5000, AXE);
	set_beast_attrs(fighter, 2000, 100, 100, 100);
	return fighter;
}

// --- 战场 / 副本构造 --------------------------------------------------------

[[nodiscard]] HuntSetup make_hunt(uint64_t seed, uint8_t player_count, uint8_t enemy_count) {
	HuntSetup setup{};
	setup.seed = seed;
	setup.kind = BattleKind::Hunt;
	setup.size = FieldSize::Medium;
	setup.world_center = core::TilePos{.x = 24, .y = 24};
	setup.domain = core::data::Domain::FertilePlains;
	setup.player_count = player_count;
	setup.enemy_count = enemy_count;
	return setup;
}

[[nodiscard]] DungeonRunSetup make_dungeon(
	uint64_t seed,
	uint8_t floor_count,
	uint16_t heal_per_mille
) {
	DungeonRunSetup setup{};
	setup.floor_count = floor_count;
	setup.heal_per_mille = heal_per_mille;
	for (uint8_t floor = 0; floor < floor_count; ++floor) {
		setup.floors[floor] = make_hunt(seed + static_cast<uint64_t>(floor) * 1000u, 2, 1);
		setup.floors[floor].kind = BattleKind::Dungeon;
		setup.floors[floor].size = FieldSize::Small;
	}
	return setup;
}

// --- 结果比较 ---------------------------------------------------------------

[[nodiscard]] bool same_hunt_result(const HuntResult& lhs, const HuntResult& rhs) {
	if (lhs.finished != rhs.finished || lhs.winner != rhs.winner || lhs.turns != rhs.turns
		|| lhs.battle_hash != rhs.battle_hash || lhs.part_break_mask != rhs.part_break_mask
		|| lhs.killed_species_count != rhs.killed_species_count
		|| lhs.contribution_count != rhs.contribution_count) {
		return false;
	}
	for (std::size_t index = 0; index < lhs.player_hp.size(); ++index) {
		if (lhs.player_hp[index] != rhs.player_hp[index]
			|| lhs.player_survived[index] != rhs.player_survived[index]
			|| lhs.player_extracted[index] != rhs.player_extracted[index]) {
			return false;
		}
	}
	for (std::size_t index = 0; index < lhs.enemy_killed.size(); ++index) {
		if (lhs.enemy_killed[index] != rhs.enemy_killed[index]) {
			return false;
		}
	}
	for (std::size_t index = 0; index < lhs.killed_species.size(); ++index) {
		if (static_cast<uint8_t>(lhs.killed_species[index])
			!= static_cast<uint8_t>(rhs.killed_species[index])) {
			return false;
		}
	}
	for (std::size_t index = 0; index < lhs.contributions.size(); ++index) {
		const HuntContribution& left = lhs.contributions[index];
		const HuntContribution& right = rhs.contributions[index];
		if (left.squad != right.squad || left.damage != right.damage || left.kills != right.kills
			|| left.score != right.score) {
			return false;
		}
	}
	return true;
}

[[nodiscard]] const HuntContribution* find_contribution(const HuntResult& result, uint8_t squad) {
	for (uint8_t index = 0; index < result.contribution_count; ++index) {
		if (result.contributions[index].squad == squad) {
			return &result.contributions[index];
		}
	}
	return nullptr;
}

[[nodiscard]] bool hunt_fails_with(const HuntSetup& setup, core::Error expected) {
	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	return !result.has_value() && result.error() == expected;
}

} // namespace

// 1) 建场：单位数 / 阵营 / 位置在部署区 / 敌方数 / 属性映射正确。
TEST_CASE(tactics_hunt, builds_valid_battle_from_setup) {
	HuntSetup setup = make_hunt(20261201u, 3, 4);
	setup.players[0] = make_human(0, 120, 150, AXE, 40, 30, 50, 20);
	setup.players[1] = make_human(1, 100, 100, AXE, 60, 40, 30, 10);
	setup.players[2] = make_human(2, 80, 200, AXE, 20, 20, 20, 20);
	setup.allies[0] = make_human(4, 90, 90, AXE, 35, 25, 45, 15);
	setup.allies[1] = make_beast(core::data::Species::LuShu, 80, 80, AXE);
	setup.allies[1].squad = 5;
	setup.ally_count = 2;
	setup.enemies[0] = weak_beast(core::data::Species::Zheng, 60, 60);
	setup.enemies[1] = weak_beast(core::data::Species::GuDiao, 55, 65);
	setup.enemies[2] = weak_beast(core::data::Species::Bo, 70, 70);
	setup.enemies[3] = weak_beast(core::data::Species::Zheng, 50, 80);
	setup.enemy_count = 4;

	const std::expected<HuntBattle, core::Error> built = build_hunt_battle(setup);
	ASSERT_OK(built);
	const HuntBattle& battle = *built;

	ASSERT_EQ(battle.unit_count, 9);
	ASSERT_EQ(battle.player_count, 3);
	ASSERT_EQ(battle.ally_count, 2);
	ASSERT_EQ(battle.enemy_count, 4);
	ASSERT_TRUE(battle.field.kind == BattleKind::Hunt);
	ASSERT_TRUE(battle.field.size == FieldSize::Medium);
	ASSERT_TRUE(core::tactics::battlefield_connected(battle.field));
	ASSERT_TRUE(battle.field.player_deploy_count >= 8);
	ASSERT_TRUE(battle.field.enemy_deploy_count >= 8);

	// 玩家 / 友军：Team::Player，位置在玩家部署区。
	for (std::size_t index = 0; index < 5; ++index) {
		ASSERT_TRUE(battle.units[index].team == Team::Player);
		ASSERT_TRUE(battle.units[index].pos == battle.field.player_deploy[index]);
		ASSERT_TRUE(battle.field.zone_at(battle.units[index].pos) == FieldZone::DeployPlayer);
	}
	ASSERT_EQ(battle.units[0].hp, 120u);
	ASSERT_EQ(battle.units[0].hp_max, 150u);
	ASSERT_TRUE(battle.units[0].main_hand == AXE);
	ASSERT_EQ(battle.units[0].speed, 50u);
	ASSERT_EQ(battle.units[2].hp, 80u);
	ASSERT_EQ(battle.units[2].hp_max, 200u);

	// 异兽：Team::Enemy，位置在敌方部署区，体型 / 智力 / 攻击性来自 SpeciesDef。
	for (std::size_t enemy = 0; enemy < 4; ++enemy) {
		const std::size_t unit_index = 5 + enemy;
		const HuntFighter& fighter = setup.enemies[enemy];
		ASSERT_TRUE(battle.units[unit_index].team == Team::Enemy);
		ASSERT_TRUE(battle.units[unit_index].pos == battle.field.enemy_deploy[enemy]);
		ASSERT_TRUE(battle.field.zone_at(battle.units[unit_index].pos) == FieldZone::DeployEnemy);
		ASSERT_EQ(battle.units[unit_index].body_size, core::data::species_def(fighter.species).body_size);
		ASSERT_EQ(battle.units[unit_index].intelligence, core::tactics::species_intelligence(fighter.species));
		ASSERT_EQ(battle.units[unit_index].aggression, core::data::species_def(fighter.species).aggression);
	}
	ASSERT_EQ(battle.units[5].hp, 60u);
	ASSERT_EQ(battle.units[6].hp, 55u);
	ASSERT_EQ(battle.units[6].hp_max, 65u);
	// 人类参战者：智力 1 / 攻击性 50。
	ASSERT_EQ(battle.units[0].intelligence, 1u);
	ASSERT_EQ(battle.units[0].aggression, 50u);
}

// 2) 确定性：同 setup 两次 run_hunt 的 hash / 回合 / 全部结果数组 / 贡献度逐位一致。
TEST_CASE(tactics_hunt, run_hunt_is_deterministic) {
	HuntSetup setup = make_hunt(9911u, 3, 2);
	setup.max_turns = 120;
	setup.players[0] = make_human(0, 400, 500, AXE, 100, 60, 55, 40);
	setup.players[1] = make_human(1, 450, 500, AXE, 80, 80, 40, 30);
	setup.players[2] = make_human(1, 300, 300, AXE, 60, 40, 70, 60);
	setup.enemies[0] = make_beast(core::data::Species::Zheng, 300, 300, AXE);
	setup.enemies[1] = make_beast(core::data::Species::YongHe, 350, 350, AXE);

	const std::expected<HuntResult, core::Error> first = run_hunt(setup);
	const std::expected<HuntResult, core::Error> second = run_hunt(setup);
	ASSERT_OK(first);
	ASSERT_OK(second);
	ASSERT_TRUE(same_hunt_result(*first, *second));
	ASSERT_TRUE(first->battle_hash != 0u);
	ASSERT_TRUE(first->finished);
	// 至少发生过一方动作（回合计数 > 0）。
	ASSERT_TRUE(first->turns > 0u);
}

// 3) 强玩家 vs 弱敌 → Player 胜、战斗结束。
TEST_CASE(tactics_hunt, overwhelming_players_win) {
	HuntSetup setup = make_hunt(4001u, 4, 3);
	setup.players[0] = strong_human(0);
	setup.players[1] = strong_human(0);
	setup.players[2] = strong_human(1);
	setup.players[3] = strong_human(1);
	setup.enemies[0] = weak_beast(core::data::Species::Zheng, 3, 3);
	setup.enemies[1] = weak_beast(core::data::Species::Bo, 3, 3);
	setup.enemies[2] = weak_beast(core::data::Species::LiLi, 3, 3);

	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->finished);
	ASSERT_TRUE(result->winner == Team::Player);
	ASSERT_TRUE(result->enemy_killed[0] && result->enemy_killed[1] && result->enemy_killed[2]);
	ASSERT_TRUE(result->player_survived[0] && result->player_survived[1]
				&& result->player_survived[2] && result->player_survived[3]);
}

// 4) 强敌 vs 弱玩家 → Enemy 胜、战斗结束。
TEST_CASE(tactics_hunt, overwhelming_enemies_win) {
	HuntSetup setup = make_hunt(4002u, 3, 2);
	setup.players[0] = weak_human(0, 20, 20);
	setup.players[1] = weak_human(1, 20, 20);
	setup.players[2] = weak_human(1, 20, 20);
	setup.enemies[0] = tank_beast(core::data::Species::YongHe);
	setup.enemies[1] = tank_beast(core::data::Species::ZhuHuai);

	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->finished);
	ASSERT_TRUE(result->winner == Team::Enemy);
	for (std::size_t index = 0; index < 3; ++index) {
		const bool removed = !result->player_survived[index] || result->player_extracted[index];
		ASSERT_TRUE(removed);
	}
}

// 5) 超时封顶：双方都打不死 → turns <= max_turns 且 finished（超时判 Player 未胜）。
TEST_CASE(tactics_hunt, max_turns_caps_run) {
	HuntSetup setup = make_hunt(4003u, 2, 1);
	setup.max_turns = 24;
	setup.players[0] = make_human(0, 60000, 60000, AXE, 1, 1, 10, 1);
	setup.players[1] = make_human(1, 60000, 60000, AXE, 1, 1, 10, 1);
	setup.enemies[0] = make_beast(core::data::Species::YongHe, 60000, 60000, AXE);
	set_beast_attrs(setup.enemies[0], 1, 1, 10, 1);

	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->finished);
	ASSERT_TRUE(result->turns <= setup.max_turns);
	ASSERT_EQ(result->turns, setup.max_turns);
	ASSERT_TRUE(result->winner == Team::Enemy); // 超时 = Player 未胜
	ASSERT_TRUE(result->player_hp[0] > 0);
	ASSERT_FALSE(result->enemy_killed[0]);
}

// 6) 贡献度：damage 总和 == 记录伤害（500 = 敌方 hp_max），kills / score 口径正确。
TEST_CASE(tactics_hunt, contributions_match_damage_and_kills) {
	// YongHe 攻击性 75（>= 75 不触发 AI 撤退），保证敌方被击杀而不是撤离。
	HuntSetup setup = make_hunt(4004u, 1, 1);
	setup.players[0] = strong_human(0);
	setup.enemies[0] = make_beast(core::data::Species::YongHe, 500, 500, AXE);

	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->finished);
	ASSERT_TRUE(result->winner == Team::Player);
	ASSERT_TRUE(result->enemy_killed[0]);
	ASSERT_EQ(result->contribution_count, 1);
	const HuntContribution& contribution = result->contributions[0];
	ASSERT_EQ(contribution.squad, 0);
	ASSERT_EQ(contribution.damage, 500u); // 实际 HP 损失（击杀即封顶）
	ASSERT_EQ(contribution.kills, 1u);
	ASSERT_EQ(contribution.score, contribution.damage + contribution.kills * 100u);
	ASSERT_EQ(contribution.score, 600u);
}

// 7) 妖王部位：is_boss + 体型 3 → 部位表被装配；高伤害触发部位破坏位掩码。
TEST_CASE(tactics_hunt, boss_parts_created_and_break_mask_updates) {
	HuntSetup boss_setup = make_hunt(4005u, 1, 1);
	boss_setup.players[0] = make_human(0, 5000, 5000, AXE, 2000, 500, 200, 500);
	boss_setup.enemies[0] = make_beast(core::data::Species::QiongQi, 5000, 5000, AXE, true);

	const std::expected<HuntResult, core::Error> boss_result = run_hunt(boss_setup);
	ASSERT_OK(boss_result);
	ASSERT_TRUE(boss_result->part_break_mask != 0u); // 部位被破坏
	ASSERT_TRUE((boss_result->part_break_mask & ~0x7u) == 0u); // 穷奇 3 部位

	// 同局面但 is_boss = false → 没有部位表，掩码恒 0（验证 make_boss_parts 的触发条件）。
	HuntSetup plain_setup = boss_setup;
	plain_setup.seed = boss_setup.seed;
	plain_setup.enemies[0].is_boss = false;
	const std::expected<HuntResult, core::Error> plain_result = run_hunt(plain_setup);
	ASSERT_OK(plain_result);
	ASSERT_EQ(plain_result->part_break_mask, 0u);
}

// 8) 友军小队同样参与贡献度（squad 4 有伤害记录，kills 总和覆盖两个敌人）。
TEST_CASE(tactics_hunt, allied_squad_contributes) {
	HuntSetup setup = make_hunt(4006u, 1, 2);
	setup.players[0] = make_human(0, 2000, 2000, AXE, 1, 100, 40, 20);
	setup.allies[0] = make_human(4, 5000, 5000, AXE, 300, 120, 80, 100);
	setup.allies[1] = make_human(4, 5000, 5000, AXE, 300, 120, 80, 100);
	setup.ally_count = 2;
	setup.enemies[0] = make_beast(core::data::Species::YongHe, 300, 300, AXE);
	setup.enemies[1] = make_beast(core::data::Species::YongHe, 300, 300, AXE);

	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->winner == Team::Player);
	ASSERT_EQ(result->contribution_count, 2); // squad 0 + squad 4
	const HuntContribution* ally = find_contribution(*result, 4);
	const HuntContribution* player = find_contribution(*result, 0);
	ASSERT_TRUE(ally != nullptr);
	ASSERT_TRUE(player != nullptr);
	ASSERT_TRUE(ally->damage > 0u);
	ASSERT_TRUE(ally->damage > player->damage);
	uint32_t total_kills = 0;
	for (uint8_t index = 0; index < result->contribution_count; ++index) {
		total_kills += result->contributions[index].kills;
	}
	ASSERT_EQ(total_kills, 2u);
	ASSERT_EQ(ally->score, ally->damage + ally->kills * 100u);
}

// 9) 撤离者：player_extracted = true、player_survived = true、hp 不变、不算死亡。
TEST_CASE(tactics_hunt, extracted_units_are_not_counted_as_dead) {
	HuntSetup setup = make_hunt(4007u, 1, 1);
	// hp 100 / 1000 = 100‰ < 200‰ 且玩家部署格在棋盘边缘 → AI 首回合直接 Flee。
	setup.players[0] = make_human(0, 100, 1000, AXE, 20, 20, 60, 20);
	setup.enemies[0] = make_beast(core::data::Species::YongHe, 5000, 5000, AXE);
	set_beast_attrs(setup.enemies[0], 62, 60, 1, 48);

	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->finished);
	ASSERT_TRUE(result->player_extracted[0]);
	ASSERT_TRUE(result->player_survived[0]); // 撤离 = 生还，不是阵亡
	ASSERT_EQ(result->player_hp[0], 100u);   // 撤离不结算伤害
	ASSERT_FALSE(result->enemy_killed[0]);
	ASSERT_TRUE(result->winner == Team::Enemy); // 玩家方已全部离场
}

// 10) 副本：首层团灭 → 停止推进（floor_count 记录实际层数、cleared = false）。
TEST_CASE(tactics_hunt, dungeon_stops_when_party_wiped) {
	DungeonRunSetup setup = make_dungeon(5001u, 2, 300);
	for (uint8_t floor = 0; floor < 2; ++floor) {
		setup.floors[floor].max_turns = 200;
		setup.floors[floor].players[0] = weak_human(0, 10, 10);
		setup.floors[floor].players[1] = weak_human(1, 10, 10);
		setup.floors[floor].enemies[0] = tank_beast(core::data::Species::YongHe);
	}

	const std::expected<DungeonRunResult, core::Error> result = run_dungeon(setup);
	ASSERT_OK(result);
	ASSERT_EQ(result->floor_count, 1);
	ASSERT_FALSE(result->cleared);
	ASSERT_TRUE(result->floors[0].finished);
	ASSERT_TRUE(result->floors[0].winner == Team::Enemy);
	ASSERT_TRUE(!result->floors[1].finished);
	ASSERT_EQ(result->floors[1].turns, 0u);
}

// 11) 副本层间回复：hp += hp_max*300/1000（封顶 hp_max），倒地者保持 0 且不复活。
TEST_CASE(tactics_hunt, dungeon_heals_between_floors) {
	// (a) 回复口径：一层受伤 → 二层开局按千分比回复（二层是 1 hp 的秒杀怪，不再掉血）。
	DungeonRunSetup heal_setup = make_dungeon(5002u, 2, 300);
	for (uint8_t floor = 0; floor < 2; ++floor) {
		heal_setup.floors[floor].max_turns = 400;
		// 体 1000（护甲 500）：高速异兽的普攻 / 群攻都只能打 1 点，缠斗足够久必有掉血。
		heal_setup.floors[floor].players[0] = make_human(0, 100, 100, AXE, 300, 1000, 50, 100);
		heal_setup.floors[floor].players[1] = make_human(1, 100, 100, AXE, 300, 1000, 50, 100);
	}
	// 一层：高血高速弱攻异兽（每击 1 点，长时间缠斗确保玩家掉血）。
	heal_setup.floors[0].enemies[0] = make_beast(core::data::Species::YongHe, 800, 800, AXE);
	set_beast_attrs(heal_setup.floors[0].enemies[0], 1, 60, 200, 10);
	// 二层：秒杀怪，速度 1 → 玩家先手清场，二层不再掉血。
	heal_setup.floors[1].enemies[0] = make_beast(core::data::Species::YongHe, 1, 1, AXE);
	set_beast_attrs(heal_setup.floors[1].enemies[0], 1, 60, 1, 10);

	const std::expected<DungeonRunResult, core::Error> heal_result = run_dungeon(heal_setup);
	ASSERT_OK(heal_result);
	ASSERT_EQ(heal_result->floor_count, 2);
	ASSERT_TRUE(heal_result->cleared);
	ASSERT_TRUE(heal_result->floors[0].winner == Team::Player);
	ASSERT_TRUE(heal_result->floors[1].winner == Team::Player);
	ASSERT_TRUE(heal_result->floors[0].player_hp[0] < 100u); // 一层确实受过伤
	for (std::size_t index = 0; index < 2; ++index) {
		const uint32_t expected = static_cast<uint32_t>(heal_result->floors[0].player_hp[index]) + 30u;
		const uint32_t capped = expected > 100u ? 100u : expected;
		ASSERT_EQ(heal_result->floors[1].player_hp[index], static_cast<uint16_t>(capped));
		ASSERT_TRUE(heal_result->floors[1].player_hp[index] <= 100u);
	}

	// (b) 倒地不复活：一层阵亡的玩家在二层结果里保持 hp 0 / survived false。
	bool found_case = false;
	DungeonRunResult dead_result{};
	for (uint64_t seed = 1; seed <= 32 && !found_case; ++seed) {
		DungeonRunSetup dead_setup = make_dungeon(seed, 2, 300);
		for (uint8_t floor = 0; floor < 2; ++floor) {
			dead_setup.floors[floor].max_turns = 300;
			// 甲：血少皮薄（会被秒），乙：重甲铁壁（击杀主力）。
			dead_setup.floors[floor].players[0] =
				make_human(0, 100, 300, AXE, 10, 10, 50, 10);
			dead_setup.floors[floor].players[1] =
				make_human(1, 1000, 1000, AXE, 500, 4000, 40, 100);
			// 二层：秒杀怪，速度 1。
			if (floor == 1) {
				dead_setup.floors[floor].enemies[0] =
					make_beast(core::data::Species::YongHe, 1, 1, AXE);
				set_beast_attrs(dead_setup.floors[floor].enemies[0], 1, 60, 1, 10);
			}
		}
		// 一层：两只高攻凶兽（高智 AI 优先残血 / 脆皮目标）。
		for (uint8_t index = 0; index < 2; ++index) {
			HuntFighter enemy = make_beast(core::data::Species::Zheng, 300, 300, AXE);
			enemy.squad = 0;
			set_beast_attrs(enemy, 3000, 52, 80, 50);
			dead_setup.floors[0].enemies[index] = enemy;
		}
		dead_setup.floors[0].enemy_count = 2;
		const std::expected<DungeonRunResult, core::Error> candidate = run_dungeon(dead_setup);
		if (!candidate.has_value()) {
			continue;
		}
		if (!candidate->floors[0].player_survived[0] && candidate->floors[0].player_survived[1]
			&& candidate->floors[0].winner == Team::Player && candidate->floors[1].winner == Team::Player) {
			found_case = true;
			dead_result = *candidate;
		}
	}
	ASSERT_TRUE(found_case);
	ASSERT_EQ(dead_result.floors[1].player_hp[0], 0u);
	ASSERT_FALSE(dead_result.floors[1].player_survived[0]);
	ASSERT_TRUE(dead_result.floors[1].player_hp[1] > 0u);
	ASSERT_TRUE(dead_result.cleared);
}

// 12) 副本：全部层获胜 → cleared = true，逐层结果与总伤害 / 总击杀正确。
TEST_CASE(tactics_hunt, dungeon_cleared_when_all_floors_won) {
	DungeonRunSetup setup = make_dungeon(5003u, 2, 300);
	for (uint8_t floor = 0; floor < 2; ++floor) {
		setup.floors[floor].max_turns = 200;
		setup.floors[floor].players[0] = strong_human(0);
		setup.floors[floor].players[1] = strong_human(1);
		setup.floors[floor].enemies[0] = make_beast(core::data::Species::YongHe, 5, 5, AXE);
	}

	const std::expected<DungeonRunResult, core::Error> result = run_dungeon(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->cleared);
	ASSERT_EQ(result->floor_count, 2);
	ASSERT_TRUE(result->floors[0].winner == Team::Player);
	ASSERT_TRUE(result->floors[1].winner == Team::Player);
	ASSERT_TRUE(result->floors[0].finished && result->floors[1].finished);
	ASSERT_EQ(result->total_kills, 2u);
	ASSERT_EQ(result->total_damage, 10u); // 两层各 5 点
	ASSERT_TRUE(result->floors[1].battle_hash != 0u);
}

// 13) 非法 setup 返回错误（数量 / 容量 / 武器 / hp_max / 枚举 / 副本层数）。
TEST_CASE(tactics_hunt, invalid_setup_returns_error) {
	HuntSetup valid = make_hunt(6001u, 1, 1);
	valid.players[0] = weak_human(0, 10, 10);
	valid.enemies[0] = weak_beast(core::data::Species::Zheng, 10, 10);
	ASSERT_TRUE(run_hunt(valid).has_value());

	HuntSetup no_players = valid;
	no_players.player_count = 0;
	ASSERT_TRUE(hunt_fails_with(no_players, core::Error::InvalidArgument));

	HuntSetup no_enemies = valid;
	no_enemies.enemy_count = 0;
	ASSERT_TRUE(hunt_fails_with(no_enemies, core::Error::InvalidArgument));

	HuntSetup too_many_players = valid;
	too_many_players.player_count = 13;
	ASSERT_TRUE(hunt_fails_with(too_many_players, core::Error::CapacityExceeded));

	HuntSetup too_many_enemies = valid;
	too_many_enemies.enemy_count = 9;
	ASSERT_TRUE(hunt_fails_with(too_many_enemies, core::Error::CapacityExceeded));

	HuntSetup too_many_allies = valid;
	too_many_allies.ally_count = 9;
	ASSERT_TRUE(hunt_fails_with(too_many_allies, core::Error::CapacityExceeded));

	HuntSetup bad_weapon = valid;
	bad_weapon.players[0].weapon = core::data::Weapon::Count;
	ASSERT_TRUE(hunt_fails_with(bad_weapon, core::Error::InvalidArgument));

	HuntSetup bad_hp = valid;
	bad_hp.players[0].hp_max = 0;
	ASSERT_TRUE(hunt_fails_with(bad_hp, core::Error::InvalidArgument));

	HuntSetup bad_kind = valid;
	bad_kind.kind = static_cast<BattleKind>(9);
	ASSERT_TRUE(hunt_fails_with(bad_kind, core::Error::InvalidArgument));

	HuntSetup bad_size = valid;
	bad_size.size = static_cast<FieldSize>(9);
	ASSERT_TRUE(hunt_fails_with(bad_size, core::Error::InvalidArgument));

	DungeonRunSetup zero_floors = make_dungeon(6002u, 2, 300);
	zero_floors.floor_count = 0;
	ASSERT_TRUE(!run_dungeon(zero_floors).has_value());
	ASSERT_TRUE(run_dungeon(zero_floors).error() == core::Error::InvalidArgument);

	DungeonRunSetup too_many_floors = make_dungeon(6002u, 3, 300);
	too_many_floors.floor_count = 4;
	ASSERT_TRUE(!run_dungeon(too_many_floors).has_value());
	ASSERT_TRUE(run_dungeon(too_many_floors).error() == core::Error::CapacityExceeded);

	DungeonRunSetup mismatched_party = make_dungeon(6003u, 2, 300);
	mismatched_party.floors[1].player_count = 1;
	ASSERT_TRUE(!run_dungeon(mismatched_party).has_value());
	ASSERT_TRUE(run_dungeon(mismatched_party).error() == core::Error::InvalidArgument);
}

// 14) 12v8 满编围猎耗时预算：spec 50 ms（release），调试构型放宽到 500 ms。
TEST_CASE(tactics_hunt, hunt_time_budget) {
	HuntSetup setup = make_hunt(7001u, 12, 8);
	setup.size = FieldSize::Large;
	for (uint8_t index = 0; index < 12; ++index) {
		setup.players[index] = make_human(
			static_cast<uint8_t>(index % 4),
			2000,
			2000,
			AXE,
			150,
			100,
			80,
			100
		);
	}
	const std::array<core::data::Species, 8> species = {
		core::data::Species::Zheng,
		core::data::Species::GuDiao,
		core::data::Species::Bo,
		core::data::Species::LiLi,
		core::data::Species::BiFang,
		core::data::Species::ShengYu,
		core::data::Species::YongHe,
		core::data::Species::ZhuHuai,
	};
	for (uint8_t index = 0; index < 8; ++index) {
		setup.enemies[index] = make_beast(species[index], 500, 500, AXE);
	}

	const auto started = std::chrono::steady_clock::now();
	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - started
	);
	ASSERT_OK(result);
	ASSERT_TRUE(result->finished);
	std::println("[tactics_hunt] 12v8 turns={} elapsed={} ms", result->turns, elapsed.count());
	// 松门：debug（/Od）约为 release 的 5~10 倍，spec 的 50 ms 门在 release 下另行汇报。
	ASSERT_TRUE(elapsed.count() <= 500);
}

// 15) 击杀物种回写：死亡的异兽按输入顺序进入 killed_species（撤离者不计）。
TEST_CASE(tactics_hunt, killed_species_reported) {
	HuntSetup setup = make_hunt(8001u, 2, 2);
	setup.players[0] = strong_human(0);
	setup.players[1] = strong_human(1);
	setup.enemies[0] = make_beast(core::data::Species::Zheng, 20, 100, AXE);
	setup.enemies[1] = make_beast(core::data::Species::GuDiao, 20, 100, AXE);

	const std::expected<HuntResult, core::Error> result = run_hunt(setup);
	ASSERT_OK(result);
	ASSERT_TRUE(result->finished);
	ASSERT_TRUE(result->winner == Team::Player);
	ASSERT_TRUE(result->enemy_killed[0] && result->enemy_killed[1]);
	ASSERT_EQ(result->killed_species_count, 2);
	ASSERT_TRUE(result->killed_species[0] == core::data::Species::Zheng);
	ASSERT_TRUE(result->killed_species[1] == core::data::Species::GuDiao);
}
