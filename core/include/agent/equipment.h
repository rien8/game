#pragma once

// 无职业：武器决定战斗定位（plan §2.3 / P1.3）。
//
// Human 里没有职业枚举，定位只由 derive_role() 从主/副手武器类别推导：
//   副手是盾 → Tank；否则按主手类别：近战 → Melee，远程 → Ranged，法系 → Mage。
//
// 装备加成是纯函数、整数 per-mille，便于单测与确定性重放；护甲/射程等
// 战棋层专用数值先保存在 EquipmentBonus 里，由 Phase 2 tactics 消费。

#include "base/fixed_types.h"
#include "data/weapon_defs.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace core::agent {

using core::data::CombatRole;
using core::data::Weapon;
using core::data::WeaponCategory;

inline constexpr std::size_t EQUIP_ATTR_COUNT = 6;

struct Loadout {
	Weapon main_hand{};
	// 无副手时内容无意义；是否参与定位/加成只由 off_hand_used 决定。
	Weapon off_hand{};
	bool off_hand_used{};
};

struct EquipmentBonus {
	std::array<int16_t, EQUIP_ATTR_COUNT> attr_bonus{}; // 与 AttrBlock::values 同序
	PerMille power_mul{1000};
	PerMille dodge_mul{1000};
	int16_t armor{};
	int16_t range_bonus{};
};

// 定位推导（plan §2.3）：副手是盾 → Tank；否则只看主手类别。
// off_used == false 时副手类别传一个非盾类别即可（这里传 ShortArm）。
[[nodiscard]] constexpr CombatRole derive_role(Weapon main, Weapon off, bool off_used) noexcept {
	const core::data::WeaponDef& main_def = core::data::weapon_def(main);
	if (off_used) {
		const core::data::WeaponDef& off_def = core::data::weapon_def(off);
		return core::data::role_from_categories(main_def.category, off_def.category);
	}
	return core::data::role_from_categories(main_def.category, WeaponCategory::ShortArm);
}

[[nodiscard]] constexpr CombatRole derive_role(const Loadout& loadout) noexcept {
	return derive_role(loadout.main_hand, loadout.off_hand, loadout.off_hand_used);
}

// 装备加成公式（P1.3 初始平衡值）：
//   attr_bonus[武器主 scaling 属性] += 2 * tier，attr_bonus[副 scaling 属性] += tier；
//   副手参与时按一半权重（主属性 += tier、副属性 += max(1, tier/2)）。
//   power_mul = 1000 + 40*主手 tier + (副手参与 ? 25*副手 tier : 0)
//   dodge_mul = 轻兵器 +15*tier（短兵/双持/拳套/弓/投矛），重兵器 -10*tier（长柄/双手重兵）
//   armor     = 副手盾 2*tier；双手重兵额外 + tier
//   range_bonus = 主手 range_max - 1（远程武器才有意义）
[[nodiscard]] constexpr EquipmentBonus equip_bonus(const Loadout& loadout) noexcept {
	const core::data::WeaponDef& main_def = core::data::weapon_def(loadout.main_hand);
	EquipmentBonus bonus{};

	// 主手
	{
		const std::size_t primary = static_cast<std::size_t>(main_def.scaling[0].attr);
		const std::size_t secondary = static_cast<std::size_t>(main_def.scaling[1].attr);
		const int32_t tier = static_cast<int32_t>(main_def.tier);
		bonus.attr_bonus[primary] = static_cast<int16_t>(bonus.attr_bonus[primary] + 2 * tier);
		bonus.attr_bonus[secondary] = static_cast<int16_t>(bonus.attr_bonus[secondary] + tier);
	}
	bonus.power_mul = 1000 + static_cast<int32_t>(main_def.tier) * 40;
	bonus.range_bonus = static_cast<int16_t>(main_def.range_max > 1 ? main_def.range_max - 1 : 0);

	switch (main_def.category) {
		case WeaponCategory::ShortArm:
		case WeaponCategory::DualBlade:
		case WeaponCategory::Fist:
		case WeaponCategory::Bow:
		case WeaponCategory::Javelin:
			bonus.dodge_mul = 1000 + static_cast<int32_t>(main_def.tier) * 15;
			break;
		case WeaponCategory::Polearm:
		case WeaponCategory::GreatWeapon:
			bonus.dodge_mul = 1000 - static_cast<int32_t>(main_def.tier) * 10;
			break;
		default:
			break;
	}

	if (main_def.category == WeaponCategory::GreatWeapon) {
		bonus.armor = static_cast<int16_t>(bonus.armor + main_def.tier);
	}

	// 副手
	if (loadout.off_hand_used) {
		const core::data::WeaponDef& off_def = core::data::weapon_def(loadout.off_hand);
		const std::size_t primary = static_cast<std::size_t>(off_def.scaling[0].attr);
		const std::size_t secondary = static_cast<std::size_t>(off_def.scaling[1].attr);
		const int32_t tier = static_cast<int32_t>(off_def.tier);
		bonus.attr_bonus[primary] = static_cast<int16_t>(bonus.attr_bonus[primary] + tier);
		bonus.attr_bonus[secondary] = static_cast<int16_t>(bonus.attr_bonus[secondary] + (tier / 2 > 0 ? tier / 2 : 1));
		bonus.power_mul += tier * 25;
		if (off_def.category == WeaponCategory::Shield) {
			bonus.armor = static_cast<int16_t>(bonus.armor + tier * 2);
		}
	}

	return bonus;
}

} // namespace core::agent
