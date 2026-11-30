#pragma once

// 武器决定定位 (P2.3)：四定位被动 / 机制钩子（纯函数，不做行为树）。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.3「无职业 + 武器决定定位」；
//          doc/code_artifact.md §5.2「四大战斗定位与元素地形连锁」。
//
// 定位由装备推导（data::role_from_categories）：
//   副手是盾 → Tank；否则主手类别：近战 → Melee / 远程 → Ranged / 法杖法器 → Mage。
// 四定位的机制钩子：
//   Tank   ：ZOC（role_has_zoc）+ 嘲讽权重（role_taunt_bonus）；
//   Melee  ：长柄 2 格 / 重兵横扫 / 双持背刺，由武器表与技能表表达；
//   Ranged ：高地射程 +1（role_range_bonus）；
//   Mage   ：元素地形连锁（element_chain_mul_per_mille）。
//
// 本头文件只放声明；实现见 core/src/tactics/battle_roles.cpp。

#include <array>
#include <cstdint>

#include "data/defs_common.h"
#include "data/weapon_defs.h"
#include "tactics/battle_types.h"

namespace core::tactics {

// 高地判定：地块高度 >= 2 视为高地（plan §2.4 高度 0-3）。
inline constexpr uint8_t HIGH_GROUND_HEIGHT = 2;
// Ranged 站高地额外射程（格）。
inline constexpr int32_t RANGED_HIGH_GROUND_RANGE_BONUS = 1;
// Tank 嘲讽权重（P2.5 威胁表使用的附加权重，千分比）。
inline constexpr uint16_t TANK_TAUNT_WEIGHT_BONUS = 300;
// 元素连锁倍率（千分比）。
inline constexpr int32_t CHAIN_SOAKED_THUNDER_MUL_PER_MILLE = 1500;
inline constexpr int32_t CHAIN_BURNING_WOOD_MUL_PER_MILLE = 1200;
inline constexpr int32_t CHAIN_POISONED_FIRE_MUL_PER_MILLE = 1300;

// 由当前主副手推导战斗定位。
[[nodiscard]] core::data::CombatRole role_of(const BattleUnit& unit) noexcept;

// 定位射程加成：Ranged 站高地 +1，其余恒 0。
[[nodiscard]] int32_t role_range_bonus(core::data::CombatRole role, uint8_t height) noexcept;

// 是否拥有控制区域（ZOC）：只有 Tank。
[[nodiscard]] bool role_has_zoc(core::data::CombatRole role) noexcept;

// 嘲讽权重：Tank > 0（P2.5 威胁表使用），其余 0。
[[nodiscard]] uint16_t role_taunt_bonus(core::data::CombatRole role) noexcept;

// 元素地形连锁倍率：Soaked+Thunder / Burning+Wood / Poisoned+Fire 触发，其余 1000。
[[nodiscard]] int32_t element_chain_mul_per_mille(
	GroundElement existing,
	core::data::Element incoming
) noexcept;

// 元素对应的地面状态（Water→Soaked / Fire→Burning / Poison→Poisoned / 其余 None）。
[[nodiscard]] GroundElement ground_element_of(core::data::Element element) noexcept;

// 当前可用技能栏（换武器即换技能栏）：
//   主手 3 个专属战技；若主手非双手且副手是另一件武器，再追加副手 3 个（去重）。
//   例：单手短兵 + 盾 → Tank 同时拥有盾系与短兵战技；双手重兵则只有主手战技。
struct BattleSkillBar {
	std::array<core::data::Skill, 6> skills{};
	uint8_t count{};
};

[[nodiscard]] BattleSkillBar skill_bar(const BattleUnit& unit) noexcept;

[[nodiscard]] bool skill_available(const BattleUnit& unit, core::data::Skill skill) noexcept;

} // namespace core::tactics
