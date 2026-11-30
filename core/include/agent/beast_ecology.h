#pragma once

// 异兽生态与兽袭（plan §2.1 开局保护 / §2.5 异兽表 / §4.4 / P1.3 流 B）。
//
// 生态层职责（Phase 1）：
//   * spawn_initial_fauna：世界生成时按"域 fauna 权重 + SpeciesDef::max_population
//     + habitat_mask"铺种群；妖王（及灾厄）距玩家出生点至少 YAO_KEEP_OUT_RADIUS；
//   * step_beast_ecology：每 tick 领地游荡 + 回血；存活数低于 target_beasts 时
//     每 tick 至多补 1 只（"缓慢补足"），死体超阈值时一次性压缩；
//   * compute_raid_size / spawn_raid：掠食兽潮。规模随人口、难度 raid 系数、
//     "盛世招妖" scale_threat_attraction 单调放大；前 no_raid_until_tick 天不刷；
//     首次兽袭（保护期结束后的 FIRST_RAID_WINDOW_TICKS 天）规模受
//     first_raid_pop_cap 封顶，保证 A1 前 30 天存活率。
//
// 确定性：所有随机都走调用方传入的 Rng 引用（建议 RngStream::Agent），
// 同种子同调用序列 → 逐位一致的 BeastPool。所有函数不抛异常。
//
// 数值缩放：个体 hp_max = beast_max_hp(species) × difficulty_beast_power，
// 兽袭/补种同倍率；突变词条在 Phase 1 只记录不下效果。

#include "agent/beast.h"
#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "world/region_types.h"
#include "world/spawn_guarantee.h"
#include "world/world_map.h"

#include <cstdint>
#include <expected>
#include <vector>

namespace core::agent {

using core::world::DomainLayout;
using core::world::WorldMap;

struct BeastEcologyConfig {
	uint32_t target_beasts = 300; // 192x192 目标数量（存活数）
	PerMille difficulty_beast_power{1000};
	PerMille difficulty_raid_freq{1000};
	PerMille scale_threat_attraction{1000}; // "盛世招妖"系数（规模 + 威胁吸引）
	TilePos player_spawn{};
	Ticks no_raid_until_tick{10}; // 前 10 天不刷掠食兽潮
	uint32_t first_raid_pop_cap{30};
};

struct BeastPool {
	std::vector<Beast> beasts{};
	BeastId next_id{};
};

// 首次兽袭窗口长度：从 no_raid_until_tick 起算的额外天数。默认 10 + 20 = 前 30 天，
// 与 A1「所有难度前 30 天存活率 100%」对齐。
inline constexpr Ticks FIRST_RAID_WINDOW_TICKS = 20;
// 兽袭规模硬上限：任何难度/威胁倍率下的最大单次兽潮数量。
inline constexpr uint32_t RAID_HARD_CAP = 240;

// 初始铺种群。会清空 pool 并把 next_id 重置为 1（"初始"语义）。
// 逐只放置：随机取可通行陆地格 → 用该格的域从 fauna 权重抽物种 →
// 校验单域单物种 max_population 与妖王禁入半径 → 写入 pool。
// 目标数量受地图容量/物种上限约束，正常情况下正好达到 target_beasts。
void spawn_initial_fauna(
	BeastPool& pool,
	const WorldMap& map,
	const DomainLayout& layout,
	Rng& rng,
	const BeastEcologyConfig& config
) noexcept;

// 每 tick 生态推进：领地内游荡 + hp 恢复 + 死体压缩 + 数量缓慢补足。
void step_beast_ecology(
	BeastPool& pool,
	const WorldMap& map,
	const DomainLayout& layout,
	Rng& rng,
	Ticks tick,
	const BeastEcologyConfig& config
) noexcept;

// 兽袭规模（见文件头公式说明）。population == 0 / 保护期内返回 0。
[[nodiscard]] uint32_t compute_raid_size(uint32_t population, const BeastEcologyConfig& config, Ticks tick) noexcept;

// 在 target 周围环带生成 size 只掠食兽（凶兽阶；含难度 hp 缩放）。
// 返回第一只（头兽）的 id；size == 0 / 地图非法 → InvalidArgument，
// target 越界 → OutOfBounds，一只都放不下 → GenerationFailed。
// 允许部分成功（放不下的位置跳过），只要至少生成 1 只即返回成功。
[[nodiscard]] std::expected<BeastId, core::Error> spawn_raid(
	BeastPool& pool,
	const WorldMap& map,
	const DomainLayout& layout,
	Rng& rng,
	TilePos target,
	uint32_t size,
	const BeastEcologyConfig& config
) noexcept;

// 妖王（含灾厄）是否侵入玩家出生点保护圈（Chebyshev < YAO_KEEP_OUT_RADIUS）。
// 非妖王阶一律返回 false；距离用 Beast::pos 计算（领地锚点不作为判定依据）。
[[nodiscard]] constexpr bool yao_king_is_too_close(const Beast& beast, TilePos player_spawn) noexcept {
	if (core::data::species_def(beast.species).tier != core::data::BeastTier::YaoKing
		&& core::data::species_def(beast.species).tier != core::data::BeastTier::Calamity) {
		return false;
	}
	return tile_chebyshev(beast.pos, player_spawn) < static_cast<int32_t>(core::world::YAO_KEEP_OUT_RADIUS);
}

} // namespace core::agent
