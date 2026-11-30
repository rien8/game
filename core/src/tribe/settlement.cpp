// 聚落经营实现 (plan §2.6): 库存、建造队列、地块改良、每日结算、聚居煞气、领土扩张。
//
// 数值口径（P1.4 初始平衡值，P1.9 扫参）:
//   * 每日结算顺序：开日库存判定饥荒 → 扣口粮 → 产出（饥荒日 ×0.7）→ 入库
//     → 聚居煞气更新 → 威望累积/领土扩张；
//   * 产出来源：建筑自产（BuildingDef 的 *_per_day 字段）+ 劳力（采集/生产/狩猎）；
//     科研劳力不出资源，文明点数由 research.cpp 的 culture_per_day 汇总；
//   * 改良建筑（7 座生产建筑）既可经 place_improvement 直接落在领土格上，也可经
//     queue_build 建成后记入 improvements（Settlement 没有独立的已建成建筑表，
//     开局建筑包也写入同一张表，见 apply_starter_kit）；
//   * 聚居煞气：人口 ≤80 每日 -0.5；>80 每日 +(pop-80)/20；上限 100；满值产出 ×0.7；
//   * 领土：核心建筑 prestige_per_day 每日累积，满 100 点半径 +1（Chebyshev，上限 4）。
//
// 建筑/个体的边界（A5）: settlement_static_hash 只覆盖建筑、改良、库存、政令等
// 「非个体」状态，显式排除 jobs（HumanId → 通道的个体指派）与 population（个体计数），
// 这样天罚落雷打死单位不会污染建筑哈希。

#include "tribe/settlement.h"

#include "tribe_internal.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/hash.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "tribe/policy.h"
#include "tribe/tribe_types.h"
#include "world/map_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace core::tribe {
namespace {

using core::data::Building;
using core::data::BuildingDef;
using core::data::ResourceAmount;
using core::data::ResourceKind;

inline constexpr std::size_t RESOURCE_COUNT = static_cast<std::size_t>(ResourceKind::Count);
inline constexpr std::array<ResourceKind, 4> PRODUCE_RESOURCES = {
	ResourceKind::Wood,
	ResourceKind::Stone,
	ResourceKind::Ore,
	ResourceKind::SpiritStone,
};

// 同一资源的重复条目先累加，再一次性比较/扣除，避免「粮 5 + 粮 5 但库存只有 8」漏判。
struct CostsTotal {
	std::array<int64_t, RESOURCE_COUNT> required{};
	bool valid{true};
};

[[nodiscard]] CostsTotal total_costs(std::span<const ResourceAmount> costs) noexcept {
	CostsTotal total{};
	for (const ResourceAmount& cost : costs) {
		const std::size_t index = static_cast<std::size_t>(cost.kind);
		if (index >= RESOURCE_COUNT) {
			total.valid = false;
			continue;
		}
		total.required[index] += static_cast<int64_t>(cost.amount);
	}
	return total;
}

// BuildingDef 里某类资源每天的自产量；兽材没有对应字段（恒 0，只能靠狩猎）。
[[nodiscard]] constexpr int16_t resource_per_day(const BuildingDef& def, ResourceKind kind) noexcept {
	switch (kind) {
		case ResourceKind::Grain: return def.grain_per_day;
		case ResourceKind::Wood: return def.wood_per_day;
		case ResourceKind::Stone: return def.stone_per_day;
		case ResourceKind::Ore: return def.ore_per_day;
		case ResourceKind::SpiritStone: return def.spirit_per_day;
		case ResourceKind::BeastMaterial: return 0;
		default: return 0;
	}
}

[[nodiscard]] int32_t blight_permille(float value) noexcept {
	const float clamped = value < 0.0f ? 0.0f
									   : (value > detail::CROWD_BLIGHT_FULL ? detail::CROWD_BLIGHT_FULL : value);
	return static_cast<int32_t>(std::lround(clamped * 1000.0f));
}

// 当日五通道实际劳力。sim 层应先把存活族人同步进 settlement.jobs；未同步（jobs 为空
// 或比人口还多）时退回按政令把 population 均分到五通道，保证单模块可独立驱动。
struct ChannelCounts {
	std::array<uint16_t, LABOR_CHANNEL_COUNT> workers{};
	uint16_t total{};
};

[[nodiscard]] ChannelCounts count_channels(const Settlement& settlement) noexcept {
	ChannelCounts counts{};
	if (settlement.jobs.empty() || settlement.jobs.size() > settlement.population) {
		const ChannelShare share = distribute_workers(settlement.population, settlement.labor);
		counts.workers = share.workers;
		counts.total = settlement.population;
		return counts;
	}
	uint32_t total = 0;
	for (const JobAssignment& job : settlement.jobs) {
		const std::size_t channel = index_of(job.channel);
		if (channel < LABOR_CHANNEL_COUNT && counts.workers[channel] < 0xFFFFu) {
			++counts.workers[channel];
			++total;
		}
	}
	counts.total = static_cast<uint16_t>(std::min<uint32_t>(total, 0xFFFFu));
	return counts;
}

// 聚落中心所在「域」的平均 herb_food（per-mille，0..1000）。
// 逐格把 float 换成整数 per-mille 再求平均，避免浮点求和在 Debug/Release 间产生
// 不同的舍入结果（A6 确定性）。
[[nodiscard]] int32_t domain_average_herb_per_mille(
	const WorldMap& map,
	const DomainLayout& layout,
	TilePos center
) noexcept {
	if (!layout.valid() || layout.width() != map.width() || layout.height() != map.height()) {
		return 0;
	}
	const std::span<const core::world::MapTile> tiles = map.tiles();
	const std::size_t expected =
		static_cast<std::size_t>(map.width()) * static_cast<std::size_t>(map.height());
	if (tiles.size() != expected) {
		return 0;
	}

	const uint8_t domain_slot = layout.domain_index_at(center);
	const int32_t width = static_cast<int32_t>(map.width());
	const int32_t height = static_cast<int32_t>(map.height());
	int64_t sum = 0;
	int64_t count = 0;
	for (int32_t y = 0; y < height; ++y) {
		for (int32_t x = 0; x < width; ++x) {
			const TilePos pos{.x = x, .y = y};
			if (layout.domain_index_at(pos) != domain_slot) {
				continue;
			}
			const core::world::MapTile& tile =
				tiles[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
					  static_cast<std::size_t>(x)];
			int32_t permille = static_cast<int32_t>(std::lround(tile.herb_food * 10.0f));
			if (permille < 0) {
				permille = 0;
			} else if (permille > 1000) {
				permille = 1000;
			}
			sum += permille;
			++count;
		}
	}
	if (count <= 0) {
		return 0;
	}
	return static_cast<int32_t>((sum + count / 2) / count);
}

void add_amount(int32_t& slot, int64_t delta) noexcept {
	if (delta <= 0) {
		return;
	}
	const int64_t updated = static_cast<int64_t>(slot) + delta;
	slot = updated >= std::numeric_limits<int32_t>::max()
			   ? std::numeric_limits<int32_t>::max()
			   : static_cast<int32_t>(updated);
}

[[nodiscard]] bool stock_is_empty(const Stock& stock) noexcept {
	for (const int32_t amount : stock.amounts) {
		if (amount != 0) {
			return false;
		}
	}
	return true;
}

} // namespace

// --- 库存 ------------------------------------------------------------------

int32_t stock_amount(const Stock& stock, core::data::ResourceKind kind) noexcept {
	const std::size_t index = static_cast<std::size_t>(kind);
	return index < RESOURCE_COUNT ? stock.amounts[index] : 0;
}

bool stock_covers(const Stock& stock, std::span<const ResourceAmount> costs) noexcept {
	const CostsTotal total = total_costs(costs);
	if (!total.valid) {
		return false;
	}
	for (std::size_t index = 0; index < RESOURCE_COUNT; ++index) {
		if (static_cast<int64_t>(stock.amounts[index]) < total.required[index]) {
			return false;
		}
	}
	return true;
}

void stock_spend(Stock& stock, std::span<const ResourceAmount> costs) noexcept {
	const CostsTotal total = total_costs(costs);
	if (!total.valid) {
		return;
	}
	for (std::size_t index = 0; index < RESOURCE_COUNT; ++index) {
		const int64_t updated = static_cast<int64_t>(stock.amounts[index]) - total.required[index];
		// 直接调用（没先 stock_covers）也不允许库存为负：扣到 0 为止。
		stock.amounts[index] = updated < 0 ? 0 : static_cast<int32_t>(updated);
	}
}

void stock_add(Stock& stock, core::data::ResourceKind kind, int32_t amount) noexcept {
	const std::size_t index = static_cast<std::size_t>(kind);
	if (index >= RESOURCE_COUNT) {
		return;
	}
	const int64_t updated = static_cast<int64_t>(stock.amounts[index]) + static_cast<int64_t>(amount);
	if (updated < 0) {
		stock.amounts[index] = 0;
	} else if (updated > std::numeric_limits<int32_t>::max()) {
		stock.amounts[index] = std::numeric_limits<int32_t>::max();
	} else {
		stock.amounts[index] = static_cast<int32_t>(updated);
	}
}

// --- 建造与改良 ------------------------------------------------------------

std::expected<void, core::Error> queue_build(
	Settlement& settlement,
	const Tribe& tribe,
	core::data::Building building
) noexcept {
	if (static_cast<std::size_t>(building) >= detail::BUILDING_KIND_COUNT) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	const BuildingDef& def = core::data::building_def(building);
	// 时代门槛：只能造「当前时代 + 1」以内的建筑；跨代建造返回 PrerequisiteMissing。
	if (def.tier > detail::era_tier_cap(detail::tribe_era(tribe))) {
		return std::unexpected{core::Error::PrerequisiteMissing};
	}
	const std::array<ResourceAmount, 4> costs = detail::building_cost(def);
	if (!stock_covers(settlement.stock, costs)) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	// 入队即一次性扣材料；之后只推进工日，不再扣资源。
	stock_spend(settlement.stock, costs);
	settlement.build_queue.push_back(BuildOrder{
		.building = building,
		.work_days_done = 0,
		.completed = false,
	});
	return {};
}

std::expected<void, core::Error> cancel_build(Settlement& settlement, std::size_t index) noexcept {
	if (index >= settlement.build_queue.size()) {
		return std::unexpected{core::Error::OutOfBounds};
	}
	const BuildOrder order = settlement.build_queue[index];
	settlement.build_queue.erase(
		settlement.build_queue.begin() + static_cast<std::ptrdiff_t>(index)
	);
	if (!order.completed && static_cast<std::size_t>(order.building) < detail::BUILDING_KIND_COUNT) {
		// P1.4 规则：取消未完工的建筑退还全部材料（进度作废）；部分退款留待 P1.9 再定。
		const std::array<ResourceAmount, 4> costs =
			detail::building_cost(core::data::building_def(order.building));
		for (const ResourceAmount& refund : costs) {
			stock_add(settlement.stock, refund.kind, static_cast<int32_t>(refund.amount));
		}
	}
	return {};
}

std::expected<core::data::Building, core::Error> step_build_queue(
	Settlement& settlement,
	uint16_t workers
) noexcept {
	// 上一 tick 已完工的条目在这里清掉，队列只保留在造的（返回过一次再出队）。
	std::erase_if(settlement.build_queue, [](const BuildOrder& order) noexcept {
		return order.completed;
	});
	if (settlement.build_queue.empty()) {
		return Building::Count;
	}

	BuildOrder& order = settlement.build_queue.front();
	const BuildingDef& def = core::data::building_def(order.building);
	// worker_slots 是建筑的常驻岗位数，也当作施工面上限；0 岗位建筑（茅屋等）按 1 人工地推进。
	const uint16_t slots = def.worker_slots == 0 ? detail::MIN_BUILD_CREW : def.worker_slots;
	const uint16_t crew =
		workers == 0 ? detail::MIN_BUILD_CREW : (workers < slots ? workers : slots);
	const uint32_t done = static_cast<uint32_t>(order.work_days_done) + static_cast<uint32_t>(crew);
	order.work_days_done = static_cast<uint16_t>(done > 0xFFFFu ? 0xFFFFu : done);
	if (def.build_days != 0 && order.work_days_done < def.build_days) {
		return Building::Count;
	}

	const Building completed = order.building;
	order.completed = true;
	// 完工的建筑记入 improvements（pos 用聚落中心；逐格摆放走 place_improvement）。
	settlement.improvements.push_back(TileImprovement{
		.id = ImprovementId::from(static_cast<uint32_t>(settlement.improvements.size() + 1u)),
		.pos = settlement.center,
		.kind = completed,
	});
	return completed;
}

std::expected<void, core::Error> place_improvement(
	Settlement& settlement,
	const Tribe& tribe,
	core::data::Building kind,
	TilePos pos
) noexcept {
	if (static_cast<std::size_t>(kind) >= detail::BUILDING_KIND_COUNT) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (!improvement_available(kind)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	const BuildingDef& def = core::data::building_def(kind);
	if (def.tier > detail::era_tier_cap(detail::tribe_era(tribe))) {
		return std::unexpected{core::Error::PrerequisiteMissing};
	}
	// 只能落在已控制的领土内（Chebyshev 半径，中心格半径 0）。
	if (tile_chebyshev(pos, settlement.center) > static_cast<int32_t>(settlement.territory_radius)) {
		return std::unexpected{core::Error::OutOfBounds};
	}
	for (const TileImprovement& existing : settlement.improvements) {
		if (existing.pos == pos) {
			return std::unexpected{core::Error::AlreadyExists};
		}
	}
	const std::array<ResourceAmount, 4> costs = detail::building_cost(def);
	if (!stock_covers(settlement.stock, costs)) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	stock_spend(settlement.stock, costs);
	settlement.improvements.push_back(TileImprovement{
		.id = ImprovementId::from(static_cast<uint32_t>(settlement.improvements.size() + 1u)),
		.pos = pos,
		.kind = kind,
	});
	return {};
}

bool improvement_available(core::data::Building kind) noexcept {
	switch (kind) {
		case Building::LumberCamp:
		case Building::Quarry:
		case Building::HunterCamp:
		case Building::Farmland:
		case Building::SpiritArrayNode:
		case Building::SpiritField:
		case Building::MeteoriteMine:
			return true;
		default:
			return false;
	}
}

int32_t improvement_daily_yield(
	const Settlement& settlement,
	core::data::ResourceKind resource
) noexcept {
	int64_t total = 0;
	for (const TileImprovement& improvement : settlement.improvements) {
		total += static_cast<int64_t>(
			resource_per_day(core::data::building_def(improvement.kind), resource)
		);
	}
	if (total < 0) {
		return 0;
	}
	if (total > std::numeric_limits<int32_t>::max()) {
		return std::numeric_limits<int32_t>::max();
	}
	return static_cast<int32_t>(total);
}

// --- 每日结算 --------------------------------------------------------------

ProductionReport step_settlement(
	Settlement& settlement,
	const WorldMap& map,
	const DomainLayout& layout,
	core::Rng& rng,
	const SettlementContext& context
) noexcept {
	// P1.4 的生产环不消耗随机数：同输入逐位可复现。兽袭/天灾的随机在各自模块取。
	(void)rng;
	(void)context.tick;
	(void)context.player_spawn;

	ProductionReport report{};
	const ChannelCounts counts = count_channels(settlement);
	report.workers = counts.total;

	// --- 1. 开日口粮：先按库存结算饥荒，再产出（饥荒日产出扣减） -----------------
	const uint16_t population = settlement.population;
	const int32_t grain_per_person = std::max<int32_t>(1, GRAIN_PER_PERSON_PER_DAY);
	const int32_t grain_need = static_cast<int32_t>(population) * grain_per_person;
	const int32_t opening_grain =
		std::max<int32_t>(0, stock_amount(settlement.stock, ResourceKind::Grain));
	const int32_t fed = std::min(grain_need, opening_grain);
	report.starving = static_cast<uint16_t>((grain_need - fed + grain_per_person - 1) / grain_per_person);
	report.consumed[static_cast<std::size_t>(ResourceKind::Grain)] = fed;
	if (fed > 0) {
		stock_add(settlement.stock, ResourceKind::Grain, -fed);
	}

	// --- 2. 产出倍率：难度 yield_mul × 饥荒 × 聚居煞气 -------------------------
	core::PerMille yield_mul = context.yield_mul < 0 ? 0 : context.yield_mul;
	if (report.starving > 0) {
		yield_mul = static_cast<core::PerMille>(
			core::apply_per_mille(yield_mul, detail::STARVATION_YIELD_PER_MILLE)
		);
	}
	if (settlement.crowd_blight >= detail::CROWD_BLIGHT_FULL) {
		const core::PerMille penalty_scale =
			context.blight_penalty_mul < 0 ? 0 : context.blight_penalty_mul;
		const core::PerMille penalty = static_cast<core::PerMille>(
			core::apply_per_mille(detail::BLIGHT_OUTPUT_PENALTY_PER_MILLE, penalty_scale)
		);
		const core::PerMille blight_mul = std::clamp<core::PerMille>(
			core::PER_MILLE_ONE - penalty,
			0,
			core::PER_MILLE_ONE
		);
		yield_mul =
			static_cast<core::PerMille>(core::apply_per_mille(yield_mul, blight_mul));
	}
	const auto scaled = [yield_mul](int64_t raw) noexcept -> int32_t {
		return static_cast<int32_t>(core::apply_per_mille(std::max<int64_t>(0, raw), yield_mul));
	};

	// --- 3. 产出：建筑自产 + 采集/生产/狩猎劳力 --------------------------------
	// 采集：0.6 粮/人日 ×（所在域平均 herb_food / 100）。
	const int32_t herb_permille =
		domain_average_herb_per_mille(map, layout, settlement.center);
	const int32_t forage_per_worker = static_cast<int32_t>(
		core::apply_per_mille(detail::FORAGE_GRAIN_PER_WORKER_PER_MILLE, herb_permille)
	);
	const int32_t forage_grain = detail::labor_yield(
		counts.workers[index_of(LaborChannel::Forage)],
		forage_per_worker
	);
	add_amount(report.produced[static_cast<std::size_t>(ResourceKind::Grain)], scaled(forage_grain));

	// 建筑自产的粮直接入库；木/石/矿/灵石再由生产劳力放大（每名 +10%，最多 +100%）。
	add_amount(
		report.produced[static_cast<std::size_t>(ResourceKind::Grain)],
		scaled(improvement_daily_yield(settlement, ResourceKind::Grain))
	);
	const int32_t produce_workers =
		std::min<int32_t>(counts.workers[index_of(LaborChannel::Produce)], detail::PRODUCE_WORKER_BONUS_CAP);
	const int32_t produce_multiplier =
		core::PER_MILLE_ONE + detail::PRODUCE_WORKER_BONUS_PER_MILLE * produce_workers;
	for (const ResourceKind resource : PRODUCE_RESOURCES) {
		const int32_t base_yield = improvement_daily_yield(settlement, resource);
		const int64_t boosted = core::apply_per_mille(base_yield, produce_multiplier);
		add_amount(report.produced[static_cast<std::size_t>(resource)], scaled(boosted));
	}

	// 狩猎：兽材 1 + 粮 0.5 / 人日，按 beast_power_mul 折算（兽越强效率越低）。
	const int32_t beast_power = std::max<int32_t>(100, context.beast_power_mul);
	const int32_t hunt_workers = counts.workers[index_of(LaborChannel::Hunt)];
	const int32_t hunt_grain_per_worker = static_cast<int32_t>(detail::divide_round(
		static_cast<int64_t>(detail::HUNT_GRAIN_PER_WORKER_PER_MILLE) * static_cast<int64_t>(core::PER_MILLE_ONE),
		static_cast<int64_t>(beast_power)
	));
	const int32_t hunt_material_per_worker = static_cast<int32_t>(detail::divide_round(
		static_cast<int64_t>(detail::HUNT_MATERIAL_PER_WORKER_PER_MILLE) * static_cast<int64_t>(core::PER_MILLE_ONE),
		static_cast<int64_t>(beast_power)
	));
	add_amount(
		report.produced[static_cast<std::size_t>(ResourceKind::Grain)],
		scaled(detail::labor_yield(static_cast<uint16_t>(hunt_workers), hunt_grain_per_worker))
	);
	add_amount(
		report.produced[static_cast<std::size_t>(ResourceKind::BeastMaterial)],
		scaled(detail::labor_yield(static_cast<uint16_t>(hunt_workers), hunt_material_per_worker))
	);

	// --- 4. 入库 --------------------------------------------------------------
	for (std::size_t index = 0; index < RESOURCE_COUNT; ++index) {
		if (report.produced[index] > 0) {
			stock_add(settlement.stock, static_cast<ResourceKind>(index), report.produced[index]);
		}
	}

	// --- 5. 聚居煞气 ----------------------------------------------------------
	const int32_t blight_before = blight_permille(settlement.crowd_blight);
	update_crowd_blight(settlement);
	const int32_t blight_after = blight_permille(settlement.crowd_blight);
	const int32_t blight_delta = std::clamp<int32_t>(
		blight_after - blight_before,
		static_cast<int32_t>(std::numeric_limits<int16_t>::min()),
		static_cast<int32_t>(std::numeric_limits<int16_t>::max())
	);
	report.crowd_blight_delta_per_mille = static_cast<int16_t>(blight_delta);

	// --- 6. 威望累积 + 领土扩张 ------------------------------------------------
	settlement.prestige += static_cast<float>(settlement_prestige_per_day(settlement));
	while (settlement.territory_radius < MAX_TERRITORY_RADIUS &&
		   settlement.prestige >= PRESTIGE_PER_TERRITORY_TILE) {
		if (!grow_territory(settlement).value_or(false)) {
			break;
		}
	}
	return report;
}

void update_crowd_blight(Settlement& settlement) noexcept {
	if (settlement.population > CROWD_BLIGHT_POPULATION) {
		const float excess = static_cast<float>(settlement.population - CROWD_BLIGHT_POPULATION);
		settlement.crowd_blight += excess / detail::CROWD_BLIGHT_GROWTH_DIVISOR;
	} else {
		settlement.crowd_blight -= detail::CROWD_BLIGHT_DECAY_PER_DAY;
	}
	if (settlement.crowd_blight < 0.0f) {
		settlement.crowd_blight = 0.0f;
	} else if (settlement.crowd_blight > detail::CROWD_BLIGHT_FULL) {
		settlement.crowd_blight = detail::CROWD_BLIGHT_FULL;
	}
}

std::expected<bool, core::Error> grow_territory(Settlement& settlement) noexcept {
	if (settlement.territory_radius >= MAX_TERRITORY_RADIUS) {
		return false; // 已到上限，威望继续累积但不再扩张
	}
	if (settlement.prestige < PRESTIGE_PER_TERRITORY_TILE) {
		return false;
	}
	settlement.prestige -= PRESTIGE_PER_TERRITORY_TILE;
	++settlement.territory_radius;
	return true;
}

int16_t settlement_prestige_per_day(const Settlement& settlement) noexcept {
	int32_t total = 0;
	for (const TileImprovement& improvement : settlement.improvements) {
		total += static_cast<int32_t>(core::data::building_def(improvement.kind).prestige_per_day);
	}
	if (total < 0) {
		return 0;
	}
	return static_cast<int16_t>(
		std::min<int32_t>(total, static_cast<int32_t>(std::numeric_limits<int16_t>::max()))
	);
}

uint16_t settlement_housing(const Settlement& settlement) noexcept {
	int32_t total = 0;
	for (const TileImprovement& improvement : settlement.improvements) {
		total += static_cast<int32_t>(core::data::building_def(improvement.kind).housing);
	}
	if (total < 0) {
		return 0;
	}
	return static_cast<uint16_t>(std::min<int32_t>(total, 0xFFFF));
}

uint16_t settlement_capacity(const Settlement& settlement) noexcept {
	const int32_t capacity =
		static_cast<int32_t>(settlement_housing(settlement)) + static_cast<int32_t>(detail::BASE_CAMP_CAPACITY);
	return static_cast<uint16_t>(std::min<int32_t>(capacity, 0xFFFF));
}

// --- A5 不变量辅助 ---------------------------------------------------------

uint64_t settlement_static_hash(const Settlement& settlement) noexcept {
	core::StableHash hasher;
	hasher.u32(settlement.id.raw());
	hasher.u32(settlement.owner.raw());
	hasher.i32(settlement.center.x);
	hasher.i32(settlement.center.y);
	hasher.u8(settlement.territory_radius);
	for (const int32_t amount : settlement.stock.amounts) {
		hasher.i32(amount);
	}
	for (const uint16_t weight : settlement.labor.weights) {
		hasher.u16(weight);
	}
	hasher.u32(static_cast<uint32_t>(settlement.build_queue.size()));
	for (const BuildOrder& order : settlement.build_queue) {
		hasher.u8(static_cast<uint8_t>(order.building));
		hasher.u16(order.work_days_done);
		hasher.u8(order.completed ? uint8_t{1} : uint8_t{0});
	}
	hasher.u32(static_cast<uint32_t>(settlement.improvements.size()));
	for (const TileImprovement& improvement : settlement.improvements) {
		hasher.u32(improvement.id.raw());
		hasher.i32(improvement.pos.x);
		hasher.i32(improvement.pos.y);
		hasher.u8(static_cast<uint8_t>(improvement.kind));
	}
	hasher.u8(static_cast<uint8_t>(settlement.mode));
	hasher.u8(static_cast<uint8_t>(settlement.governor_order));
	hasher.float_bits(settlement.crowd_blight);
	hasher.float_bits(settlement.prestige);
	hasher.u8(settlement.is_capital ? uint8_t{1} : uint8_t{0});
	// 刻意不哈希：jobs（个体 → 通道指派）与 population（个体计数），见文件头 A5 说明。
	return hasher.digest();
}

uint64_t building_hash(std::span<const Settlement> settlements) noexcept {
	core::StableHash hasher;
	for (const Settlement& settlement : settlements) {
		hasher.u64(settlement_static_hash(settlement));
	}
	return hasher.digest();
}

// --- 开局建筑包 -------------------------------------------------------------

std::expected<void, core::Error> apply_starter_kit(Settlement& settlement, core::data::StarterKitId kit) noexcept {
	const std::size_t kit_index = static_cast<std::size_t>(kit);
	if (kit_index >= detail::STARTER_KIT_TOTAL) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	// 幂等保护：已经应用过初始建筑包（或已带库存）的聚落拒绝重复应用，
	// 否则火种流亡者这种「无建筑、只发资源」的包会被重复发钱。
	if (!settlement.improvements.empty() || !stock_is_empty(settlement.stock)) {
		return std::unexpected{core::Error::AlreadyExists};
	}
	const core::data::StarterKit& starter = core::data::starter_kit(kit);

	// 本函数只负责「建筑 + 资源」：starting_tech_mask、篝火推车标记、人口由调用方处理。
	std::size_t building_slots = 0;
	for (std::size_t slot = 0; slot < starter.building_count; ++slot) {
		building_slots += static_cast<std::size_t>(starter.buildings[slot].count);
	}
	settlement.improvements.reserve(building_slots);
	uint32_t next_id = 1;
	for (std::size_t slot = 0; slot < starter.building_count; ++slot) {
		const core::data::StarterBuilding& building = starter.buildings[slot];
		for (uint8_t copy = 0; copy < building.count; ++copy) {
			settlement.improvements.push_back(TileImprovement{
				.id = ImprovementId::from(next_id),
				.pos = settlement.center,
				.kind = building.building,
			});
			++next_id;
		}
	}
	for (std::size_t slot = 0; slot < starter.resource_count; ++slot) {
		const ResourceAmount& amount = starter.resources[slot];
		stock_add(settlement.stock, amount.kind, static_cast<int32_t>(amount.amount));
	}
	return {};
}

} // namespace core::tribe

