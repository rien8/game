#pragma once

// 异兽战棋 AI (P2.5)：威胁表 + 单步决策（目标 / 技能 / 移动 / 防御撤离）。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4「仇恨」与「大型单位」；
//          doc/code_artifact.md §5.2/§5.3；doc/chieftain/execution_phases.md P2.5。
//
// 威胁分（整数 per-mille 加权；不出现浮点，禁止浮点分支）：
//   damage   = 估计普攻伤害（属性加成 − 护甲，正面 ×1.0、元素克制；不含暴击/命中随机）
//   taunt    = role_taunt_bonus(role_of(target)) + target.taunt          // ‰
//   hp_ratio = target.hp * 1000 / target.hp_max                          // ‰
//   weakness = clamp((1000 - hp_ratio) + 元素克制差(克 +250 / 被克 −250), 0, 1000) // ‰
//   高智（intelligence >= 2，如九尾）：
//     score = damage_weight * damage / 100
//           + taunt_weight  * taunt / 1000
//           - distance_weight * hex_distance(actor, target)
//           + weakness_weight * weakness / 1000
//           + 200 * (1000 - hp_ratio) / 1000          // 高智额外优先残血/脆皮
//   低智（intelligence <= 1，凶兽/祥兽）：只受嘲讽与最近目标影响
//     score = taunt_weight * taunt / 1000 - distance_weight * hex_distance
//
// 决策顺序（单步动作，P2.8 自动战斗按回合反复调用）：
//   1) 行动者非法/死亡 → Defend；
//   2) hp < retreat_hp_per_mille 且 aggression < 75 → 有可达撤离格 Flee，否则 Defend；
//   3) 选威胁分最高的存活敌对目标（并列用传入 core::Rng 抽取，保证同 seed 逐位一致）；
//   4) 目标在武器射程内：比较「武器普攻 / 技能栏战技 / 部位技能」的期望伤害，
//      部位技能额外乘 boss_part_priority_per_mille；最高者 → Skill，否则 → Attack；
//   5) 目标不在射程内：用与 BattleSim 同口径的 AP 最短路（地形耗 + 敌方 Tank ZOC 附加费）
//      选一个可达格，使与目标的六角距离最小 → Move；无法靠近 → Defend。
//
// 确定性：只用整数；遍历顺序固定；平局随机只从传入 rng 取。同局面同 seed 两次决策
// 逐位一致（tests/unit/test_tactics_ai.cpp::ai_decision_is_deterministic）。
//
// 本阶段只输出「决策」，执行仍由 battle_sim 负责（P2.8 接自动战斗）。大型单位 3/4/7
// 格占位/碰撞与部位技能执行入口不在 P2.5 允许改动的文件内（见汇报「契约缺口」）。

#include <cstdint>
#include <span>

#include "base/fixed_types.h"
#include "base/hex.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "tactics/battle_types.h"
#include "tactics/boss_part.h"

namespace core::tactics {

// 威胁表权重（整数 per-mille），可由数据/难度覆盖；默认值见 default_ai_tuning()。
struct AiTuning {
	PerMille damage_weight{400};
	PerMille taunt_weight{300};
	PerMille distance_weight{200};
	PerMille weakness_weight{100};
	uint16_t retreat_hp_per_mille{200}; // 血量低于该比例考虑撤离/防御
	uint16_t boss_part_priority_per_mille{1500};
};

[[nodiscard]] const AiTuning& default_ai_tuning() noexcept;

// 高智阈值 / 高智残血加成 / 伤害估计缩放 / 无目标哨兵。
inline constexpr uint8_t AI_HIGH_INTELLIGENCE_THRESHOLD = 2;
inline constexpr int32_t AI_HIGH_INTELLIGENCE_PER_MILLE_BONUS = 200;
inline constexpr int32_t AI_DAMAGE_ESTIMATE_SCALE = 100;
inline constexpr uint32_t AI_NO_TARGET = 0xFFFFFFFFu;
inline constexpr uint8_t AI_NO_PART = 0xFF;

// 单步动作；执行语义与 battle_sim.h 的动作一一对应。
enum class AiAction : uint8_t {
	Move = 0,
	Attack = 1,
	Skill = 2,
	Defend = 3,
	Flee = 4,
	Count = 5,
};

struct AiDecision {
	AiAction action{AiAction::Defend};
	uint32_t target_unit{AI_NO_TARGET}; // BattleUnit id（AI_NO_TARGET = 无）
	// part_index != AI_NO_PART 时 = 部位 skill_ids 下标（0..3）；
	// part_index == AI_NO_PART 时 = skill_bar(actor).skills 下标（0..5）。
	uint8_t skill_index{0};
	HexPos move_to{};   // Move/Flee 目的地；其它动作填 actor.pos
	uint8_t part_index{AI_NO_PART};
};

// 决策：纯函数（不改输入），输入局面快照，输出一个单步动作；确定性。
[[nodiscard]] AiDecision decide_unit_action(
	const HexBoard& board,
	std::span<const BattleUnit> units,
	uint32_t actor_unit_id,
	const BossPartSetup* boss_parts,
	const AiTuning& tuning,
	core::Rng& rng
) noexcept;

// 威胁度（供 UI/调试与测试）：见文件头的威胁分公式。
[[nodiscard]] int32_t threat_score(
	const BattleUnit& actor,
	const BattleUnit& target,
	const HexBoard& board,
	const AiTuning& tuning
) noexcept;

// --- 数据装配辅助（P2.6 由 SpeciesDef 建 BattleUnit 时使用）--------------------
// 物种智力档：祥兽 0 / 凶兽 1 / 妖王 2 / 灾厄 3；九尾天狐（狐火迷魂）额外 +1 → 3。
// 说明：data::SpeciesDef 没有 intelligence 字段（Q16 同类数据缺口），本函数是 P2.5
// 的保守映射，P2.6 若把智力写进 species_defs.h 则改为读表。
[[nodiscard]] uint8_t species_intelligence(core::data::Species species) noexcept;

} // namespace core::tactics
