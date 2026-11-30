#pragma once

// Phase 1 抽象战斗结算 (plan §2.6: Phase 1 还没有战棋核时，玩家相关战斗先用
// abstract_resolver 按战力公式结算；P2.8 换成战棋 AI vs AI 并复跑验收).
//
// The interface is intentionally identical in shape to what the tactics-driven
// resolver will return, so `WorldSim::submit(StartHuntCmd)` does not change when
// Phase 2 lands -- only the implementation behind it.

#include "base/fixed_types.h"
#include "data/defs_common.h"

#include <array>
#include <cstdint>

namespace core::sim {

enum class CombatScale : uint8_t {
	Skirmish = 0, // 日常小接触（Q5: 抽象结算）
	Hunt = 1,     // 围猎
	Siege = 2,    // 妖王 / 副本 Boss
	Count = 3,
};

struct AbstractCombatInput {
	std::array<int32_t, 5> party_power{}; // 参战个体的抽象战力（由 human_stats.power 折算）
	uint8_t party_count{};
	int32_t enemy_power{};
	PerMille difficulty_mul{1000}; // 异兽强度倍率（难度）
	CombatScale scale{CombatScale::Skirmish};
	uint64_t seed{};
};

struct AbstractCasualty {
	uint8_t member_index{};
	bool died{};
	uint16_t injury_days{};
};

struct AbstractCombatResult {
	bool player_won{};
	int32_t party_power_total{};
	int32_t enemy_power{};
	uint8_t party_casualties{};
	std::array<AbstractCasualty, 5> casualties{};
	uint8_t enemy_casualties{};
	uint32_t loot_units{};               // 夺能掉落格数（P2.7 细化为零件）
	PerMille party_health_per_mille{1000}; // 战后存活者整体血量比例
};

// 确定性抽象结算：同输入同输出，不含全局状态。
[[nodiscard]] AbstractCombatResult resolve_abstract_combat(const AbstractCombatInput& input) noexcept;

} // namespace core::sim
