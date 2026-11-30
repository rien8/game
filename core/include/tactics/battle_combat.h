#pragma once

// 战棋结算核心 (P2.2)：命中 / 伤害 / 架势击破 / 元素连锁。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4「命中/伤害」与 §2.3「四定位」；
//          doc/code_artifact.md §5.2「元素地形连锁」。
//
// 全部整数千分比运算（1000 = 1.0x），不出现浮点，保证同种子逐位确定。
//
// 命中率（per-mille）：
//   hit = clamp(850 + 高度差*60(±180 封顶) + (攻方敏 - 守方敏) + 夹击100/背击200, 150, 980)
// 伤害：
//   attr_bonus = Σ(属性值 × 武器 scaling.per_mille / 100)        // 主手双属性
//   base       = skill.power × (1000 + attr_bonus) / 1000
//   base      -= 目标护甲（Con/2 + 盾牌护甲）
//   依次乘：朝向（正面1000 / 夹击1100 / 背击1200）→ 元素克制（克1250 / 被克800）
//           → 暴击1500（暴击率 clamp(100 + 敏差, 0, 600)）→ 防御姿态减伤（-400）
//   命中至少造成 1 点伤害。
// 架势：
//   命中后扣 stance_damage（技能表值，0 则默认 damage/2）；
//   架势归零 → stance_broken=true，架势重置为 stance_max/2 且 ap=0（眩晕，跳过下一次行动）。
// 元素连锁（apply_ground_element 落地时结算）：
//   Soaked  + Thunder → 感电 ×1.5（溅射见 BattleSim::use_skill）
//   Burning + Wood    → 焚原 ×1.2（地面转为燃烧）
//   Poisoned+ Fire    → 毒爆 ×1.3（地面转为燃烧）

#include <cstdint>

#include "base/rng.h"
#include "tactics/battle_types.h"

namespace core::tactics {

// 命中率常量（单测直接引用，公式与测试表驱动共享同一组数）。
inline constexpr int32_t HIT_BASE_PER_MILLE = 850;
inline constexpr int32_t HIT_HEIGHT_STEP_PER_MILLE = 60;
inline constexpr int32_t HIT_HEIGHT_CAP_PER_MILLE = 180;
inline constexpr int32_t HIT_FLANK_BONUS_PER_MILLE = 100;
inline constexpr int32_t HIT_REAR_BONUS_PER_MILLE = 200;
inline constexpr int32_t HIT_MIN_PER_MILLE = 150;
inline constexpr int32_t HIT_MAX_PER_MILLE = 980;

// 伤害常量。
inline constexpr int32_t CRIT_BASE_PER_MILLE = 100;
inline constexpr int32_t CRIT_MAX_PER_MILLE = 600;
inline constexpr int32_t CRIT_DAMAGE_MUL_PER_MILLE = 1500;
inline constexpr int32_t ELEMENT_STRONG_MUL_PER_MILLE = 1250;
inline constexpr int32_t ELEMENT_WEAK_MUL_PER_MILLE = 800;
inline constexpr int32_t FACING_FRONT_MUL_PER_MILLE = 1000;
inline constexpr int32_t FACING_FLANK_MUL_PER_MILLE = 1100;
inline constexpr int32_t FACING_REAR_MUL_PER_MILLE = 1200;
inline constexpr int32_t DEFEND_REDUCTION_PER_MILLE = 400;

// 护甲：Con / 2 +（副手盾 4 + tier*2）。
inline constexpr int32_t ARMOR_CON_DIVISOR = 2;
inline constexpr int32_t SHIELD_ARMOR_BASE = 4;
inline constexpr int32_t SHIELD_ARMOR_PER_TIER = 2;

// 朝向关系：以目标面朝方向为"正面"，两侧为夹击，后侧三向为背击。
enum class FacingRelation : uint8_t {
	Front = 0,
	Flank,
	Rear,
};

struct CombatResult {
	int32_t hit_per_mille{};
	uint16_t damage{};
	uint16_t stance_damage{};
	bool hit{};
	bool critical{};
	bool flank{};
	bool rear{};
	bool stance_broken{}; // 架势清零 → 眩晕（跳过下一次行动）
	bool killed{};
	core::data::Element element{};
};

// 由棋盘高度 / 朝向推导的修正（单测可独立验证；防御姿态属于 BattleSim 运行时状态，
// 这里恒为 0，由 BattleSim 在结算前填入 400）。
struct CombatModifiers {
	int32_t height_bonus_per_mille{};
	int32_t flank_bonus_per_mille{};
	int32_t rear_bonus_per_mille{};
	int32_t defend_reduction_per_mille{};
};

// 目标相对攻击者的朝向关系。非相邻（远程）时按最近的六向扇区近似。
[[nodiscard]] FacingRelation facing_relation(
	HexPos defender_pos,
	uint8_t defender_facing,
	HexPos attacker_pos
) noexcept;

[[nodiscard]] CombatModifiers compute_modifiers(
	const HexBoard& board,
	const BattleUnit& attacker,
	const BattleUnit& target
) noexcept;

// 命中率（per-mille，已 clamp 到 [HIT_MIN, HIT_MAX]）。
// skill 目前不改变命中（技能表没有命中字段），保留参数以便 P2.5 扩展。
[[nodiscard]] int32_t hit_chance_per_mille(
	const HexBoard& board,
	const BattleUnit& attacker,
	const BattleUnit& target,
	const core::data::SkillDef& skill,
	const CombatModifiers& mods
) noexcept;

// 护甲值（减伤前先扣的固定值）。
[[nodiscard]] int32_t unit_armor(const BattleUnit& unit) noexcept;

// 本次攻击实际生效的元素：技能元素，若为 None 则取主手武器元素。
[[nodiscard]] core::data::Element attack_element(
	const BattleUnit& attacker,
	const core::data::SkillDef& skill
) noexcept;

// 五行克制倍率（千分比）：克 → 1250，被克 → 800，无关/None → 1000。
[[nodiscard]] int32_t element_advantage_mul_per_mille(
	core::data::Element attacker_element,
	core::data::Element defender_element
) noexcept;

// 暴击率（per-mille，已 clamp）。
[[nodiscard]] int32_t crit_chance_per_mille(
	const BattleUnit& attacker,
	const BattleUnit& target
) noexcept;

// 一次攻击的完整结算：命中 → 伤害 → 架势 → 击杀。
// 会直接修改 target（HP / alive / stance / ap）并消耗 rng 抽取（命中与暴击各一次）。
[[nodiscard]] CombatResult resolve_attack(
	const HexBoard& board,
	BattleUnit& attacker,
	BattleUnit& target,
	const core::data::SkillDef& skill,
	const CombatModifiers& mods,
	core::Rng& rng
) noexcept;

// 元素地形连锁结果。
struct GroundChain {
	core::data::Element element{}; // 技能带来的元素
	int32_t damage_mul_per_mille{1000};
	bool chain_triggered{};
};

// 技能落地后改写 center 半径 radius 内地块元素，并返回最高连锁倍率。
// 无冲突时按元素覆盖地面状态（Water→积水 / Fire→燃烧 / Poison→毒雾）；
// 有冲突时按连锁规则转化地面（感电后积水消失 / 焚原与毒爆转为燃烧）。
[[nodiscard]] GroundChain apply_ground_element(
	HexBoard& board,
	HexPos center,
	uint8_t radius,
	core::data::Element element
) noexcept;

} // namespace core::tactics
