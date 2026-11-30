#pragma once

// 劳力政令：权重 -> 工人分配 -> 任务偏好 (plan §2.6 / design doc §4.1 DevFocus).

#include "base/error.h"
#include "data/defs_common.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstdint>
#include <expected>
#include <span>

namespace core::tribe {

inline constexpr uint16_t POLICY_WEIGHT_TOTAL = 1000;

struct ChannelShare {
	std::array<uint16_t, LABOR_CHANNEL_COUNT> workers{};
	uint16_t total{};
};

// 权重和必须 > 0；全零政令非法。
[[nodiscard]] bool policy_valid(const LaborPolicy& policy) noexcept;

// 把权重缩放到总和 1000（四舍五入，余数补给权重最大的通道），便于跨政令比较。
void normalize_policy(LaborPolicy& policy) noexcept;

// 大整数分配：用最大余数法把 workers 按权重分成五份，总和严格等于 workers。
[[nodiscard]] ChannelShare distribute_workers(uint16_t workers, const LaborPolicy& policy) noexcept;

[[nodiscard]] std::expected<void, core::Error> set_policy_weight(
	LaborPolicy& policy,
	LaborChannel channel,
	uint16_t weight
) noexcept;

// 把可用族人按政令分配到五条通道，并写入 settlement.jobs（旧的指派表被替换）。
[[nodiscard]] std::expected<ChannelShare, core::Error> assign_jobs(
	Settlement& settlement,
	std::span<const HumanId> available
) noexcept;

// 发展倾向对某通道的产出加成（per-mille）。
[[nodiscard]] int16_t channel_bonus_per_mille(LaborChannel channel, core::data::DevFocus focus) noexcept;

// 委任总督：宏观指令 -> 具体政令与建造顺序。
[[nodiscard]] std::expected<void, core::Error> apply_governor_order(
	Settlement& settlement,
	GovernorOrder order
) noexcept;

} // namespace core::tribe
