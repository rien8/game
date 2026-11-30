// P1.4 出口门: 聚落经营。
//   1) 库存/建造队列/地块改良的完整生命周期；
//   2) 初始建筑包应用正确（建筑 + 资源，人口/科技由调用方处理）；
//   3) 人口 > 80 时聚居煞气上升，≤80 时衰减；
//   4) 威望满 100 扩张领土半径（上限 4）；
//   5) 每日结算：采集/狩猎/建筑自产/饥荒/煞气惩罚公式；
//   6) 10 年（3600 tick）经济长跑不出现负库存；
//   7) building_hash 只覆盖建筑与非个体状态（A5 基础）。

#include "test_framework.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "base/rng.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/scale_defs.h"
#include "data/tech_defs.h"
#include "tribe/policy.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"
#include "world/map_types.h"
#include "world/region_types.h"
#include "world/world_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using core::HumanId;
using core::ImprovementId;
using core::SettlementId;
using core::TilePos;
using core::TribeId;
using namespace core::tribe;

namespace {

namespace data = core::data;
using core::world::DomainLayout;
using core::world::WorldMap;

// 32x32 测试地图：全部地块的 herb_food 设为同一值，所有地块归 FertilePlains（域 0）。
[[nodiscard]] bool setup_world(
	WorldMap& map,
	DomainLayout& layout,
	uint32_t side,
	float herb_food
) {
	const auto generated = map.generate(side, side, 0x5EED1234ull);
	if (!generated.has_value()) {
		return false;
	}
	for (core::world::MapTile& tile : map.tiles_mutable()) {
		tile.biome = core::world::Biome::Plains;
		tile.herb_food = herb_food;
		tile.meat_food = herb_food;
	}
	map.refresh_after_external_edit();
	layout.reset(side, side);
	return layout.valid();
}

[[nodiscard]] std::vector<HumanId> make_humans(uint16_t count) {
	std::vector<HumanId> humans{};
	humans.reserve(count);
	for (uint16_t index = 0; index < count; ++index) {
		humans.push_back(HumanId::from(static_cast<uint32_t>(index) + 1u));
	}
	return humans;
}

[[nodiscard]] Settlement make_settlement(int32_t x, int32_t y) {
	Settlement settlement{};
	settlement.id = SettlementId::from(1);
	settlement.owner = TribeId::from(1);
	settlement.center = TilePos{.x = x, .y = y};
	return settlement;
}

[[nodiscard]] Tribe make_tribe() {
	Tribe tribe{};
	tribe.id = TribeId::from(1);
	tribe.is_player = true;
	return tribe;
}

void add_improvement(Settlement& settlement, data::Building kind, TilePos pos) {
	settlement.improvements.push_back(TileImprovement{
		.id = ImprovementId::from(static_cast<uint32_t>(settlement.improvements.size()) + 1u),
		.pos = pos,
		.kind = kind,
	});
}

// 把全体人口压到单一通道（用于精确核对单通道产出公式）。
[[nodiscard]] bool allocate(Settlement& settlement, LaborChannel channel, uint16_t count) {
	LaborPolicy policy{};
	for (uint16_t& weight : policy.weights) {
		weight = 0;
	}
	policy.weights[index_of(channel)] = 1000;
	settlement.labor = policy;
	const std::vector<HumanId> humans = make_humans(count);
	const auto assigned = assign_jobs(settlement, humans);
	if (!assigned.has_value()) {
		return false;
	}
	settlement.population = count;
	return true;
}

[[nodiscard]] core::Rng make_rng() noexcept {
	return core::Rng::from_stream(0x1234ABCDull, core::RngStream::Tribe);
}

} // namespace

TEST_CASE(tribe_settlement, stock_helpers) {
	Stock stock{};
	ASSERT_EQ(stock_amount(stock, data::ResourceKind::Grain), 0);
	stock_add(stock, data::ResourceKind::Grain, 10);
	stock_add(stock, data::ResourceKind::Wood, 5);
	ASSERT_EQ(stock_amount(stock, data::ResourceKind::Grain), 10);

	const std::array<data::ResourceAmount, 2> costs = {{
		{.kind = data::ResourceKind::Grain, .amount = 8},
		{.kind = data::ResourceKind::Wood, .amount = 5},
	}};
	ASSERT_TRUE(stock_covers(stock, costs));
	stock_spend(stock, costs);
	ASSERT_EQ(stock_amount(stock, data::ResourceKind::Grain), 2);
	ASSERT_EQ(stock_amount(stock, data::ResourceKind::Wood), 0);
	ASSERT_TRUE(stock_non_negative(stock));

	// 同资源重复条目先累加再判定：库存 8 < 5+5。
	Stock small{};
	stock_add(small, data::ResourceKind::Grain, 8);
	const std::array<data::ResourceAmount, 2> duplicated = {{
		{.kind = data::ResourceKind::Grain, .amount = 5},
		{.kind = data::ResourceKind::Grain, .amount = 5},
	}};
	ASSERT_FALSE(stock_covers(small, duplicated));
	// 未先 covers 直接扣也不允许出现负库存。
	stock_spend(small, duplicated);
	ASSERT_EQ(stock_amount(small, data::ResourceKind::Grain), 0);
	ASSERT_TRUE(stock_non_negative(small));

	// 负数入库夹到 0。
	stock_add(stock, data::ResourceKind::Grain, -100);
	ASSERT_EQ(stock_amount(stock, data::ResourceKind::Grain), 0);
	ASSERT_TRUE(stock_non_negative(stock));
}

TEST_CASE(tribe_settlement, build_queue_era_gate_and_completion) {
	Settlement settlement = make_settlement(10, 10);
	Tribe tribe = make_tribe();

	// 空库存 → InsufficientResource。
	const auto empty = queue_build(settlement, tribe, data::Building::ThatchHut);
	ASSERT_FALSE(empty.has_value());
	ASSERT_TRUE(empty.error() == core::Error::InsufficientResource);

	stock_add(settlement.stock, data::ResourceKind::Grain, 200);
	stock_add(settlement.stock, data::ResourceKind::Wood, 200);
	stock_add(settlement.stock, data::ResourceKind::Stone, 200);

	// 蒙昧纪只能造 1 阶建筑；石砌大祭坛是 2 阶 → PrerequisiteMissing。
	const auto gate = queue_build(settlement, tribe, data::Building::StoneAltar);
	ASSERT_FALSE(gate.has_value());
	ASSERT_TRUE(gate.error() == core::Error::PrerequisiteMissing);

	ASSERT_OK(queue_build(settlement, tribe, data::Building::ThatchHut));
	ASSERT_EQ(settlement.build_queue.size(), 1u);
	// 入队即扣材料：茅草屋 25 木 + 5 石。
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Wood), 175);
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Stone), 195);

	// 点亮任一薪火纪（T2 位）科技后进入薪火纪，2 阶建筑解锁。
	tribe.tech_mask = static_cast<uint64_t>(data::bit_of(data::index_of(data::Tech::BoneCarving)));
	ASSERT_OK(queue_build(settlement, tribe, data::Building::StoneAltar));
	ASSERT_EQ(settlement.build_queue.size(), 2u);

	// 茅草屋 build_days=1：第一个推进日完工，并记入 improvements。
	const auto first = step_build_queue(settlement, 2);
	ASSERT_OK(first);
	ASSERT_TRUE(*first == data::Building::ThatchHut);
	ASSERT_EQ(settlement.improvements.size(), 1u);
	ASSERT_TRUE(settlement.improvements[0].kind == data::Building::ThatchHut);
	ASSERT_TRUE(settlement.improvements[0].pos == settlement.center);

	// 大祭坛 build_days=5、worker_slots=3：一次 4 名劳力只能按 3 工地推进。
	data::Building completed = data::Building::Count;
	for (int day = 0; day < 10 && completed == data::Building::Count; ++day) {
		const auto stepped = step_build_queue(settlement, 4);
		ASSERT_OK(stepped);
		completed = *stepped;
	}
	ASSERT_TRUE(completed == data::Building::StoneAltar);
	ASSERT_EQ(settlement.improvements.size(), 2u);
	// 完工条目在下一次推进时才出队：先验证 completed 标记，再推进一次清空队列。
	ASSERT_EQ(settlement.build_queue.size(), 1u);
	ASSERT_TRUE(settlement.build_queue[0].completed);
	const auto pruned = step_build_queue(settlement, 4);
	ASSERT_OK(pruned);
	ASSERT_TRUE(*pruned == data::Building::Count);
	ASSERT_TRUE(settlement.build_queue.empty());
}

TEST_CASE(tribe_settlement, cancel_build_refunds) {
	Settlement settlement = make_settlement(4, 4);
	Tribe tribe = make_tribe();
	stock_add(settlement.stock, data::ResourceKind::Wood, 100);
	stock_add(settlement.stock, data::ResourceKind::Stone, 100);

	ASSERT_OK(queue_build(settlement, tribe, data::Building::ThatchHut));
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Wood), 75);
	ASSERT_OK(cancel_build(settlement, 0));
	ASSERT_TRUE(settlement.build_queue.empty());
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Wood), 100);
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Stone), 100);

	const auto out_of_range = cancel_build(settlement, 0);
	ASSERT_FALSE(out_of_range.has_value());
	ASSERT_TRUE(out_of_range.error() == core::Error::OutOfBounds);
}

TEST_CASE(tribe_settlement, starter_kit_is_applied) {
	Settlement settlement = make_settlement(20, 20);
	ASSERT_OK(apply_starter_kit(settlement, data::StarterKitId::SmallClanBrief));

	// 小型氏族：图腾柱 + 茅草屋 ×2 + 小型粮窖 = 4 座已建成建筑。
	ASSERT_EQ(settlement.improvements.size(), 4u);
	for (const TileImprovement& improvement : settlement.improvements) {
		ASSERT_TRUE(tile_chebyshev(improvement.pos, settlement.center) == 0);
	}
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Grain), 90);
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Wood), 40);
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Stone), 10);
	ASSERT_EQ(stock_amount(settlement.stock, data::ResourceKind::Ore), 0);

	ASSERT_EQ(settlement_housing(settlement), 8);       // 2 茅草屋 ×4
	ASSERT_EQ(settlement_capacity(settlement), 16); // P1.9：BASE_CAMP_CAPACITY 4 → 8     // 8 + 营地容量 4
	ASSERT_EQ(settlement_prestige_per_day(settlement), 2); // 图腾柱 +2/天

	// 重复应用被拒绝。
	const auto duplicate = apply_starter_kit(settlement, data::StarterKitId::SmallClanBrief);
	ASSERT_FALSE(duplicate.has_value());
	ASSERT_TRUE(duplicate.error() == core::Error::AlreadyExists);

	// 火种流亡者：没有固定建筑，但携带粮食与木料。
	Settlement exiles = make_settlement(6, 6);
	ASSERT_OK(apply_starter_kit(exiles, data::StarterKitId::ExilesFirepit));
	ASSERT_EQ(exiles.improvements.size(), 0u);
	ASSERT_EQ(stock_amount(exiles.stock, data::ResourceKind::Grain), 40);
	ASSERT_EQ(stock_amount(exiles.stock, data::ResourceKind::Wood), 30);
	ASSERT_EQ(settlement_housing(exiles), 0);
	ASSERT_EQ(settlement_capacity(exiles), 8); // P1.9：基础营地容量 4 → 8
	// 无建筑包也靠库存非空识别重复应用，防止资源二次发放。
	const auto exiles_twice = apply_starter_kit(exiles, data::StarterKitId::ExilesFirepit);
	ASSERT_FALSE(exiles_twice.has_value());
	ASSERT_TRUE(exiles_twice.error() == core::Error::AlreadyExists);
	ASSERT_EQ(stock_amount(exiles.stock, data::ResourceKind::Grain), 40);

	Settlement invalid = make_settlement(0, 0);
	const auto bad_kit = apply_starter_kit(invalid, static_cast<data::StarterKitId>(9));
	ASSERT_FALSE(bad_kit.has_value());
	ASSERT_TRUE(bad_kit.error() == core::Error::InvalidArgument);
}

TEST_CASE(tribe_settlement, improvement_placement_and_yield) {
	Settlement settlement = make_settlement(32, 32);
	settlement.territory_radius = 1;
	Tribe tribe = make_tribe();
	stock_add(settlement.stock, data::ResourceKind::Grain, 1000);
	stock_add(settlement.stock, data::ResourceKind::Wood, 1000);
	stock_add(settlement.stock, data::ResourceKind::Stone, 1000);

	ASSERT_TRUE(improvement_available(data::Building::LumberCamp));
	ASSERT_TRUE(improvement_available(data::Building::MeteoriteMine));
	ASSERT_FALSE(improvement_available(data::Building::ThatchHut));

	ASSERT_OK(place_improvement(settlement, tribe, data::Building::LumberCamp, TilePos{.x = 32, .y = 31}));
	ASSERT_EQ(improvement_daily_yield(settlement, data::ResourceKind::Wood), 3);

	const auto duplicate =
		place_improvement(settlement, tribe, data::Building::LumberCamp, TilePos{.x = 32, .y = 31});
	ASSERT_FALSE(duplicate.has_value());
	ASSERT_TRUE(duplicate.error() == core::Error::AlreadyExists);

	const auto outside =
		place_improvement(settlement, tribe, data::Building::LumberCamp, TilePos{.x = 35, .y = 32});
	ASSERT_FALSE(outside.has_value());
	ASSERT_TRUE(outside.error() == core::Error::OutOfBounds);

	const auto not_improvement =
		place_improvement(settlement, tribe, data::Building::ThatchHut, TilePos{.x = 32, .y = 33});
	ASSERT_FALSE(not_improvement.has_value());
	ASSERT_TRUE(not_improvement.error() == core::Error::InvalidArgument);

	// 农田是 2 阶建筑：蒙昧纪拒绝，点出刀耕火种后允许。
	const auto era_gate =
		place_improvement(settlement, tribe, data::Building::Farmland, TilePos{.x = 33, .y = 32});
	ASSERT_FALSE(era_gate.has_value());
	ASSERT_TRUE(era_gate.error() == core::Error::PrerequisiteMissing);
	tribe.tech_mask = static_cast<uint64_t>(data::bit_of(data::index_of(data::Tech::SlashAndBurn)));
	ASSERT_OK(place_improvement(settlement, tribe, data::Building::Farmland, TilePos{.x = 33, .y = 32}));
	ASSERT_EQ(improvement_daily_yield(settlement, data::ResourceKind::Grain), 4);
}

TEST_CASE(tribe_settlement, crowd_blight_reacts_to_population) {
	Settlement settlement{};
	settlement.population = 100;
	settlement.crowd_blight = 0.0f;
	update_crowd_blight(settlement);
	ASSERT_NEAR(settlement.crowd_blight, 1.0f, 0.0001f); // (100-80)/20 = +1/天

	settlement.population = 80;
	settlement.crowd_blight = 10.0f;
	update_crowd_blight(settlement);
	ASSERT_NEAR(settlement.crowd_blight, 9.5f, 0.0001f); // ≤80 每日 -0.5

	settlement.population = 40;
	settlement.crowd_blight = 0.2f;
	update_crowd_blight(settlement);
	ASSERT_NEAR(settlement.crowd_blight, 0.0f, 0.0001f); // 夹到 0

	// 人口长期 >80 时煞气单调上升到上限 100。
	settlement.population = 100;
	settlement.crowd_blight = 0.0f;
	for (int day = 0; day < 200; ++day) {
		update_crowd_blight(settlement);
	}
	ASSERT_NEAR(settlement.crowd_blight, 100.0f, 0.0001f);
}

TEST_CASE(tribe_settlement, prestige_grows_territory) {
	Settlement settlement{};
	settlement.territory_radius = 1;
	settlement.prestige = 0.0f;
	ASSERT_FALSE(grow_territory(settlement).value());

	settlement.prestige = 99.0f;
	ASSERT_FALSE(grow_territory(settlement).value());

	settlement.prestige = 100.0f;
	const auto grown = grow_territory(settlement);
	ASSERT_OK(grown);
	ASSERT_TRUE(*grown);
	ASSERT_EQ(settlement.territory_radius, 2);
	ASSERT_NEAR(settlement.prestige, 0.0f, 0.0001f);

	settlement.territory_radius = MAX_TERRITORY_RADIUS;
	settlement.prestige = 1000.0f;
	ASSERT_FALSE(grow_territory(settlement).value());

	// 每日结算把核心建筑威望累积起来并自动扩张。
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout, 32, 60.0f));
	Settlement running = make_settlement(16, 16);
	running.territory_radius = 1;
	add_improvement(running, data::Building::TotemPole, running.center);
	core::Rng rng = make_rng();
	SettlementContext context{};
	for (int day = 0; day < 49; ++day) {
		(void)step_settlement(running, map, layout, rng, context);
	}
	ASSERT_EQ(running.territory_radius, 1);
	ASSERT_NEAR(running.prestige, 98.0f, 0.001f); // 2 威望/天 × 49
	(void)step_settlement(running, map, layout, rng, context);
	ASSERT_EQ(running.territory_radius, 2);
	ASSERT_NEAR(running.prestige, 0.0f, 0.001f);
}

TEST_CASE(tribe_settlement, daily_production_formulas) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout, 32, 60.0f));
	core::Rng rng = make_rng();
	SettlementContext context{};

	// 采集：域平均 herb_food=60 → 0.6 × 0.6 = 0.36 粮/人日；10 人 = 3.6 → 4。
	Settlement gather = make_settlement(16, 16);
	stock_add(gather.stock, data::ResourceKind::Grain, 1000);
	ASSERT_TRUE(allocate(gather, LaborChannel::Forage, 10));
	const ProductionReport forage = step_settlement(gather, map, layout, rng, context);
	ASSERT_EQ(forage.workers, 10);
	ASSERT_EQ(forage.starving, 0);
	ASSERT_EQ(forage.consumed[static_cast<std::size_t>(data::ResourceKind::Grain)], 10);
	// P1.9/Q14：采集产出现在必须高于 10 人日消耗（基础经济正循环的前提）。
	ASSERT_TRUE(forage.produced[static_cast<std::size_t>(data::ResourceKind::Grain)] > 10);
	ASSERT_EQ(
		stock_amount(gather.stock, data::ResourceKind::Grain),
		1000 - 10 + forage.produced[static_cast<std::size_t>(data::ResourceKind::Grain)]
	);

	// 狩猎：4 名猎人 = 兽材 4 + 粮 0.5×4 = 2。
	Settlement hunt = make_settlement(16, 16);
	stock_add(hunt.stock, data::ResourceKind::Grain, 100);
	ASSERT_TRUE(allocate(hunt, LaborChannel::Hunt, 4));
	const ProductionReport hunted = step_settlement(hunt, map, layout, rng, context);
	ASSERT_EQ(hunted.produced[static_cast<std::size_t>(data::ResourceKind::Grain)], 2);
	ASSERT_EQ(hunted.produced[static_cast<std::size_t>(data::ResourceKind::BeastMaterial)], 4);

	// 饥荒：开日无粮 → starving=10，当日产出 ×0.7（4 → 2.8 → 3），且库存不为负。
	Settlement starving = make_settlement(16, 16);
	ASSERT_TRUE(allocate(starving, LaborChannel::Forage, 10));
	const ProductionReport famine = step_settlement(starving, map, layout, rng, context);
	ASSERT_EQ(famine.starving, 10);
	ASSERT_EQ(famine.consumed[static_cast<std::size_t>(data::ResourceKind::Grain)], 0);
	ASSERT_TRUE(famine.produced[static_cast<std::size_t>(data::ResourceKind::Grain)] > 0);
	ASSERT_TRUE(famine.produced[static_cast<std::size_t>(data::ResourceKind::Grain)] <
				forage.produced[static_cast<std::size_t>(data::ResourceKind::Grain)]);
	ASSERT_TRUE(stock_non_negative(starving.stock));

	// 聚居煞气满值：产出 ×0.7（4 → 3）。
	Settlement blighted = make_settlement(16, 16);
	stock_add(blighted.stock, data::ResourceKind::Grain, 1000);
	blighted.crowd_blight = 100.0f;
	ASSERT_TRUE(allocate(blighted, LaborChannel::Forage, 10));
	const ProductionReport blight = step_settlement(blighted, map, layout, rng, context);
	ASSERT_TRUE(blight.produced[static_cast<std::size_t>(data::ResourceKind::Grain)] <
				forage.produced[static_cast<std::size_t>(data::ResourceKind::Grain)]);
	ASSERT_TRUE(blight.crowd_blight_delta_per_mille <= 0); // 人口 ≤80 时煞气衰减

	// 生产：2 座伐木场（3 木/天 ×2 = 6）+ 6 名生产劳力（+60%）→ 9.6 → 10。
	Settlement logging = make_settlement(16, 16);
	stock_add(logging.stock, data::ResourceKind::Grain, 100);
	add_improvement(logging, data::Building::LumberCamp, logging.center);
	add_improvement(logging, data::Building::LumberCamp, logging.center);
	ASSERT_TRUE(allocate(logging, LaborChannel::Produce, 6));
	const ProductionReport produced = step_settlement(logging, map, layout, rng, context);
	ASSERT_EQ(produced.produced[static_cast<std::size_t>(data::ResourceKind::Wood)], 10);

	// 守卫不产出资源，科研劳力只出文明点数（由 culture_per_day 结算）。
	Settlement guards = make_settlement(16, 16);
	stock_add(guards.stock, data::ResourceKind::Grain, 100);
	ASSERT_TRUE(allocate(guards, LaborChannel::Guard, 5));
	const ProductionReport guarded = step_settlement(guards, map, layout, rng, context);
	for (const int32_t amount : guarded.produced) {
		ASSERT_EQ(amount, 0);
	}
}

TEST_CASE(tribe_settlement, ten_year_economy_never_negative) {
	WorldMap map;
	DomainLayout layout;
	ASSERT_TRUE(setup_world(map, layout, 32, 60.0f));

	Settlement settlement = make_settlement(16, 16);
	settlement.population = 20;
	Tribe tribe = make_tribe();
	ASSERT_OK(apply_starter_kit(settlement, data::StarterKitId::SmallClanBrief));

	// 模拟已经建成的生产建筑：5 农田（20 粮/天）+ 2 伐木场 + 1 采石场。
	for (int count = 0; count < 5; ++count) {
		add_improvement(settlement, data::Building::Farmland, settlement.center);
	}
	add_improvement(settlement, data::Building::LumberCamp, settlement.center);
	add_improvement(settlement, data::Building::LumberCamp, settlement.center);
	add_improvement(settlement, data::Building::Quarry, settlement.center);
	stock_add(settlement.stock, data::ResourceKind::Grain, 200);
	stock_add(settlement.stock, data::ResourceKind::Wood, 200);
	stock_add(settlement.stock, data::ResourceKind::Stone, 200);

	const std::vector<HumanId> humans = make_humans(20);
	ASSERT_OK(assign_jobs(settlement, humans));

	core::Rng rng = make_rng();
	SettlementContext context{};
	uint32_t starvation_days = 0;
	for (uint32_t day = 0; day < 3600; ++day) {
		context.tick = static_cast<core::Tick>(day);
		const ProductionReport report = step_settlement(settlement, map, layout, rng, context);
		if (report.starving > 0) {
			++starvation_days;
		}
		ASSERT_TRUE(stock_non_negative(settlement.stock));
		for (const int32_t amount : report.produced) {
			ASSERT_TRUE(amount >= 0);
		}
		for (const int32_t amount : report.consumed) {
			ASSERT_TRUE(amount >= 0);
		}
		// 人口容量没满就继续造茅草屋，顺带跑通 10 年的建造队列。
		if (settlement.build_queue.empty() && settlement_housing(settlement) < 40) {
			const auto queued = queue_build(settlement, tribe, data::Building::ThatchHut);
			(void)queued;
		}
		const auto built = step_build_queue(settlement, 6);
		(void)built;
		ASSERT_TRUE(stock_non_negative(settlement.stock));
	}

	// 10 年经济结论：不饥荒、粮食正增长、建筑只增不减、领土扩到上限。
	ASSERT_EQ(starvation_days, 0u);
	ASSERT_TRUE(stock_amount(settlement.stock, data::ResourceKind::Grain) > 100);
	ASSERT_TRUE(stock_amount(settlement.stock, data::ResourceKind::Wood) > 0);
	ASSERT_TRUE(settlement.territory_radius == MAX_TERRITORY_RADIUS);
	ASSERT_TRUE(settlement_housing(settlement) >= 40);
	ASSERT_TRUE(settlement.improvements.size() >= 20u); // 4 初始 + 8 生产 + ≥8 茅屋
	ASSERT_TRUE(settlement.build_queue.size() <= 1u);

	// 饥荒长跑：零粮起步 + 40 人全员采集时长期吃不饱，但库存永远不为负
	// （饿死/减员判定属于 agent 层，tribe 只结算饥荒日产出扣减与 starving 计数）。
	Settlement famine = make_settlement(16, 16);
	// 40 人全部站岗（不产粮）→ 长期饥荒成立，同时库存永不为负。
	ASSERT_TRUE(allocate(famine, LaborChannel::Guard, 40));
	for (uint32_t day = 0; day < 3600; ++day) {
		context.tick = static_cast<core::Tick>(day);
		const ProductionReport report = step_settlement(famine, map, layout, rng, context);
		ASSERT_TRUE(report.starving > 0);
		ASSERT_TRUE(stock_non_negative(famine.stock));
	}
	ASSERT_TRUE(stock_amount(famine.stock, data::ResourceKind::Grain) >= 0);
}

TEST_CASE(tribe_settlement, building_hash_ignores_individual_state) {
	std::array<Settlement, 2> settlements = {{make_settlement(10, 10), make_settlement(20, 20)}};
	settlements[0].id = SettlementId::from(1);
	settlements[1].id = SettlementId::from(2);
	ASSERT_OK(apply_starter_kit(settlements[0], data::StarterKitId::SmallClanBrief));
	ASSERT_OK(apply_starter_kit(settlements[1], data::StarterKitId::MediumTribeBrief));

	const uint64_t baseline = building_hash(settlements);

	// 只改个体状态：jobs（HumanId → 通道）与人口计数不进入建筑哈希（A5）。
	settlements[0].jobs.push_back(JobAssignment{
		.human = HumanId::from(99),
		.channel = LaborChannel::Forage,
	});
	settlements[1].population = 42;
	ASSERT_EQ(building_hash(settlements), baseline);

	// 改库存必须改变哈希。
	stock_add(settlements[0].stock, data::ResourceKind::Grain, 1);
	const uint64_t after_stock = building_hash(settlements);
	ASSERT_NE(after_stock, baseline);

	// 改建筑/改良必须改变哈希。
	add_improvement(settlements[0], data::Building::ThatchHut, settlements[0].center);
	ASSERT_NE(building_hash(settlements), after_stock);

	// settlement_static_hash 对单个聚落同样只看非个体状态。
	Settlement probe = make_settlement(30, 30);
	ASSERT_OK(apply_starter_kit(probe, data::StarterKitId::SmallClanBrief));
	const uint64_t probe_before = settlement_static_hash(probe);
	probe.jobs.push_back(JobAssignment{.human = HumanId::from(7), .channel = LaborChannel::Hunt});
	probe.population = 77;
	ASSERT_EQ(settlement_static_hash(probe), probe_before);
	stock_add(probe.stock, data::ResourceKind::Stone, 3);
	ASSERT_NE(settlement_static_hash(probe), probe_before);
}
