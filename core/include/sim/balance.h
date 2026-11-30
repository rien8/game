#pragma once

// P1.9 平衡调参面 (plan §0 Q10: CLI key=value 覆盖平衡参数).
//
// 全部倍率用 per-mille（1000 == 1.0x），阈值/成长用整数点。CLI:
//   sim_cli run    --set birth=2000 --set trib_threshold=65
//   sim_cli matrix --set yield=1200 ...
// 默认值即当前平衡基线；P1.9 扫参后把结论写进 doc/chieftain/balance_report.md。

#include "base/fixed_types.h"

#include <cstdint>
#include <string_view>

namespace core::sim {

struct BalanceTuning {
	// --- 经济 ---
	PerMille yield_mul{1000};            // 聚落产出（粮/木/石/矿/灵石/兽材）
	PerMille birth_mul{1000};            // 出生率（人口 × 2‰/日 的倍率）
	PerMille starvation_death_mul{1000}; // 饥荒致死率（1%/挨饿者/日 的倍率）
	PerMille lifespan_mul{1000};         // 寿元

	// --- 生态与压力 ---
	PerMille fauna_mul{1000};     // 兽群目标数
	PerMille raid_size_mul{1000}; // 兽袭规模（并入 ecology 的 raid_freq 倍率）
	PerMille raid_power_mul{1000}; // 兽袭强度（每只异兽折算战力）
	PerMille guard_mitigation_mul{1000}; // 守卫减伤
	uint16_t pressure_start_day{30};     // 第 N 天之后加压（A3 用）
	PerMille late_pressure_mul{1000};    // 加压倍率（兽袭强度）

	// --- 天道 ---
	uint8_t tribulation_threshold{68};  // 六维触发阈值（P1.9/Q24：80 → 68）
	PerMille tribulation_freq_mul{1000}; // 天罚频率（候选检查间隔的倍率语义：越大越频繁）
	uint16_t attr_growth_per_decade{0};  // 每 10 年全族六维成长（点，上限 100）

	// --- 扩张 ---
	PerMille vanguard_supplies_mul{1000};   // 随队口粮天数
	PerMille settle_grain_mul{1000};        // 新聚落起始粮（按剩余口粮折算的倍率）
};

// 防御性校验：倍率夹在 [100, 20000]，阈值 1..100，避免手滑把平衡扫参写成负数。
[[nodiscard]] inline bool balance_tuning_valid(const BalanceTuning& tuning) noexcept {
	const PerMille muls[] = {
		tuning.yield_mul,
		tuning.birth_mul,
		tuning.starvation_death_mul,
		tuning.lifespan_mul,
		tuning.fauna_mul,
		tuning.raid_size_mul,
		tuning.raid_power_mul,
		tuning.guard_mitigation_mul,
		tuning.late_pressure_mul,
		tuning.tribulation_freq_mul,
		tuning.vanguard_supplies_mul,
		tuning.settle_grain_mul,
	};
	for (const PerMille value : muls) {
		if (value < 100 || value > 20000) {
			return false;
		}
	}
	return tuning.tribulation_threshold >= 1 && tuning.tribulation_threshold <= 100 &&
		   tuning.attr_growth_per_decade <= 20 && tuning.pressure_start_day <= 3600;
}

// 把一对 key=value 写进 tuning。未知 key 或越界值返回 false（调用方报错退出）。
[[nodiscard]] bool apply_tuning_key(BalanceTuning& tuning, std::string_view key, int64_t value) noexcept;

// 供 CLI `--help` 打印。
[[nodiscard]] std::string_view balance_keys_help() noexcept;

} // namespace core::sim
