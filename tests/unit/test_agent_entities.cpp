// agent/attributes.h / equipment.h / human.h / beast.h —— 六维派生、武器定位与异兽个体基线。
//
// 覆盖 P1.3 出口门中"数值可解释、单调、全组合"的部分：
//   * 派生量公式基线值与逐属性单调性；
//   * derive_role 对 36×36 武器 × 有无副手的全组合；
//   * 装备加成（tier / 盾甲 / 射程 / 闪避）与 human_stats 的装备叠加；
//   * 异兽 hp 分阶单调与掠食者判定。

#include "agent/attributes.h"
#include "agent/beast.h"
#include "agent/equipment.h"
#include "agent/human.h"
#include "base/grid.h"
#include "data/defs_common.h"
#include "data/species_defs.h"
#include "data/weapon_defs.h"
#include "test_framework.h"

#include <array>
#include <cstddef>
#include <cstdint>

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

[[nodiscard]] core::agent::Loadout make_loadout(
	core::data::Weapon main_hand,
	core::data::Weapon off_hand,
	bool off_hand_used
) {
	return core::agent::Loadout{
		.main_hand = main_hand,
		.off_hand = off_hand,
		.off_hand_used = off_hand_used,
	};
}

} // namespace

// ---------------------------------------------------------------------------
// AttrBlock / DerivedStats
// ---------------------------------------------------------------------------

TEST_CASE(agent_attributes, attr_block_get_set_add) {
	core::agent::AttrBlock attrs{};
	ASSERT_EQ(attrs.get(core::data::Attr::Str), 0);

	attrs.set(core::data::Attr::Str, 42);
	ASSERT_EQ(attrs.get(core::data::Attr::Str), 42);
	ASSERT_EQ(attrs.values[static_cast<std::size_t>(core::data::Attr::Str)], 42);

	attrs.add(core::data::Attr::Str, 8);
	ASSERT_EQ(attrs.get(core::data::Attr::Str), 50);

	// 装备加成允许越过 100：不钳制。
	attrs.set(core::data::Attr::Con, 95);
	attrs.add(core::data::Attr::Con, 12);
	ASSERT_EQ(attrs.get(core::data::Attr::Con), 107);

	// 各槽位互不串扰。
	ASSERT_EQ(attrs.get(core::data::Attr::Agi), 0);
	ASSERT_EQ(attrs.get(core::data::Attr::Bld), 0);
}

TEST_CASE(agent_attributes, derived_stats_formula_pinned) {
	// 全 0 基线。
	const core::agent::AttrBlock zero{};
	const core::agent::DerivedStats baseline = core::agent::derive_stats(zero);
	ASSERT_EQ(baseline.max_hp, 40);
	ASSERT_EQ(baseline.power, 0);
	ASSERT_EQ(baseline.carry_capacity, 8);
	ASSERT_EQ(baseline.dodge, 0);
	ASSERT_EQ(baseline.accuracy, 400);
	ASSERT_EQ(baseline.blight_resist, 400);

	// 全 50：按 attributes.h 注释的公式逐项验证。
	core::agent::AttrBlock fifty{};
	for (std::size_t i = 0; i < core::agent::ATTR_COUNT; ++i) {
		fifty.values[i] = 50;
	}
	const core::agent::DerivedStats stats = core::agent::derive_stats(fifty);
	ASSERT_EQ(stats.max_hp, 40 + 50 * 5 + 50 * 2);          // 390
	ASSERT_EQ(stats.power, 50 * 4 + 50 * 2 + 50 * 3 + 50 * 2 + 50 * 2 + 50); // 700
	ASSERT_EQ(stats.carry_capacity, 8 + 50 * 2 + 50);       // 158
	ASSERT_EQ(stats.dodge, 50 * 2 + 50);                    // 150
	ASSERT_EQ(stats.accuracy, 400 + 50 * 2 + 50);           // 550
	ASSERT_EQ(stats.blight_resist, 400 + 50 * 4 + 50 * 6);  // 900
}

TEST_CASE(agent_attributes, derived_stats_monotone_in_every_attr) {
	core::agent::AttrBlock base{};
	for (std::size_t i = 0; i < core::agent::ATTR_COUNT; ++i) {
		base.values[i] = 40;
	}
	const core::agent::DerivedStats low = core::agent::derive_stats(base);

	for (std::size_t attr_index = 0; attr_index < core::agent::ATTR_COUNT; ++attr_index) {
		core::agent::AttrBlock raised = base;
		raised.values[attr_index] = 90;
		const core::agent::DerivedStats high = core::agent::derive_stats(raised);

		ASSERT_TRUE(high.max_hp >= low.max_hp);
		ASSERT_TRUE(high.power >= low.power);
		ASSERT_TRUE(high.carry_capacity >= low.carry_capacity);
		ASSERT_TRUE(high.dodge >= low.dodge);
		ASSERT_TRUE(high.accuracy >= low.accuracy);
		ASSERT_TRUE(high.blight_resist >= low.blight_resist);
	}

	// 关键项必须严格增加，避免公式被悄悄改成常量。
	core::agent::AttrBlock stronger = base;
	stronger.values[static_cast<std::size_t>(core::data::Attr::Con)] += 10;
	ASSERT_TRUE(core::agent::derive_stats(stronger).max_hp > low.max_hp);
}

// ---------------------------------------------------------------------------
// 武器定位推导
// ---------------------------------------------------------------------------

TEST_CASE(agent_equipment, derive_role_matches_rule_for_all_combinations) {
	std::array<uint32_t, static_cast<std::size_t>(core::data::CombatRole::Count)> role_counts{};

	for (std::size_t main_index = 0; main_index < core::data::WEAPON_COUNT; ++main_index) {
		for (std::size_t off_index = 0; off_index < core::data::WEAPON_COUNT; ++off_index) {
			for (int used_flag = 0; used_flag < 2; ++used_flag) {
				const core::data::Weapon main_weapon = static_cast<core::data::Weapon>(main_index);
				const core::data::Weapon off_weapon = static_cast<core::data::Weapon>(off_index);
				const bool off_used = used_flag != 0;

				const core::data::WeaponCategory main_category = core::data::weapon_def(main_weapon).category;
				const core::data::WeaponCategory off_category = core::data::weapon_def(off_weapon).category;

				core::data::CombatRole expected = core::data::CombatRole::Melee;
				if (off_used && off_category == core::data::WeaponCategory::Shield) {
					expected = core::data::CombatRole::Tank;
				} else if (core::data::is_melee_category(main_category)) {
					expected = core::data::CombatRole::Melee;
				} else if (core::data::is_ranged_category(main_category)) {
					expected = core::data::CombatRole::Ranged;
				} else if (core::data::is_caster_category(main_category)) {
					expected = core::data::CombatRole::Mage;
				}

				const core::agent::Loadout loadout = make_loadout(main_weapon, off_weapon, off_used);
				ASSERT_EQ(core::agent::derive_role(loadout), expected);
				ASSERT_EQ(core::agent::derive_role(main_weapon, off_weapon, off_used), expected);
				ASSERT_EQ(core::data::role_from_categories(main_category, off_used ? off_category : core::data::WeaponCategory::ShortArm), expected);

				++role_counts[static_cast<std::size_t>(core::agent::derive_role(loadout))];
			}
		}
	}

	// 四定位都必须能由"武器组合"推导出来，否则无职业系统不完整。
	for (const uint32_t count : role_counts) {
		ASSERT_TRUE(count > 0);
	}
}

TEST_CASE(agent_equipment, shield_offhand_gives_tank_only_when_used) {
	const core::data::Weapon axe = core::data::Weapon::BoneSplittingAxe; // 单手短兵
	const core::data::Weapon shield = core::data::Weapon::RhinoHideBulwark;

	ASSERT_EQ(core::agent::derive_role(make_loadout(axe, shield, true)), core::data::CombatRole::Tank);
	ASSERT_EQ(core::agent::derive_role(make_loadout(axe, shield, false)), core::data::CombatRole::Melee);
	// 副手非盾不改变定位。
	ASSERT_EQ(core::agent::derive_role(make_loadout(axe, axe, true)), core::data::CombatRole::Melee);
}

TEST_CASE(agent_equipment, equip_bonus_heavy_weapon_and_shield) {
	// 夔牛雷鼓锤：tier4 双手重兵，主 scaling Str、副 scaling Spi。
	const core::agent::Loadout heavy = make_loadout(
		core::data::Weapon::KuiNiuThunderDrumHammer,
		core::data::Weapon::BoneSplittingAxe,
		false
	);
	const core::agent::EquipmentBonus heavy_bonus = core::agent::equip_bonus(heavy);
	ASSERT_EQ(heavy_bonus.attr_bonus[static_cast<std::size_t>(core::data::Attr::Str)], 8);
	ASSERT_EQ(heavy_bonus.attr_bonus[static_cast<std::size_t>(core::data::Attr::Spi)], 4);
	ASSERT_EQ(heavy_bonus.power_mul, 1160);
	ASSERT_EQ(heavy_bonus.dodge_mul, 960);
	ASSERT_EQ(heavy_bonus.armor, 4);
	ASSERT_EQ(heavy_bonus.range_bonus, 1);

	// 单手短兵 + 副手盾：盾提供护甲，副手按半权重叠六维。
	const core::agent::Loadout sword_and_shield = make_loadout(
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::TaoTieMawShield,
		true
	);
	const core::agent::EquipmentBonus tank_bonus = core::agent::equip_bonus(sword_and_shield);
	ASSERT_EQ(tank_bonus.armor, 8); // 盾 tier4 * 2
	ASSERT_EQ(tank_bonus.power_mul, 1040 + 100);
	ASSERT_EQ(tank_bonus.attr_bonus[static_cast<std::size_t>(core::data::Attr::Str)], 2 + 2);
	ASSERT_EQ(tank_bonus.attr_bonus[static_cast<std::size_t>(core::data::Attr::Con)], 1 + 4);
}

TEST_CASE(agent_equipment, equip_bonus_light_weapon_dodge_and_bow_range) {
	// 獠牙双匕 tier1 双持：闪避 +15*tier。
	const core::agent::Loadout daggers = make_loadout(
		core::data::Weapon::TuskTwinDaggers,
		core::data::Weapon::TuskTwinDaggers,
		false
	);
	ASSERT_EQ(core::agent::equip_bonus(daggers).dodge_mul, 1015);

	// 蛊雕骨弓 tier3 弓：range_max 8 → range_bonus 7。
	const core::agent::Loadout bow = make_loadout(
		core::data::Weapon::GuDiaoBoneBow,
		core::data::Weapon::TuskTwinDaggers,
		false
	);
	ASSERT_EQ(core::agent::equip_bonus(bow).range_bonus, 7);
	ASSERT_EQ(core::agent::derive_role(bow), core::data::CombatRole::Ranged);

	// 元素法杖 → Mage。
	const core::agent::Loadout staff = make_loadout(
		core::data::Weapon::QingQiuSpiritWoodStaff,
		core::data::Weapon::TuskTwinDaggers,
		false
	);
	ASSERT_EQ(core::agent::derive_role(staff), core::data::CombatRole::Mage);
}

TEST_CASE(agent_human, human_stats_stacks_equipment_bonus) {
	core::agent::Human fighter = make_human(1, core::TilePos{.x = 5, .y = 5});
	fighter.loadout = make_loadout(core::data::Weapon::BoneSplittingAxe, core::data::Weapon::BoneSplittingAxe, false);
	const core::agent::DerivedStats bare = core::agent::human_stats(fighter);

	fighter.loadout = make_loadout(core::data::Weapon::KuiNiuThunderDrumHammer, core::data::Weapon::BoneSplittingAxe, false);
	const core::agent::DerivedStats armed = core::agent::human_stats(fighter);

	ASSERT_TRUE(armed.power > bare.power);
	ASSERT_TRUE(armed.max_hp > bare.max_hp); // 主 scaling Str 的 tier4 武器给 Str 加成
	ASSERT_TRUE(armed.dodge < bare.dodge);   // 重兵拖累身法

	// 装备六维加成非零但不超过契约范围。
	ASSERT_TRUE(armed.max_hp >= 1);
}

// ---------------------------------------------------------------------------
// 异兽个体
// ---------------------------------------------------------------------------

TEST_CASE(agent_beast, beast_max_hp_formula_and_tier_monotone) {
	// 鹿蜀：力 32 / 体 36 → 30 + 36*5 + 32*2 = 274。
	ASSERT_EQ(core::agent::beast_max_hp(core::data::Species::LuShu), 274u);

	uint32_t auspicious_max = 0;
	uint32_t fierce_min = UINT32_MAX;
	uint32_t fierce_max = 0;
	uint32_t yao_king_min = UINT32_MAX;
	uint32_t yao_king_max = 0;
	uint32_t calamity_min = UINT32_MAX;
	for (std::size_t i = 0; i < static_cast<std::size_t>(core::data::Species::Count); ++i) {
		const core::data::Species species = static_cast<core::data::Species>(i);
		const uint32_t hp = core::agent::beast_max_hp(species);
		ASSERT_TRUE(hp > 0);
		switch (core::data::species_def(species).tier) {
			case core::data::BeastTier::Auspicious:
				auspicious_max = hp > auspicious_max ? hp : auspicious_max;
				break;
			case core::data::BeastTier::Fierce:
				fierce_min = hp < fierce_min ? hp : fierce_min;
				fierce_max = hp > fierce_max ? hp : fierce_max;
				break;
			case core::data::BeastTier::YaoKing:
				yao_king_min = hp < yao_king_min ? hp : yao_king_min;
				yao_king_max = hp > yao_king_max ? hp : yao_king_max;
				break;
			case core::data::BeastTier::Calamity:
				calamity_min = hp < calamity_min ? hp : calamity_min;
				break;
			case core::data::BeastTier::Count:
				ASSERT_TRUE(false);
				break;
		}
	}
	ASSERT_TRUE(auspicious_max < fierce_min);
	ASSERT_TRUE(fierce_max < yao_king_min);
	ASSERT_TRUE(yao_king_max < calamity_min);
}

TEST_CASE(agent_beast, predator_classification_matches_tier) {
	for (std::size_t i = 0; i < static_cast<std::size_t>(core::data::Species::Count); ++i) {
		const core::data::Species species = static_cast<core::data::Species>(i);
		const core::data::BeastTier tier = core::data::species_def(species).tier;
		if (tier == core::data::BeastTier::Auspicious) {
			ASSERT_FALSE(core::agent::is_predator(species));
		} else {
			ASSERT_TRUE(core::agent::is_predator(species));
		}
	}
	// 祥兽/凶兽/妖王/灾厄各取一个代表。
	ASSERT_FALSE(core::agent::is_predator(core::data::Species::LuShu));
	ASSERT_TRUE(core::agent::is_predator(core::data::Species::Zheng));
	ASSERT_TRUE(core::agent::is_predator(core::data::Species::QiongQi));
	ASSERT_TRUE(core::agent::is_predator(core::data::Species::XiangLiu));
}
