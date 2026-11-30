// 战棋结算核心实现 (P2.2)：命中 / 伤害 / 架势 / 元素地形连锁。

#include "tactics/battle_combat.h"

#include <cstddef>
#include <cstdint>

#include "base/fixed_types.h"
#include "base/hex.h"
#include "data/defs_common.h"
#include "data/weapon_defs.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_types.h"

namespace core::tactics {

namespace {

// 五行相克（克者 → 被克者）：金克木、木克土、土克水、水克火、火克金；
// 雷克水（感电）、毒克木（腐蚀）。None 不参与克制。
[[nodiscard]] constexpr bool element_beats(
	core::data::Element attacker,
	core::data::Element defender
) noexcept {
	switch (attacker) {
		case core::data::Element::Metal:
			return defender == core::data::Element::Wood;
		case core::data::Element::Wood:
			return defender == core::data::Element::Earth;
		case core::data::Element::Earth:
			return defender == core::data::Element::Water;
		case core::data::Element::Water:
			return defender == core::data::Element::Fire;
		case core::data::Element::Fire:
			return defender == core::data::Element::Metal;
		case core::data::Element::Thunder:
			return defender == core::data::Element::Water;
		case core::data::Element::Poison:
			return defender == core::data::Element::Wood;
		case core::data::Element::None:
		case core::data::Element::Count:
			return false;
	}
	return false;
}

[[nodiscard]] constexpr int32_t clamp_per_mille(int32_t value, int32_t lo, int32_t hi) noexcept {
	return value < lo ? lo : (value > hi ? hi : value);
}

// 目标到攻击者的六向扇区下标（0..5，对应 HEX_DIRECTIONS）。
// 相邻直接用 hex_direction_towards；远程非相邻时取"最接近攻击者所在方向的邻格"，
// 保证高低差/背侧判定对远程也成立且确定。
[[nodiscard]] std::size_t attacker_sector(HexPos defender_pos, HexPos attacker_pos) noexcept {
	if (core::hex_distance(defender_pos, attacker_pos) <= 1) {
		return core::hex_direction_towards(defender_pos, attacker_pos);
	}
	std::size_t best = 0;
	int32_t best_distance = -1;
	for (std::size_t direction = 0; direction < core::HEX_DIRECTION_COUNT; ++direction) {
		const HexPos probe = core::hex_neighbor(defender_pos, direction);
		const int32_t distance = core::hex_distance(probe, attacker_pos);
		if (best_distance < 0 || distance < best_distance) {
			best_distance = distance;
			best = direction;
		}
	}
	return best;
}

[[nodiscard]] int32_t attack_attribute_bonus(const BattleUnit& attacker) noexcept {
	const std::size_t weapon_index = static_cast<std::size_t>(attacker.main_hand);
	if (weapon_index >= core::data::WEAPON_COUNT) {
		return 0;
	}
	const core::data::WeaponDef& weapon = core::data::WEAPON_DEFS[weapon_index];
	int32_t bonus = 0;
	for (const core::data::AttrScale& scale : weapon.scaling) {
		const std::size_t attr_index = static_cast<std::size_t>(scale.attr);
		if (attr_index >= attacker.attrs.size()) {
			continue;
		}
		const int16_t raw = attacker.attrs[attr_index];
		const int32_t attr_value = raw > 0 ? static_cast<int32_t>(raw) : 0;
		bonus += attr_value * static_cast<int32_t>(scale.per_mille) / 100;
	}
	return bonus;
}

[[nodiscard]] int32_t facing_damage_mul(const CombatModifiers& mods) noexcept {
	if (mods.rear_bonus_per_mille > 0) {
		return FACING_REAR_MUL_PER_MILLE;
	}
	if (mods.flank_bonus_per_mille > 0) {
		return FACING_FLANK_MUL_PER_MILLE;
	}
	return FACING_FRONT_MUL_PER_MILLE;
}

// 连锁触发后地块元素如何转化：感电后积水消散；焚原/毒爆转为燃烧。
[[nodiscard]] constexpr GroundElement chained_ground_element(
	GroundElement existing,
	core::data::Element incoming
) noexcept {
	if (existing == GroundElement::Soaked && incoming == core::data::Element::Thunder) {
		return GroundElement::None;
	}
	if (existing == GroundElement::Burning && incoming == core::data::Element::Wood) {
		return GroundElement::Burning;
	}
	if (existing == GroundElement::Poisoned && incoming == core::data::Element::Fire) {
		return GroundElement::Burning;
	}
	return ground_element_of(incoming);
}

} // namespace

FacingRelation facing_relation(
	HexPos defender_pos,
	uint8_t defender_facing,
	HexPos attacker_pos
) noexcept {
	if (defender_facing >= core::HEX_DIRECTION_COUNT) {
		return FacingRelation::Front;
	}
	const std::size_t direction = attacker_sector(defender_pos, attacker_pos);
	if (direction >= core::HEX_DIRECTION_COUNT) {
		return FacingRelation::Front;
	}
	constexpr int32_t SECTORS = static_cast<int32_t>(core::HEX_DIRECTION_COUNT);
	const int32_t relative =
		((static_cast<int32_t>(direction) - static_cast<int32_t>(defender_facing)) % SECTORS + SECTORS)
		% SECTORS;
	if (relative == 0) {
		return FacingRelation::Front;
	}
	if (relative == 1 || relative == SECTORS - 1) {
		return FacingRelation::Flank;
	}
	return FacingRelation::Rear;
}

CombatModifiers compute_modifiers(
	const HexBoard& board,
	const BattleUnit& attacker,
	const BattleUnit& target
) noexcept {
	CombatModifiers mods{};
	const BattleTile* attacker_tile = board.tile_at(attacker.pos);
	const BattleTile* target_tile = board.tile_at(target.pos);
	const int32_t attacker_height =
		attacker_tile != nullptr ? static_cast<int32_t>(attacker_tile->height) : 0;
	const int32_t target_height =
		target_tile != nullptr ? static_cast<int32_t>(target_tile->height) : 0;
	const int32_t raw_bonus =
		(attacker_height - target_height) * HIT_HEIGHT_STEP_PER_MILLE;
	mods.height_bonus_per_mille = clamp_per_mille(
		raw_bonus,
		-HIT_HEIGHT_CAP_PER_MILLE,
		HIT_HEIGHT_CAP_PER_MILLE
	);
	switch (facing_relation(target.pos, target.facing, attacker.pos)) {
		case FacingRelation::Front:
			break;
		case FacingRelation::Flank:
			mods.flank_bonus_per_mille = HIT_FLANK_BONUS_PER_MILLE;
			break;
		case FacingRelation::Rear:
			mods.rear_bonus_per_mille = HIT_REAR_BONUS_PER_MILLE;
			break;
	}
	// 防御姿态是 BattleSim 运行时状态，不属于棋盘推导（compute_modifiers 恒 0）。
	mods.defend_reduction_per_mille = 0;
	return mods;
}

int32_t hit_chance_per_mille(
	const HexBoard& board,
	const BattleUnit& attacker,
	const BattleUnit& target,
	const core::data::SkillDef&,
	const CombatModifiers& mods
) noexcept {
	(void)board;
	const int32_t accuracy =
		static_cast<int32_t>(attacker.attrs[static_cast<std::size_t>(core::data::Attr::Agi)])
		- static_cast<int32_t>(target.attrs[static_cast<std::size_t>(core::data::Attr::Agi)]);
	const int32_t raw = HIT_BASE_PER_MILLE + mods.height_bonus_per_mille + accuracy
						+ mods.flank_bonus_per_mille + mods.rear_bonus_per_mille;
	return clamp_per_mille(raw, HIT_MIN_PER_MILLE, HIT_MAX_PER_MILLE);
}

int32_t unit_armor(const BattleUnit& unit) noexcept {
	const int16_t raw_con = unit.attrs[static_cast<std::size_t>(core::data::Attr::Con)];
	const int32_t con = raw_con > 0 ? static_cast<int32_t>(raw_con) : 0;
	int32_t armor = con / ARMOR_CON_DIVISOR;
	const std::size_t off_index = static_cast<std::size_t>(unit.off_hand);
	if (off_index < core::data::WEAPON_COUNT) {
		const core::data::WeaponDef& off = core::data::WEAPON_DEFS[off_index];
		if (off.category == core::data::WeaponCategory::Shield) {
			armor += SHIELD_ARMOR_BASE + SHIELD_ARMOR_PER_TIER * static_cast<int32_t>(off.tier);
		}
	}
	return armor;
}

core::data::Element attack_element(
	const BattleUnit& attacker,
	const core::data::SkillDef& skill
) noexcept {
	if (skill.element != core::data::Element::None) {
		return skill.element;
	}
	const std::size_t weapon_index = static_cast<std::size_t>(attacker.main_hand);
	if (weapon_index >= core::data::WEAPON_COUNT) {
		return core::data::Element::None;
	}
	return core::data::WEAPON_DEFS[weapon_index].element;
}

int32_t element_advantage_mul_per_mille(
	core::data::Element attacker_element,
	core::data::Element defender_element
) noexcept {
	if (attacker_element == core::data::Element::None
		|| defender_element == core::data::Element::None) {
		return PER_MILLE_ONE;
	}
	if (element_beats(attacker_element, defender_element)) {
		return ELEMENT_STRONG_MUL_PER_MILLE;
	}
	if (element_beats(defender_element, attacker_element)) {
		return ELEMENT_WEAK_MUL_PER_MILLE;
	}
	return PER_MILLE_ONE;
}

int32_t crit_chance_per_mille(const BattleUnit& attacker, const BattleUnit& target) noexcept {
	const int32_t agi_delta =
		static_cast<int32_t>(attacker.attrs[static_cast<std::size_t>(core::data::Attr::Agi)])
		- static_cast<int32_t>(target.attrs[static_cast<std::size_t>(core::data::Attr::Agi)]);
	return clamp_per_mille(CRIT_BASE_PER_MILLE + agi_delta, 0, CRIT_MAX_PER_MILLE);
}

CombatResult resolve_attack(
	const HexBoard& board,
	BattleUnit& attacker,
	BattleUnit& target,
	const core::data::SkillDef& skill,
	const CombatModifiers& mods,
	core::Rng& rng
) noexcept {
	CombatResult result{};
	result.element = attack_element(attacker, skill);
	if (!attacker.alive || !target.alive) {
		return result;
	}

	result.hit_per_mille = hit_chance_per_mille(board, attacker, target, skill, mods);
	result.flank = mods.flank_bonus_per_mille > 0;
	result.rear = mods.rear_bonus_per_mille > 0;
	if (!rng.chance_per_mille(result.hit_per_mille)) {
		return result;
	}
	result.hit = true;

	// 伤害：技能威力 × 属性加成 − 护甲，再依次乘朝向 / 元素克制 / 暴击 / 防御姿态。
	const int32_t attr_bonus = attack_attribute_bonus(attacker);
	int32_t damage = apply_per_mille_32(
		static_cast<int32_t>(skill.power),
		PER_MILLE_ONE + attr_bonus
	);
	damage -= unit_armor(target);
	if (damage < 0) {
		damage = 0;
	}
	damage = apply_per_mille_32(damage, facing_damage_mul(mods));
	damage = apply_per_mille_32(
		damage,
		element_advantage_mul_per_mille(result.element, attack_element(target, skill))
	);
	result.critical = rng.chance_per_mille(crit_chance_per_mille(attacker, target));
	if (result.critical) {
		damage = apply_per_mille_32(damage, CRIT_DAMAGE_MUL_PER_MILLE);
	}
	if (mods.defend_reduction_per_mille > 0) {
		damage = apply_per_mille_32(
			damage,
			PER_MILLE_ONE - clamp_per_mille(mods.defend_reduction_per_mille, 0, PER_MILLE_ONE)
		);
	}
	if (damage < 1) {
		damage = 1;
	}
	result.damage = static_cast<uint16_t>(damage > 65535 ? 65535 : damage);

	// 架势：技能表值优先，0 则默认 damage/2；归零 → 击破（眩晕，AP 清零）。
	uint16_t stance_damage = skill.stance_damage;
	if (stance_damage == 0) {
		stance_damage = static_cast<uint16_t>(result.damage / 2);
	}
	result.stance_damage = stance_damage;
	if (target.stance <= stance_damage) {
		target.stance = static_cast<uint16_t>(target.stance_max / 2);
		target.ap = 0;
		result.stance_broken = true;
	} else {
		target.stance = static_cast<uint16_t>(target.stance - stance_damage);
	}

	// 生命值结算：resolve_attack 直接落地（BattleSim 负责把死亡单位移出时间轴）。
	if (target.hp <= result.damage) {
		target.hp = 0;
		target.alive = false;
		result.killed = true;
	} else {
		target.hp = static_cast<uint16_t>(target.hp - result.damage);
	}
	return result;
}

GroundChain apply_ground_element(
	HexBoard& board,
	HexPos center,
	uint8_t radius,
	core::data::Element element
) noexcept {
	GroundChain chain{};
	chain.element = element;
	chain.damage_mul_per_mille = PER_MILLE_ONE;
	chain.chain_triggered = false;

	const int32_t rings = static_cast<int32_t>(radius);
	core::hex_spiral_visit(center, rings, [&board, &chain, element](HexPos pos) {
		BattleTile* tile = board.tile_mut(pos);
		if (tile == nullptr) {
			return;
		}
		const int32_t multiplier = element_chain_mul_per_mille(tile->element, element);
		if (multiplier > PER_MILLE_ONE) {
			chain.chain_triggered = true;
			if (multiplier > chain.damage_mul_per_mille) {
				chain.damage_mul_per_mille = multiplier;
			}
			tile->element = chained_ground_element(tile->element, element);
			return;
		}
		const GroundElement incoming = ground_element_of(element);
		if (incoming != GroundElement::None) {
			tile->element = incoming;
		}
	});
	return chain;
}

} // namespace core::tactics
