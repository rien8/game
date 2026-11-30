#include "test_framework.h"

// P2.2 结算核心 + P2.3 武器定位 / 元素连锁单测：
// 命中公式表驱动、朝向倍率、防御减伤、架势击破眩晕、元素地形连锁、
// 四定位推导全组合、技能栏随武器切换、换装 1 AP、ZOC 借机（在 board 测试）。

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/hex.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_combat.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_sim.h"
#include "tactics/battle_types.h"

namespace {

using core::HexPos;
using core::tactics::BattleSetup;
using core::tactics::BattleSim;
using core::tactics::BattleTile;
using core::tactics::BattleUnit;
using core::tactics::BattleUnitId;
using core::tactics::CombatModifiers;
using core::tactics::CombatResult;
using core::tactics::GroundElement;
using core::tactics::HexBoard;
using core::tactics::Team;

constexpr std::size_t ATTR_STR = static_cast<std::size_t>(core::data::Attr::Str);
constexpr std::size_t ATTR_CON = static_cast<std::size_t>(core::data::Attr::Con);
constexpr std::size_t ATTR_AGI = static_cast<std::size_t>(core::data::Attr::Agi);

[[nodiscard]] BattleUnit make_fighter(
	HexPos pos,
	Team team,
	uint8_t facing,
	uint32_t raw_id = 1
) {
	BattleUnit unit{
		.id = BattleUnitId::from(raw_id),
		.team = team,
		.pos = pos,
		.hp = 200,
		.hp_max = 200,
		.speed = 20,
		.main_hand = core::data::Weapon::BoneSplittingAxe,
		.off_hand = core::data::Weapon::SinewHornRecurve,
		.facing = facing,
	};
	unit.attrs[ATTR_STR] = 40;
	unit.attrs[ATTR_CON] = 20;
	unit.attrs[ATTR_AGI] = 50;
	return unit;
}

struct AttackSample {
	CombatResult result{};
	BattleUnit target{};
};

[[nodiscard]] AttackSample sample_attack(
	const HexBoard& board,
	const BattleUnit& attacker_base,
	const BattleUnit& target_base,
	const core::data::SkillDef& skill,
	const CombatModifiers& mods,
	uint32_t seed
) {
	BattleUnit attacker = attacker_base;
	BattleUnit target = target_base;
	core::Rng rng{seed};
	AttackSample sample{};
	sample.result = core::tactics::resolve_attack(board, attacker, target, skill, mods, rng);
	sample.target = target;
	return sample;
}

// 在一个确定种子区间内找出命中样本（命中率 <= 980‰，必然存在命中种子）。
[[nodiscard]] AttackSample find_hit(
	const HexBoard& board,
	const BattleUnit& attacker,
	const BattleUnit& target,
	const core::data::SkillDef& skill,
	const CombatModifiers& mods
) {
	AttackSample fallback{};
	for (uint32_t seed = 0; seed < 4096; ++seed) {
		AttackSample sample = sample_attack(board, attacker, target, skill, mods, seed);
		if (sample.result.hit) {
			return sample;
		}
		if (seed == 0) {
			fallback = sample;
		}
	}
	return fallback;
}

[[nodiscard]] core::data::Weapon weapon_of_category(core::data::WeaponCategory category) {
	for (std::size_t index = 0; index < core::data::WEAPON_COUNT; ++index) {
		if (core::data::WEAPON_DEFS[index].category == category) {
			return core::data::WEAPON_DEFS[index].id;
		}
	}
	return core::data::Weapon::BoneSplittingAxe;
}

} // namespace

TEST_CASE(tactics_combat, hit_chance_table_driven) {
	HexBoard board;
	board.reset(5, 5);
	const HexPos attacker_pos = core::hex_from_offset(0, 0);
	const HexPos target_pos = core::hex_from_offset(1, 0);
	BattleUnit attacker = make_fighter(attacker_pos, Team::Player, 0);
	BattleUnit target = make_fighter(target_pos, Team::Player, 0);
	// 敏差为 0，隔离高度差；目标面朝攻击者 → 正面，无夹击/背击加成。
	attacker.attrs[ATTR_AGI] = 50;
	target.attrs[ATTR_AGI] = 50;
	target.facing = static_cast<uint8_t>(core::hex_direction_towards(target_pos, attacker_pos));
	ASSERT_EQ(target.facing, uint8_t{3});

	struct HitRow {
		uint8_t attacker_height;
		uint8_t target_height;
		int32_t expected_bonus;
		int32_t expected_hit;
	};
	const std::array<HitRow, 6> rows{{
		{.attacker_height = 0, .target_height = 0, .expected_bonus = 0, .expected_hit = 850},
		{.attacker_height = 1, .target_height = 0, .expected_bonus = 60, .expected_hit = 910},
		{.attacker_height = 2, .target_height = 0, .expected_bonus = 120, .expected_hit = 970},
		{.attacker_height = 3, .target_height = 0, .expected_bonus = 180, .expected_hit = 980},
		{.attacker_height = 0, .target_height = 3, .expected_bonus = -180, .expected_hit = 670},
		{.attacker_height = 3, .target_height = 3, .expected_bonus = 0, .expected_hit = 850},
	}};

	const core::data::SkillDef& strike = core::data::skill_def(core::data::Skill::BasicStrike);
	for (const HitRow& row : rows) {
		BattleTile* attacker_tile = board.tile_mut(attacker_pos);
		BattleTile* target_tile = board.tile_mut(target_pos);
		ASSERT_TRUE(attacker_tile != nullptr);
		ASSERT_TRUE(target_tile != nullptr);
		attacker_tile->height = row.attacker_height;
		target_tile->height = row.target_height;
		const CombatModifiers mods = core::tactics::compute_modifiers(board, attacker, target);
		ASSERT_EQ(mods.height_bonus_per_mille, row.expected_bonus);
		ASSERT_EQ(mods.flank_bonus_per_mille, 0);
		ASSERT_EQ(mods.rear_bonus_per_mille, 0);
		ASSERT_EQ(mods.defend_reduction_per_mille, 0);
		ASSERT_EQ(
			core::tactics::hit_chance_per_mille(board, attacker, target, strike, mods),
			row.expected_hit
		);
	}
}

TEST_CASE(tactics_combat, facing_rear_beats_flank_beats_front) {
	HexBoard board;
	board.reset(5, 5);
	const HexPos target_pos = core::hex_from_offset(2, 2);
	BattleUnit target = make_fighter(target_pos, Team::Player, 0); // 面朝 E
	target.attrs[ATTR_AGI] = 100;                                  // 与攻击者敏差 -100 → 暴击率 0
	BattleUnit base_attacker = make_fighter(target_pos, Team::Player, 0);
	base_attacker.attrs[ATTR_AGI] = 0;

	const std::array<HexPos, 3> attacker_positions{{
		core::hex_add(target_pos, core::HEX_DIRECTIONS[0]), // 正面
		core::hex_add(target_pos, core::HEX_DIRECTIONS[1]), // 夹击
		core::hex_add(target_pos, core::HEX_DIRECTIONS[3]), // 背击
	}};

	const core::data::SkillDef& strike = core::data::skill_def(core::data::Skill::BasicStrike);
	std::array<int32_t, 3> hits{};
	std::array<uint16_t, 3> damages{};
	for (std::size_t index = 0; index < attacker_positions.size(); ++index) {
		BattleUnit attacker = base_attacker;
		attacker.pos = attacker_positions[index];
		ASSERT_TRUE(board.in_bounds(attacker.pos));
		const CombatModifiers mods = core::tactics::compute_modifiers(board, attacker, target);
		if (index == 0) {
			ASSERT_EQ(mods.flank_bonus_per_mille, 0);
			ASSERT_EQ(mods.rear_bonus_per_mille, 0);
		} else if (index == 1) {
			ASSERT_EQ(mods.flank_bonus_per_mille, core::tactics::HIT_FLANK_BONUS_PER_MILLE);
			ASSERT_EQ(mods.rear_bonus_per_mille, 0);
		} else {
			ASSERT_EQ(mods.rear_bonus_per_mille, core::tactics::HIT_REAR_BONUS_PER_MILLE);
			ASSERT_EQ(mods.flank_bonus_per_mille, 0);
		}
		const AttackSample sample = find_hit(board, attacker, target, strike, mods);
		ASSERT_TRUE(sample.result.hit);
		ASSERT_EQ(sample.result.flank, index == 1);
		ASSERT_EQ(sample.result.rear, index == 2);
		hits[index] = sample.result.hit_per_mille;
		damages[index] = sample.result.damage;
	}

	// 命中：850 - 100 + 0 / +100 / +200。
	ASSERT_EQ(hits[0], 750);
	ASSERT_EQ(hits[1], 850);
	ASSERT_EQ(hits[2], 950);
	// 伤害：正面 1000‰ < 夹击 1100‰ < 背击 1200‰。
	ASSERT_TRUE(damages[1] > damages[0]);
	ASSERT_TRUE(damages[2] > damages[1]);
}

TEST_CASE(tactics_combat, defend_reduction_scales_damage) {
	HexBoard board;
	board.reset(5, 5);
	const HexPos attacker_pos = core::hex_from_offset(0, 0);
	const HexPos target_pos = core::hex_from_offset(1, 0);
	BattleUnit attacker = make_fighter(attacker_pos, Team::Player, 0);
	attacker.attrs[ATTR_AGI] = 0;
	BattleUnit target = make_fighter(target_pos, Team::Player, 0);
	target.attrs[ATTR_AGI] = 100; // 暴击率 0，隔离变量
	target.facing = static_cast<uint8_t>(core::hex_direction_towards(target_pos, attacker_pos));

	const core::data::SkillDef& strike = core::data::skill_def(core::data::Skill::BasicStrike);
	const CombatModifiers normal_mods = core::tactics::compute_modifiers(board, attacker, target);
	CombatModifiers defended_mods = normal_mods;
	defended_mods.defend_reduction_per_mille = core::tactics::DEFEND_REDUCTION_PER_MILLE;

	const AttackSample normal = find_hit(board, attacker, target, strike, normal_mods);
	const AttackSample defended = find_hit(board, attacker, target, strike, defended_mods);
	ASSERT_TRUE(defended.result.hit);
	ASSERT_EQ(
		defended.result.damage,
		static_cast<uint16_t>(core::apply_per_mille_32(normal.result.damage, 600))
	);
	ASSERT_TRUE(defended.result.damage < normal.result.damage);
}

TEST_CASE(tactics_combat, stance_break_resets_and_zeroes_ap) {
	HexBoard board;
	board.reset(5, 5);
	const HexPos attacker_pos = core::hex_from_offset(0, 0);
	const HexPos target_pos = core::hex_from_offset(1, 0);
	BattleUnit attacker = make_fighter(attacker_pos, Team::Player, 0);
	BattleUnit target = make_fighter(target_pos, Team::Player, 0);
	target.stance = 10;
	target.stance_max = 100;
	target.ap = 4;
	target.facing = static_cast<uint8_t>(core::hex_direction_towards(target_pos, attacker_pos));

	const core::data::SkillDef& shield_bash =
		core::data::skill_def(core::data::Skill::ShieldBash); // stance_damage = 80
	const CombatModifiers mods = core::tactics::compute_modifiers(board, attacker, target);
	const AttackSample sample = find_hit(board, attacker, target, shield_bash, mods);
	ASSERT_TRUE(sample.result.hit);
	ASSERT_TRUE(sample.result.stance_broken);
	ASSERT_EQ(sample.result.stance_damage, uint16_t{80});
	ASSERT_EQ(sample.target.stance, uint16_t{50}); // stance_max / 2
	ASSERT_EQ(sample.target.ap, uint8_t{0});
}

TEST_CASE(tactics_combat, element_chain_soaked_thunder) {
	ASSERT_EQ(
		core::tactics::element_chain_mul_per_mille(
			GroundElement::Soaked,
			core::data::Element::Thunder
		),
		1500
	);
	HexBoard board;
	board.reset(5, 5);
	const HexPos center = core::hex_from_offset(2, 2);
	BattleTile* tile = board.tile_mut(center);
	ASSERT_TRUE(tile != nullptr);
	tile->element = GroundElement::Soaked;

	const core::tactics::GroundChain chain =
		core::tactics::apply_ground_element(board, center, 0, core::data::Element::Thunder);
	ASSERT_TRUE(chain.chain_triggered);
	ASSERT_EQ(chain.damage_mul_per_mille, 1500);
	ASSERT_EQ(chain.element, core::data::Element::Thunder);
	// 感电后积水消散。
	ASSERT_EQ(board.tile_at(center)->element, GroundElement::None);

	// 无积水地形时落雷不触发连锁。
	const core::tactics::GroundChain plain_chain =
		core::tactics::apply_ground_element(board, center, 0, core::data::Element::Thunder);
	ASSERT_FALSE(plain_chain.chain_triggered);
	ASSERT_EQ(plain_chain.damage_mul_per_mille, core::PER_MILLE_ONE);
}

TEST_CASE(tactics_combat, element_chain_burning_wood_and_poisoned_fire) {
	ASSERT_EQ(
		core::tactics::element_chain_mul_per_mille(
			GroundElement::Burning,
			core::data::Element::Wood
		),
		1200
	);
	ASSERT_EQ(
		core::tactics::element_chain_mul_per_mille(
			GroundElement::Poisoned,
			core::data::Element::Fire
		),
		1300
	);

	HexBoard board;
	board.reset(5, 5);
	const HexPos center = core::hex_from_offset(1, 1);
	BattleTile* tile = board.tile_mut(center);
	ASSERT_TRUE(tile != nullptr);
	tile->element = GroundElement::Burning;
	const core::tactics::GroundChain wood_chain =
		core::tactics::apply_ground_element(board, center, 0, core::data::Element::Wood);
	ASSERT_TRUE(wood_chain.chain_triggered);
	ASSERT_EQ(wood_chain.damage_mul_per_mille, 1200);
	ASSERT_EQ(board.tile_at(center)->element, GroundElement::Burning); // 焚原蔓延

	tile->element = GroundElement::Poisoned;
	const core::tactics::GroundChain poison_chain =
		core::tactics::apply_ground_element(board, center, 0, core::data::Element::Fire);
	ASSERT_TRUE(poison_chain.chain_triggered);
	ASSERT_EQ(poison_chain.damage_mul_per_mille, 1300);
	ASSERT_EQ(board.tile_at(center)->element, GroundElement::Burning); // 毒爆转燃烧
}

TEST_CASE(tactics_combat, apply_ground_element_covers_radius_and_overwrites) {
	HexBoard board;
	board.reset(5, 5);
	const HexPos center = core::hex_from_offset(2, 2);
	const HexPos neighbor = core::hex_neighbor(center, 0);

	// 半径 2 的唤雨：中心与 2 格内全部积水。
	const core::tactics::GroundChain rain =
		core::tactics::apply_ground_element(board, center, 2, core::data::Element::Water);
	ASSERT_FALSE(rain.chain_triggered);
	ASSERT_EQ(board.tile_at(center)->element, GroundElement::Soaked);
	ASSERT_EQ(board.tile_at(neighbor)->element, GroundElement::Soaked);

	// 邻格积水 + 半径 1 落雷 → 连锁，且只转化半径 1 内。
	BattleTile* distant = board.tile_mut(core::hex_neighbor(core::hex_neighbor(center, 0), 0));
	ASSERT_TRUE(distant != nullptr);
	distant->element = GroundElement::Soaked;
	const HexPos far_pos = core::hex_neighbor(core::hex_neighbor(center, 0), 0);
	const core::tactics::GroundChain thunder =
		core::tactics::apply_ground_element(board, center, 1, core::data::Element::Thunder);
	ASSERT_TRUE(thunder.chain_triggered);
	ASSERT_EQ(thunder.damage_mul_per_mille, 1500);
	ASSERT_EQ(board.tile_at(center)->element, GroundElement::None);
	ASSERT_EQ(board.tile_at(neighbor)->element, GroundElement::None);
	ASSERT_EQ(board.tile_at(far_pos)->element, GroundElement::Soaked);

	// 清水灭火：Fire 后再 Water → 地块转为积水（无连锁加成）。
	BattleTile* fire_tile = board.tile_mut(core::hex_neighbor(center, 1));
	ASSERT_TRUE(fire_tile != nullptr);
	fire_tile->element = GroundElement::Burning;
	const core::tactics::GroundChain extinguish =
		core::tactics::apply_ground_element(board, core::hex_neighbor(center, 1), 0, core::data::Element::Water);
	ASSERT_FALSE(extinguish.chain_triggered);
	ASSERT_EQ(board.tile_at(core::hex_neighbor(center, 1))->element, GroundElement::Soaked);
}

TEST_CASE(tactics_combat, role_derivation_all_category_pairs) {
	using core::data::CombatRole;
	using core::data::WeaponCategory;
	for (std::size_t main_index = 0;
		 main_index < static_cast<std::size_t>(WeaponCategory::Count);
		 ++main_index) {
		for (std::size_t off_index = 0;
			 off_index < static_cast<std::size_t>(WeaponCategory::Count);
			 ++off_index) {
			const auto main_category = static_cast<WeaponCategory>(main_index);
			const auto off_category = static_cast<WeaponCategory>(off_index);
			BattleUnit unit{};
			unit.main_hand = weapon_of_category(main_category);
			unit.off_hand = weapon_of_category(off_category);

			CombatRole expected = CombatRole::Melee;
			if (off_category == WeaponCategory::Shield) {
				expected = CombatRole::Tank;
			} else if (core::data::is_melee_category(main_category)) {
				expected = CombatRole::Melee;
			} else if (core::data::is_ranged_category(main_category)) {
				expected = CombatRole::Ranged;
			} else if (core::data::is_caster_category(main_category)) {
				expected = CombatRole::Mage;
			}
			ASSERT_EQ(
				static_cast<uint8_t>(core::tactics::role_of(unit)),
				static_cast<uint8_t>(expected)
			);
			ASSERT_EQ(core::tactics::role_has_zoc(expected), expected == CombatRole::Tank);
			ASSERT_EQ(
				core::tactics::role_taunt_bonus(expected) > 0,
				expected == CombatRole::Tank
			);
		}
	}
	// Ranged 高地射程 +1；其余定位 / 低地无加成。
	ASSERT_EQ(core::tactics::role_range_bonus(CombatRole::Ranged, 0), 0);
	ASSERT_EQ(core::tactics::role_range_bonus(CombatRole::Ranged, 1), 0);
	ASSERT_EQ(core::tactics::role_range_bonus(CombatRole::Ranged, 2), 1);
	ASSERT_EQ(core::tactics::role_range_bonus(CombatRole::Ranged, 3), 1);
	ASSERT_EQ(core::tactics::role_range_bonus(CombatRole::Melee, 3), 0);
	ASSERT_FALSE(core::tactics::role_has_zoc(CombatRole::Melee));
}

TEST_CASE(tactics_combat, skill_bar_follows_weapons) {
	// 双手重兵：双手占满，只有主手 3 个战技。
	BattleUnit two_handed{};
	two_handed.main_hand = core::data::Weapon::RamHornGreatHammer;
	two_handed.off_hand = core::data::Weapon::SinewHornRecurve;
	const core::tactics::BattleSkillBar melee_bar = core::tactics::skill_bar(two_handed);
	ASSERT_EQ(melee_bar.count, uint8_t{3});
	ASSERT_TRUE(
		core::tactics::skill_available(two_handed, core::data::Skill::RamQuake)
	);
	ASSERT_FALSE(
		core::tactics::skill_available(two_handed, core::data::Skill::ArrowRain)
	);

	// 单手短兵 + 盾：主手 3 + 副手 3 = 6，Tank 同时在技能栏里拥有盾系与短兵战技。
	BattleUnit tank{};
	tank.main_hand = core::data::Weapon::BoneSplittingAxe;
	tank.off_hand = core::data::Weapon::RhinoHideBulwark;
	const core::tactics::BattleSkillBar tank_bar = core::tactics::skill_bar(tank);
	ASSERT_EQ(tank_bar.count, uint8_t{6});
	ASSERT_TRUE(core::tactics::skill_available(tank, core::data::Skill::Taunt));
	ASSERT_TRUE(core::tactics::skill_available(tank, core::data::Skill::BoneSplit));
}

TEST_CASE(tactics_combat, swap_weapon_costs_ap_and_changes_loadout) {
	BattleSetup setup{};
	setup.width = 9;
	setup.height = 9;
	setup.seed = 77;
	BattleUnit hero = make_fighter(core::hex_from_offset(0, 0), Team::Player, 0, 1);
	hero.main_hand = core::data::Weapon::RamHornGreatHammer; // 双手重兵 2-2
	hero.off_hand = core::data::Weapon::SinewHornRecurve;    // 弓 4-8
	hero.speed = 20;
	BattleUnit enemy = make_fighter(core::hex_from_offset(8, 8), Team::Enemy, 0, 2);
	enemy.speed = 10;
	setup.units = {hero, enemy};
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);

	const BattleUnitId hero_id = BattleUnitId::from(1);
	const BattleUnit* before = sim->unit(hero_id);
	ASSERT_TRUE(before != nullptr);
	ASSERT_EQ(
		static_cast<uint8_t>(core::tactics::role_of(*before)),
		static_cast<uint8_t>(core::data::CombatRole::Melee)
	);
	ASSERT_FALSE(core::tactics::skill_available(*before, core::data::Skill::ArrowRain));
	const std::vector<HexPos> before_range = sim->attack_range(hero_id);
	ASSERT_FALSE(before_range.empty());
	for (const HexPos pos : before_range) {
		ASSERT_EQ(core::hex_distance(before->pos, pos), 2);
	}

	ASSERT_OK(sim->swap_weapon(hero_id));
	const BattleUnit* after = sim->unit(hero_id);
	ASSERT_TRUE(after != nullptr);
	ASSERT_EQ(after->ap, uint8_t{3});
	ASSERT_EQ(after->main_hand, core::data::Weapon::SinewHornRecurve);
	ASSERT_EQ(after->off_hand, core::data::Weapon::RamHornGreatHammer);
	ASSERT_EQ(
		static_cast<uint8_t>(core::tactics::role_of(*after)),
		static_cast<uint8_t>(core::data::CombatRole::Ranged)
	);
	ASSERT_TRUE(core::tactics::skill_available(*after, core::data::Skill::ArrowRain));
	ASSERT_FALSE(core::tactics::skill_available(*after, core::data::Skill::RamQuake));

	const std::vector<HexPos> after_range = sim->attack_range(hero_id);
	ASSERT_FALSE(after_range.empty());
	for (const HexPos pos : after_range) {
		const int32_t distance = core::hex_distance(after->pos, pos);
		ASSERT_TRUE(distance >= 4 && distance <= 8);
	}
	ASSERT_TRUE(after_range.size() > before_range.size());
}

TEST_CASE(tactics_combat, sim_defend_reduces_incoming_damage) {
	bool compared = false;
	for (uint64_t seed = 0; seed < 64 && !compared; ++seed) {
		BattleSetup setup{};
		setup.width = 7;
		setup.height = 7;
		setup.seed = seed;
		BattleUnit hero = make_fighter(core::hex_from_offset(1, 1), Team::Player, 0, 1);
		hero.main_hand = core::data::Weapon::BoneSplittingAxe;
		hero.off_hand = core::data::Weapon::SinewHornRecurve;
		BattleUnit enemy = make_fighter(core::hex_from_offset(2, 1), Team::Enemy, 0, 2);
		enemy.main_hand = core::data::Weapon::BoneSplittingAxe;
		enemy.off_hand = core::data::Weapon::SinewHornRecurve;
		setup.units = {hero, enemy};

		auto baseline = BattleSim::create(setup);
		auto defended = BattleSim::create(setup);
		ASSERT_OK(baseline);
		ASSERT_OK(defended);
		baseline->end_turn(); // 敌方回合
		auto baseline_attack = baseline->attack(BattleUnitId::from(2), BattleUnitId::from(1));
		ASSERT_OK(baseline_attack);

		ASSERT_OK(defended->defend(BattleUnitId::from(1))); // 玩家防御：1 AP、减伤 40%
		ASSERT_TRUE(defended->defending(BattleUnitId::from(1)));
		defended->end_turn(); // 敌方回合
		auto defended_attack = defended->attack(BattleUnitId::from(2), BattleUnitId::from(1));
		ASSERT_OK(defended_attack);

		if (!baseline_attack->hit || !defended_attack->hit) {
			continue;
		}
		ASSERT_EQ(baseline_attack->hit_per_mille, defended_attack->hit_per_mille);
		ASSERT_EQ(
			defended_attack->damage,
			static_cast<uint16_t>(core::apply_per_mille_32(baseline_attack->damage, 600))
		);
		compared = true;
	}
	ASSERT_TRUE(compared);
}

TEST_CASE(tactics_combat, sim_skill_chain_soaks_then_thunder) {
	BattleSetup setup{};
	setup.width = 7;
	setup.height = 7;
	setup.seed = 99;
	// 单位 1：唤雨法师（水杖，速度 30 → 先动）。
	BattleUnit rain_mage = make_fighter(core::hex_from_offset(1, 3), Team::Player, 0);
	rain_mage.id = BattleUnitId::from(1);
	rain_mage.main_hand = core::data::Weapon::QuadHornRainStaff;
	rain_mage.off_hand = core::data::Weapon::BoneSplittingAxe;
	rain_mage.speed = 30;
	rain_mage.hp_max = 120;
	rain_mage.hp = 120;
	// 单位 2：唤雷法师（雷杖，速度 20 → 第二动）。
	BattleUnit thunder_mage = make_fighter(core::hex_from_offset(2, 3), Team::Player, 0);
	thunder_mage.id = BattleUnitId::from(2);
	thunder_mage.main_hand = core::data::Weapon::DragonChantThunderStaff;
	thunder_mage.off_hand = core::data::Weapon::BoneSplittingAxe;
	thunder_mage.speed = 20;
	thunder_mage.hp_max = 120;
	thunder_mage.hp = 120;
	// 单位 3：敌方靶子（速度 5）。
	BattleUnit target = make_fighter(core::hex_from_offset(3, 3), Team::Enemy, 0);
	target.id = BattleUnitId::from(3);
	target.speed = 5;
	target.hp_max = 300;
	target.hp = 300;

	setup.units = {rain_mage, thunder_mage, target};
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);

	const HexPos target_pos = target.pos;
	const core::data::SkillDef& rain_call =
		core::data::skill_def(core::data::Skill::RainCall);
	const core::data::SkillDef& thunder_fell =
		core::data::skill_def(core::data::Skill::ThunderFell);

	// 第一动：唤雨 → 目标半径 2 内地块积水。
	ASSERT_EQ(sim->current().raw(), 1u);
	ASSERT_OK(sim->use_skill(BattleUnitId::from(1), core::data::Skill::RainCall, target_pos));
	ASSERT_EQ(sim->board().tile_at(target_pos)->element, GroundElement::Soaked);
	ASSERT_EQ(sim->board().tile_at(core::hex_from_offset(1, 3))->element, GroundElement::Soaked);
	ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{2}); // 唤雨 2 AP

	// 第二动：落雷落在积水上 → 感电连锁（地块转为无、目标额外溅射伤害）。
	sim->end_turn();
	ASSERT_EQ(sim->current().raw(), 2u);
	const uint16_t target_hp_before = sim->unit(BattleUnitId::from(3))->hp;
	auto thunder_result =
		sim->use_skill(BattleUnitId::from(2), core::data::Skill::ThunderFell, target_pos);
	ASSERT_OK(thunder_result);
	ASSERT_EQ(sim->board().tile_at(target_pos)->element, GroundElement::None);
	// 落雷半径 1 内的积水被连锁放电，半径 2 的积水保留。
	ASSERT_EQ(
		sim->board().tile_at(core::hex_from_offset(2, 3))->element,
		GroundElement::None
	);
	ASSERT_EQ(
		sim->board().tile_at(core::hex_from_offset(1, 3))->element,
		GroundElement::Soaked
	);
	const BattleUnit* after = sim->unit(BattleUnitId::from(3));
	ASSERT_TRUE(after != nullptr);
	ASSERT_TRUE(after->hp < target_hp_before);
	ASSERT_EQ(rain_call.aoe_radius, uint8_t{2});
	ASSERT_EQ(thunder_fell.aoe_radius, uint8_t{1});
}

TEST_CASE(tactics_combat, stance_break_stun_skips_next_turn) {
	BattleSetup setup{};
	setup.width = 7;
	setup.height = 7;
	setup.seed = 123;
	BattleUnit hero = make_fighter(core::hex_from_offset(2, 2), Team::Player, 0, 1);
	hero.main_hand = core::data::Weapon::BoneSplittingAxe;
	hero.off_hand = core::data::Weapon::XuanGuiRoundShield; // 盾 → Tank，技能栏含盾击
	hero.speed = 20;
	BattleUnit enemy = make_fighter(core::hex_from_offset(3, 2), Team::Enemy, 0, 2);
	enemy.speed = 20;
	enemy.stance = 10;
	enemy.stance_max = 100;
	enemy.hp_max = 300;
	enemy.hp = 300;
	setup.units = {hero, enemy};
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);
	ASSERT_EQ(sim->current().raw(), 1u);

	auto shield_bash =
		sim->use_skill(BattleUnitId::from(1), core::data::Skill::ShieldBash, enemy.pos);
	ASSERT_OK(shield_bash);
	ASSERT_TRUE(shield_bash->stance_broken);
	ASSERT_TRUE(sim->stunned(BattleUnitId::from(2)));
	ASSERT_EQ(sim->unit(BattleUnitId::from(2))->ap, uint8_t{0});

	// 敌方下一次行动被跳过：end_turn 后应直接回到玩家。
	sim->end_turn();
	ASSERT_EQ(sim->current().raw(), 1u);
	ASSERT_FALSE(sim->stunned(BattleUnitId::from(2)));
}

TEST_CASE(tactics_combat, attack_can_kill_and_finish_battle) {
	bool finished = false;
	for (uint64_t seed = 0; seed < 64 && !finished; ++seed) {
		BattleSetup setup{};
		setup.width = 7;
		setup.height = 7;
		setup.seed = seed;
		BattleUnit hero = make_fighter(core::hex_from_offset(2, 2), Team::Player, 0, 1);
		BattleUnit enemy = make_fighter(core::hex_from_offset(3, 2), Team::Enemy, 0, 2);
		enemy.hp_max = 1;
		enemy.hp = 1;
		setup.units = {hero, enemy};
		auto sim = BattleSim::create(setup);
		ASSERT_OK(sim);
		auto result = sim->attack(BattleUnitId::from(1), BattleUnitId::from(2));
		ASSERT_OK(result);
		if (!result->killed) {
			continue;
		}
		const BattleUnit* dead = sim->unit(BattleUnitId::from(2));
		ASSERT_TRUE(dead != nullptr);
		ASSERT_FALSE(dead->alive);
		const core::tactics::BattleOutcome outcome = sim->outcome();
		ASSERT_TRUE(outcome.finished);
		ASSERT_EQ(static_cast<uint8_t>(outcome.winner), static_cast<uint8_t>(Team::Player));
		finished = true;
	}
	ASSERT_TRUE(finished);
}

// P2.3 出口门「四定位各一套标准战术脚本跑通」：// Tank 盾卫（ZOC/嘲讽/防御）、Melee 长柄（隔位 2 格）、Ranged 高地（射程 +1）、
// Mage 元素连锁（唤雨 → 落雷感电）。
TEST_CASE(tactics_combat, four_role_standard_scripts) {
	// 1) Tank：副手盾 → Tank/ZOC/嘲讽权重；1 AP 防御后进入减伤姿态。
	{
		BattleSetup setup{};
		setup.width = 7;
		setup.height = 7;
		setup.seed = 5;
		BattleUnit tank = make_fighter(core::hex_from_offset(2, 3), Team::Player, 0, 1);
		tank.main_hand = core::data::Weapon::BoneSplittingAxe;
		tank.off_hand = core::data::Weapon::RhinoHideBulwark;
		BattleUnit enemy = make_fighter(core::hex_from_offset(5, 3), Team::Enemy, 0, 2);
		setup.units = {tank, enemy};
		auto sim = BattleSim::create(setup);
		ASSERT_OK(sim);
		const BattleUnit* tank_unit = sim->unit(BattleUnitId::from(1));
		ASSERT_TRUE(tank_unit != nullptr);
		ASSERT_EQ(
			static_cast<uint8_t>(core::tactics::role_of(*tank_unit)),
			static_cast<uint8_t>(core::data::CombatRole::Tank)
		);
		ASSERT_TRUE(
			core::tactics::role_has_zoc(core::tactics::role_of(*tank_unit))
		);
		ASSERT_EQ(
			core::tactics::role_taunt_bonus(core::tactics::role_of(*tank_unit)),
			core::tactics::TANK_TAUNT_WEIGHT_BONUS
		);
		ASSERT_OK(sim->defend(BattleUnitId::from(1)));
		ASSERT_TRUE(sim->defending(BattleUnitId::from(1)));
		ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{3});
	}

	// 2) Melee 长柄：攻击距离固定 1-2（可隔己方坦克输出）。
	{
		BattleSetup setup{};
		setup.width = 9;
		setup.height = 9;
		setup.seed = 6;
		BattleUnit melee = make_fighter(core::hex_from_offset(4, 4), Team::Player, 0, 1);
		melee.main_hand = core::data::Weapon::WindRendingBoneSpear;
		melee.off_hand = core::data::Weapon::SinewHornRecurve;
		setup.units = {melee};
		auto sim = BattleSim::create(setup);
		ASSERT_OK(sim);
		const BattleUnit* melee_unit = sim->unit(BattleUnitId::from(1));
		ASSERT_TRUE(melee_unit != nullptr);
		ASSERT_EQ(
			static_cast<uint8_t>(core::tactics::role_of(*melee_unit)),
			static_cast<uint8_t>(core::data::CombatRole::Melee)
		);
		const std::vector<HexPos> reach = sim->attack_range(BattleUnitId::from(1));
		ASSERT_FALSE(reach.empty());
		bool has_two_range = false;
		for (const HexPos pos : reach) {
			const int32_t distance = core::hex_distance(melee_unit->pos, pos);
			ASSERT_TRUE(distance >= 1 && distance <= 2);
			if (distance == 2) {
				has_two_range = true;
			}
		}
		ASSERT_TRUE(has_two_range);
	}

	// 3) Ranged 高地：站高度 >= 2 的地块射程 8 → 9。
	{
		BattleSetup setup{};
		setup.width = 21;
		setup.height = 17;
		setup.seed = 7;
		std::vector<BattleTile> tiles(static_cast<std::size_t>(21) * 17);
		const std::size_t hill_slot = static_cast<std::size_t>(8) * 21 + 10;
		tiles[hill_slot].height = 2;
		BattleUnit hill_archer = make_fighter(core::hex_from_offset(10, 8), Team::Player, 0, 1);
		hill_archer.main_hand = core::data::Weapon::SinewHornRecurve;
		hill_archer.off_hand = core::data::Weapon::BoneSplittingAxe;
		BattleUnit plain_archer = make_fighter(core::hex_from_offset(4, 4), Team::Player, 0, 2);
		plain_archer.main_hand = core::data::Weapon::SinewHornRecurve;
		plain_archer.off_hand = core::data::Weapon::BoneSplittingAxe;
		setup.units = {hill_archer, plain_archer};
		setup.tiles = tiles;
		auto sim = BattleSim::create(setup);
		ASSERT_OK(sim);
		const auto max_range_for = [&sim](BattleUnitId unit_id) {
			const BattleUnit* archer = sim->unit(unit_id);
			int32_t best = 0;
			if (archer == nullptr) {
				return best;
			}
			for (const HexPos pos : sim->attack_range(unit_id)) {
				const int32_t distance = core::hex_distance(archer->pos, pos);
				if (distance > best) {
					best = distance;
				}
			}
			return best;
		};
		ASSERT_EQ(max_range_for(BattleUnitId::from(1)), 9); // 高地 +1
		ASSERT_EQ(max_range_for(BattleUnitId::from(2)), 8); // 平地
	}

	// 4) Mage 元素连锁：同一回合 唤雨（积水）→ 落雷（感电 1.5x 连锁）。
	{
		BattleSetup setup{};
		setup.width = 9;
		setup.height = 9;
		setup.seed = 8;
		BattleUnit mage = make_fighter(core::hex_from_offset(2, 4), Team::Player, 0, 1);
		mage.main_hand = core::data::Weapon::DragonChantThunderStaff; // 含 唤雨/落雷
		mage.off_hand = core::data::Weapon::BoneSplittingAxe;
		mage.speed = 30;
		mage.attrs[ATTR_AGI] = 60;
		BattleUnit target = make_fighter(core::hex_from_offset(5, 4), Team::Enemy, 0, 2);
		target.speed = 20;
		target.hp_max = 300;
		target.hp = 300;
		setup.units = {mage, target};
		auto sim = BattleSim::create(setup);
		ASSERT_OK(sim);
		const BattleUnit* mage_unit = sim->unit(BattleUnitId::from(1));
		ASSERT_TRUE(mage_unit != nullptr);
		ASSERT_EQ(
			static_cast<uint8_t>(core::tactics::role_of(*mage_unit)),
			static_cast<uint8_t>(core::data::CombatRole::Mage)
		);
		const HexPos target_pos = target.pos;
		ASSERT_OK(
			sim->use_skill(BattleUnitId::from(1), core::data::Skill::RainCall, target_pos)
		);
		ASSERT_EQ(sim->board().tile_at(target_pos)->element, GroundElement::Soaked);
		const uint16_t hp_before = sim->unit(BattleUnitId::from(2))->hp;
		ASSERT_OK(
			sim->use_skill(BattleUnitId::from(1), core::data::Skill::ThunderFell, target_pos)
		);
		ASSERT_EQ(sim->board().tile_at(target_pos)->element, GroundElement::None);
		ASSERT_TRUE(sim->unit(BattleUnitId::from(2))->hp < hp_before);
		ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{0}); // 2 + 2 AP
	}
}

TEST_CASE(tactics_combat, skill_cooldown_ticks_on_own_turn_start) {
	BattleSetup setup{};
	setup.width = 7;
	setup.height = 7;
	setup.seed = 2026;
	BattleUnit mage = make_fighter(core::hex_from_offset(2, 2), Team::Player, 0, 1);
	mage.main_hand = core::data::Weapon::DragonChantThunderStaff; // 落雷 cd = 1
	mage.off_hand = core::data::Weapon::BoneSplittingAxe;
	BattleUnit target = make_fighter(core::hex_from_offset(4, 2), Team::Enemy, 0, 2);
	target.hp_max = 400;
	target.hp = 400;
	setup.units = {mage, target};
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);
	const BattleUnitId mage_id = BattleUnitId::from(1);
	ASSERT_EQ(sim->current().raw(), 1u);
	ASSERT_OK(
		sim->use_skill(mage_id, core::data::Skill::ThunderFell, target.pos)
	);
	// 冷却中：同一回合再次施放被拒绝。
	auto cooling = sim->use_skill(mage_id, core::data::Skill::ThunderFell, target.pos);
	ASSERT_ERR(cooling);
	ASSERT_EQ(cooling.error(), core::Error::InvalidState);

	sim->end_turn(); // 敌方回合
	sim->end_turn(); // 回到法师回合：start_turn 递减冷却 1 -> 0
	ASSERT_EQ(sim->current().raw(), 1u);
	ASSERT_OK(
		sim->use_skill(mage_id, core::data::Skill::ThunderFell, target.pos)
	);
}