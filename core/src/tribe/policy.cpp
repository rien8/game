// 劳力政令实现 (plan §2.6 / design doc §4.1): 权重 → 工人分配 → 总督宏观指令。
//
// 数值均为 P1.4 初始平衡值（P1.9 可调）:
//   * 政令权重尺度自由（uint16），distribute_workers 内部归一化；normalize_policy 统一
//     缩放到 POLICY_WEIGHT_TOTAL = 1000，便于存档与跨政令比较；
//   * 默认政令 {20,30,20,20,10}（采集/生产/科研/守卫/狩猎），总和 100；
//   * 发展倾向（DevFocus）对通道的产出加成：主通道 +200 per-mille、副通道 +100
//     per-mille，其余通道 0（见 FOCUS_CHANNEL_BONUS 表）；
//   * 总督宏观指令改写政令权重（总和 100），委任（Delegated）模式下还会把关键建筑
//     前置：MaxOre → 陨铁矿场优先，Colonize → 粮仓优先。
//
// 分配使用最大余数法：总和严格等于输入工人数；并列时按「余数大 → 权重大 → 下标小」
// 的固定顺序处理，保证跨平台/跨构建逐位一致。

#include "tribe/policy.h"

#include "data/defs_common.h"
#include "tribe/tribe_types.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace core::tribe {
namespace {

[[nodiscard]] constexpr uint32_t weight_total(const LaborPolicy& policy) noexcept {
	uint32_t total = 0;
	for (const uint16_t weight : policy.weights) {
		total += weight;
	}
	return total;
}

// 发展倾向 × 劳力通道的 per-mille 加成表（P1.4 初始值）:
//   Farming  农耕  → 采集 +200、生产 +100
//   Crafting 工匠  → 生产 +200、科研 +100
//   Martial  战技  → 守卫 +200、狩猎 +100
//   Shaman   巫祝  → 科研 +200、守卫 +100
//   Frontier 拓荒  → 狩猎 +200、采集 +100
using FocusBonusRow = std::array<int16_t, LABOR_CHANNEL_COUNT>;
using FocusBonusTable = std::array<FocusBonusRow, static_cast<std::size_t>(core::data::DevFocus::Count)>;

inline constexpr FocusBonusTable FOCUS_CHANNEL_BONUS = {{
	{{200, 100, 0, 0, 0}}, // Farming
	{{0, 200, 100, 0, 0}}, // Crafting
	{{0, 0, 0, 200, 100}}, // Martial
	{{0, 0, 200, 100, 0}}, // Shaman
	{{100, 0, 0, 0, 200}}, // Frontier
}};

// 总督宏观指令 → 政令权重（总和 100）。Balanced 恢复默认值。
[[nodiscard]] constexpr LaborPolicy governor_weights(GovernorOrder order) noexcept {
	switch (order) {
		case GovernorOrder::MaxGrain:
			// 采集/生产同时调高：采集 40、生产 35（默认 20/30），科研与守卫让位。
			return LaborPolicy{.weights = {40, 35, 10, 5, 10}};
		case GovernorOrder::MaxOre:
			return LaborPolicy{.weights = {10, 55, 5, 15, 15}};
		case GovernorOrder::Fortify:
			return LaborPolicy{.weights = {10, 20, 10, 40, 20}};
		case GovernorOrder::Colonize:
			return LaborPolicy{.weights = {30, 40, 10, 10, 10}};
		case GovernorOrder::Balanced:
			[[fallthrough]];
		default:
			return LaborPolicy{.weights = {20, 30, 20, 20, 10}};
	}
}

// 委任模式下要前置的关键建筑；无特殊要求返回 Building::Count。
[[nodiscard]] constexpr core::data::Building governor_priority_building(GovernorOrder order) noexcept {
	switch (order) {
		case GovernorOrder::MaxOre:
			return core::data::Building::MeteoriteMine;
		case GovernorOrder::Colonize:
			return core::data::Building::Granary;
		default:
			return core::data::Building::Count;
	}
}

} // namespace

bool policy_valid(const LaborPolicy& policy) noexcept {
	return weight_total(policy) > 0;
}

void normalize_policy(LaborPolicy& policy) noexcept {
	const uint32_t total = weight_total(policy);
	if (total == 0) {
		// 全零政令非法（policy_valid 为 false），保持原样交给调用方拒绝。
		return;
	}

	std::array<uint16_t, LABOR_CHANNEL_COUNT> scaled{};
	uint32_t scaled_total = 0;
	for (std::size_t channel = 0; channel < LABOR_CHANNEL_COUNT; ++channel) {
		const uint64_t numerator =
			static_cast<uint64_t>(policy.weights[channel]) * static_cast<uint64_t>(POLICY_WEIGHT_TOTAL);
		const uint16_t value = static_cast<uint16_t>((numerator + total / 2u) / total);
		scaled[channel] = value;
		scaled_total += value;
	}

	// 四舍五入的尾差（最多 ±2）补给权重最大的通道；并列取下标最小的。
	std::size_t largest = 0;
	for (std::size_t channel = 1; channel < LABOR_CHANNEL_COUNT; ++channel) {
		if (policy.weights[channel] > policy.weights[largest]) {
			largest = channel;
		}
	}
	const int32_t diff = static_cast<int32_t>(POLICY_WEIGHT_TOTAL) - static_cast<int32_t>(scaled_total);
	int32_t adjusted = static_cast<int32_t>(scaled[largest]) + diff;
	if (adjusted < 0) {
		adjusted = 0;
	} else if (adjusted > 0xFFFF) {
		adjusted = 0xFFFF;
	}
	scaled[largest] = static_cast<uint16_t>(adjusted);
	policy.weights = scaled;
}

ChannelShare distribute_workers(uint16_t workers, const LaborPolicy& policy) noexcept {
	ChannelShare share{};
	share.total = workers;
	if (workers == 0) {
		return share;
	}

	const uint32_t total_weight = weight_total(policy);
	if (total_weight == 0) {
		// 非法政令的确定性兜底：全员采集（生存优先），调用方应先用 policy_valid 拒绝。
		share.workers[index_of(LaborChannel::Forage)] = workers;
		return share;
	}

	std::array<uint64_t, LABOR_CHANNEL_COUNT> remainders{};
	uint32_t assigned = 0;
	for (std::size_t channel = 0; channel < LABOR_CHANNEL_COUNT; ++channel) {
		const uint64_t numerator =
			static_cast<uint64_t>(workers) * static_cast<uint64_t>(policy.weights[channel]);
		const uint16_t quota = static_cast<uint16_t>(numerator / total_weight);
		share.workers[channel] = quota;
		remainders[channel] = numerator % total_weight;
		assigned += quota;
	}

	// 每个通道的小数部分都 < 1，所以尾数最多每通道 +1；按最大余数法逐个补。
	uint16_t leftover = static_cast<uint16_t>(workers - assigned);
	while (leftover > 0) {
		std::size_t best = 0;
		for (std::size_t channel = 1; channel < LABOR_CHANNEL_COUNT; ++channel) {
			if (remainders[channel] > remainders[best] ||
				(remainders[channel] == remainders[best] &&
				 policy.weights[channel] > policy.weights[best])) {
				best = channel;
			}
		}
		++share.workers[best];
		remainders[best] = 0;
		--leftover;
	}
	return share;
}

std::expected<void, core::Error> set_policy_weight(
	LaborPolicy& policy,
	LaborChannel channel,
	uint16_t weight
) noexcept {
	const std::size_t index = index_of(channel);
	if (index >= LABOR_CHANNEL_COUNT) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	// 允许把单个通道设为 0；整条政令是否合法由 policy_valid 判断。
	policy.weights[index] = weight;
	return {};
}

std::expected<ChannelShare, core::Error> assign_jobs(
	Settlement& settlement,
	std::span<const HumanId> available
) noexcept {
	if (available.size() > 0xFFFFu) {
		return std::unexpected{core::Error::CapacityExceeded};
	}
	const uint16_t count = static_cast<uint16_t>(available.size());
	const ChannelShare share = distribute_workers(count, settlement.labor);

	settlement.jobs.clear();
	settlement.jobs.reserve(available.size());
	std::size_t cursor = 0;
	for (std::size_t channel = 0; channel < LABOR_CHANNEL_COUNT; ++channel) {
		const LaborChannel labor_channel = static_cast<LaborChannel>(channel);
		for (uint16_t worker = 0; worker < share.workers[channel]; ++worker) {
			settlement.jobs.push_back(JobAssignment{
				.human = available[cursor],
				.channel = labor_channel,
			});
			++cursor;
		}
	}
	return share;
}

int16_t channel_bonus_per_mille(LaborChannel channel, core::data::DevFocus focus) noexcept {
	const std::size_t channel_index = index_of(channel);
	if (channel_index >= LABOR_CHANNEL_COUNT) {
		return 0;
	}
	const std::size_t focus_index = static_cast<std::size_t>(focus);
	if (focus_index >= FOCUS_CHANNEL_BONUS.size()) {
		return 0;
	}
	return FOCUS_CHANNEL_BONUS[focus_index][channel_index];
}

std::expected<void, core::Error> apply_governor_order(
	Settlement& settlement,
	GovernorOrder order
) noexcept {
	if (static_cast<std::size_t>(order) >= static_cast<std::size_t>(GovernorOrder::Count)) {
		return std::unexpected{core::Error::InvalidArgument};
	}

	settlement.labor = governor_weights(order);
	settlement.governor_order = order;

	// 直辖模式保留玩家自己排的建造顺序；只有委任总督才重排。
	if (settlement.mode == GovernorMode::Delegated) {
		const core::data::Building priority = governor_priority_building(order);
		if (priority != core::data::Building::Count) {
			// 稳定分区：关键建筑整体前移，其余保持相对顺序（幂等）。
			std::stable_partition(
				settlement.build_queue.begin(),
				settlement.build_queue.end(),
				[priority](const BuildOrder& order_item) noexcept {
					return order_item.building == priority;
				}
			);
		}
	}
	return {};
}

} // namespace core::tribe
