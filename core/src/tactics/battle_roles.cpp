// 武器决定定位的机制钩子实现 (P2.3)。

#include "tactics/battle_roles.h"

#include <cstddef>

#include "base/fixed_types.h"
#include "data/defs_common.h"
#include "data/weapon_defs.h"
#include "tactics/battle_types.h"

namespace core::tactics {

namespace {

// 防御性取类别：非法枚举值（越界）回退为 Melee 判定用的 ShortArm。
[[nodiscard]] constexpr core::data::WeaponCategory category_of(core::data::Weapon weapon) noexcept {
	const std::size_t index = static_cast<std::size_t>(weapon);
	if (index >= core::data::WEAPON_COUNT) {
		return core::data::WeaponCategory::ShortArm;
	}
	return core::data::WEAPON_DEFS[index].category;
}

} // namespace

core::data::CombatRole role_of(const BattleUnit& unit) noexcept {
	return core::data::role_from_categories(category_of(unit.main_hand), category_of(unit.off_hand));
}

int32_t role_range_bonus(core::data::CombatRole role, uint8_t height) noexcept {
	if (role != core::data::CombatRole::Ranged) {
		return 0;
	}
	return height >= HIGH_GROUND_HEIGHT ? RANGED_HIGH_GROUND_RANGE_BONUS : 0;
}

bool role_has_zoc(core::data::CombatRole role) noexcept {
	return role == core::data::CombatRole::Tank;
}

uint16_t role_taunt_bonus(core::data::CombatRole role) noexcept {
	return role == core::data::CombatRole::Tank ? TANK_TAUNT_WEIGHT_BONUS : uint16_t{0};
}

int32_t element_chain_mul_per_mille(
	GroundElement existing,
	core::data::Element incoming
) noexcept {
	switch (existing) {
		case GroundElement::Soaked:
			if (incoming == core::data::Element::Thunder) {
				return CHAIN_SOAKED_THUNDER_MUL_PER_MILLE;
			}
			break;
		case GroundElement::Burning:
			if (incoming == core::data::Element::Wood) {
				return CHAIN_BURNING_WOOD_MUL_PER_MILLE;
			}
			break;
		case GroundElement::Poisoned:
			if (incoming == core::data::Element::Fire) {
				return CHAIN_POISONED_FIRE_MUL_PER_MILLE;
			}
			break;
		case GroundElement::None:
		case GroundElement::Count:
			break;
	}
	return PER_MILLE_ONE;
}

GroundElement ground_element_of(core::data::Element element) noexcept {
	switch (element) {
		case core::data::Element::Water:
			return GroundElement::Soaked;
		case core::data::Element::Fire:
			return GroundElement::Burning;
		case core::data::Element::Poison:
			return GroundElement::Poisoned;
		case core::data::Element::None:
		case core::data::Element::Metal:
		case core::data::Element::Wood:
		case core::data::Element::Earth:
		case core::data::Element::Thunder:
		case core::data::Element::Count:
			return GroundElement::None;
	}
	return GroundElement::None;
}

BattleSkillBar skill_bar(const BattleUnit& unit) noexcept {
	BattleSkillBar bar{};
	auto append = [&bar](core::data::Skill skill) {
		for (std::size_t index = 0; index < bar.count; ++index) {
			if (bar.skills[index] == skill) {
				return;
			}
		}
		if (bar.count < bar.skills.size()) {
			bar.skills[bar.count] = skill;
			++bar.count;
		}
	};

	const std::size_t main_index = static_cast<std::size_t>(unit.main_hand);
	if (main_index < core::data::WEAPON_COUNT) {
		const core::data::WeaponDef& main = core::data::WEAPON_DEFS[main_index];
		for (const core::data::Skill skill : main.skills) {
			append(skill);
		}
		// 双持/副手：双手武器占满双手，副手技能栏不可用。
		const std::size_t off_index = static_cast<std::size_t>(unit.off_hand);
		if (!main.two_handed && unit.off_hand != unit.main_hand
			&& off_index < core::data::WEAPON_COUNT) {
			for (const core::data::Skill skill : core::data::WEAPON_DEFS[off_index].skills) {
				append(skill);
			}
		}
	}
	return bar;
}

bool skill_available(const BattleUnit& unit, core::data::Skill skill) noexcept {
	const BattleSkillBar bar = skill_bar(unit);
	for (std::size_t index = 0; index < bar.count; ++index) {
		if (bar.skills[index] == skill) {
			return true;
		}
	}
	return false;
}

} // namespace core::tactics
