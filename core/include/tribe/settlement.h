#pragma once

// 聚落经营：库存、产出、建造队列、地块改良、领土扩张、聚居煞气 (plan §2.6).

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/hash.h"
#include "base/rng.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/scale_defs.h"
#include "tribe/tribe_types.h"
#include "world/region_types.h"
#include "world/world_map.h"

#include <array>
#include <cstdint>
#include <expected>
#include <span>

namespace core::tribe {

using core::world::DomainLayout;
using core::world::WorldMap;

inline constexpr uint16_t GRAIN_PER_PERSON_PER_DAY = 1;
inline constexpr uint16_t STARVATION_DISEASE_DAYS = 3;

struct SettlementContext {
	Tick tick{};
	PerMille yield_mul{1000};        // 难度产出倍率
	PerMille beast_power_mul{1000};  // 供守卫/狩猎折算
	PerMille blight_penalty_mul{1000};
	TilePos player_spawn{};
};

struct ProductionReport {
	std::array<int32_t, static_cast<std::size_t>(ResourceKind::Count)> produced{};
	std::array<int32_t, static_cast<std::size_t>(ResourceKind::Count)> consumed{};
	uint16_t workers{};
	uint16_t starving{};
	int16_t crowd_blight_delta_per_mille{};
};

// --- 库存 ------------------------------------------------------------------

[[nodiscard]] int32_t stock_amount(const Stock& stock, core::data::ResourceKind kind) noexcept;
[[nodiscard]] bool stock_covers(
	const Stock& stock,
	std::span<const core::data::ResourceAmount> costs
) noexcept;
void stock_spend(Stock& stock, std::span<const core::data::ResourceAmount> costs) noexcept;
void stock_add(Stock& stock, core::data::ResourceKind kind, int32_t amount) noexcept;
[[nodiscard]] constexpr bool stock_non_negative(const Stock& stock) noexcept {
	for (const int32_t amount : stock.amounts) {
		if (amount < 0) {
			return false;
		}
	}
	return true;
}

// --- 建造与改良 ------------------------------------------------------------

[[nodiscard]] std::expected<void, core::Error> queue_build(
	Settlement& settlement,
	const Tribe& tribe,
	core::data::Building building
) noexcept;

[[nodiscard]] std::expected<void, core::Error> cancel_build(Settlement& settlement, std::size_t index) noexcept;

// 推进建造队列；返回本 tick 完工的建筑（无完工返回 Building::Count）。
[[nodiscard]] std::expected<core::data::Building, core::Error> step_build_queue(
	Settlement& settlement,
	uint16_t workers
) noexcept;

[[nodiscard]] std::expected<void, core::Error> place_improvement(
	Settlement& settlement,
	const Tribe& tribe,
	core::data::Building kind,
	TilePos pos
) noexcept;

[[nodiscard]] bool improvement_available(core::data::Building kind) noexcept;

// 地块改良的每日产出（已含数量与地形判断由调用方提供的地块索引）。
[[nodiscard]] int32_t improvement_daily_yield(
	const Settlement& settlement,
	core::data::ResourceKind resource
) noexcept;

// --- 每日结算 --------------------------------------------------------------

// 一天一次：产出（采集/生产/狩猎）+ 口粮消耗 + 饥荒 + 聚居煞气更新。
[[nodiscard]] ProductionReport step_settlement(
	Settlement& settlement,
	const WorldMap& map,
	const DomainLayout& layout,
	core::Rng& rng,
	const SettlementContext& context
) noexcept;

void update_crowd_blight(Settlement& settlement) noexcept;

// 威望积累到阈值后领土半径 +1（上限 MAX_TERRITORY_RADIUS）。
[[nodiscard]] std::expected<bool, core::Error> grow_territory(Settlement& settlement) noexcept;

// 聚落中心建筑（图腾柱/祭坛/祖庙）提供的每日威望。
[[nodiscard]] int16_t settlement_prestige_per_day(const Settlement& settlement) noexcept;

[[nodiscard]] uint16_t settlement_housing(const Settlement& settlement) noexcept;
[[nodiscard]] uint16_t settlement_capacity(const Settlement& settlement) noexcept;

// --- A5 不变量辅助 ---------------------------------------------------------

// 建筑与非个体状态的哈希：天罚结算前后必须完全一致 (plan §2.2 硬约束)。
[[nodiscard]] uint64_t settlement_static_hash(const Settlement& settlement) noexcept;
[[nodiscard]] uint64_t building_hash(std::span<const Settlement> settlements) noexcept;

// 用一个已建成的初始建筑包初始化聚落（开局配置用）。
[[nodiscard]] std::expected<void, core::Error> apply_starter_kit(
	Settlement& settlement,
	core::data::StarterKitId kit
) noexcept;

} // namespace core::tribe
