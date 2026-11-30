#pragma once

// 个体意图（plan §4.4 / P1.3）：Utility AI 的输出，也是移动/动作系统的输入。
//
// 意图是"可被承诺期保护的目标"，因此持久字段只有：做什么（kind）、去哪（target）、
// 对谁（target_entity）、至少坚持到哪个 tick（committed_until）、连续超时次数
// （timeout_count，由调用方 / UtilityAi 维护，用于熔断与可观测性）。
// 具体的动作执行（寻路、动画、结算）不在本模块内。

#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"

#include <cstdint>

namespace core::agent {

enum class IntentKind : uint8_t {
	Idle = 0,   // 原地待命（安全动作；熔断/无候选时的兜底）
	Forage,     // 采集：草食/果实
	Hunt,       // 狩猎：凶兽或祥兽
	Flee,       // 逃离凶兽 / 病害
	Guard,      // 守卫聚落
	Rest,       // 休息养伤
	Socialize,  // 社交/求偶
	Build,      // 建造（Phase 1 tribe 模块下达，Utility AI 不生成）
	TendField,  // 照料田地（Phase 1 tribe 模块下达，Utility AI 不生成）
	Research,   // 研究（Phase 1 tribe 模块下达，Utility AI 不生成）
	Patrol,     // 巡逻领地
	MoveTo,     // 纯移动（命令系统使用；Utility AI 不生成）
	ReturnHome, // 归巢
	Count,
};

struct IntentState {
	IntentKind kind{};
	TilePos target{};
	EntityRef target_entity{};
	Ticks committed_until{}; // 承诺期：本意图至少坚持到该 tick（不含）
	uint8_t timeout_count{};
};

} // namespace core::agent
