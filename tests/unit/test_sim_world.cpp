// P1.7 出口门：WorldSim 门面（A6 确定性 + 集成回归）。
//
// 覆盖：
//   1) create 校验（人口/域越界）；
//   2) 开局结构（玩家聚落 1 座 + 邻族聚落、初始人口、初始兽群、邻族 2~3）；
//   3) 100 tick 存活（人口 > 0、库存非负、tick 正确）；
//   4) 同 seed 同指令序列 → 每 25 tick state_hash 逐位一致（A6 轻量版）；
//   5) 指令序列不影响确定性；
//   6) 全部可提交指令的 ack 与 CommandAccepted/CommandRejected 事件；
//   7) state_hash 随时间变化；
//   8) snapshot 结构自洽（consistent() / tile_count）；
//   9) 事件日志每 tick 清空；
//  10) 5 域 × 2 难度 × 128² × 30 天冒烟（A1 轻量版）；
//  11) 2000 tick 内聚灵 ≥ 10 次（A4 聚灵频次轻量版）；
//  12) 先遣队组建 → 行军 → 抵达 → SettleVanguard → 聚落 +1；
//  13) 天罚只命中个体（A5 轻量版：非目标个体 hp / 建筑数量不变）。

#include "test_framework.h"

#include "base/error.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/domain_defs.h"
#include "data/scale_defs.h"
#include "data/tech_defs.h"
#include "sim/commands.h"
#include "sim/events.h"
#include "sim/snapshot.h"
#include "sim/start_config.h"
#include "sim/world_sim.h"
#include "tribe/policy.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"
#include "tribe/vanguard.h"
#include "world/map_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace {

namespace data = core::data;
namespace tribe = core::tribe;
namespace sim = core::sim;
namespace world = core::world;

using core::HumanId;
using core::SettlementId;
using core::TilePos;
using core::TribeId;
using core::VanguardId;
using core::sim::WorldSim;

inline constexpr uint32_t FAST_MAP_SIDE = 96;

[[nodiscard]] sim::StartConfig make_config(
	data::Domain domain,
	data::Scale scale,
	uint64_t seed,
	uint32_t side = FAST_MAP_SIDE
) {
	sim::StartConfig config = sim::make_start_config(domain, scale, seed);
	config.width = side;
	config.height = side;
	return config;
}

[[nodiscard]] bool create_sim(const sim::StartConfig& config, WorldSim& out) {
	auto created = WorldSim::create(config);
	if (!created.has_value()) {
		return false;
	}
	out = std::move(*created);
	return true;
}

[[nodiscard]] SettlementId player_capital_id(const WorldSim& world) {
	for (const tribe::Settlement& settlement : world.settlements()) {
		if (settlement.is_capital && settlement.owner == TribeId::from(1u)) {
			return settlement.id;
		}
	}
	return SettlementId{};
}

[[nodiscard]] const tribe::Settlement* player_capital(const WorldSim& world) {
	const SettlementId id = player_capital_id(world);
	if (!id.valid()) {
		return nullptr;
	}
	for (const tribe::Settlement& settlement : world.settlements()) {
		if (settlement.id == id) {
			return &settlement;
		}
	}
	return nullptr;
}

// 公开头只暴露只读视图；测试需要注入资源/科技时通过 const_cast 写回真实非 const
// 对象（m_settlements 元素本身不是 const，span<const T> 只是只读视图，const_cast
// 去掉的是视图的 const 而不是对象的 const，属于合法用法）。
[[nodiscard]] tribe::Settlement* mutable_player_capital(WorldSim& world) {
	const std::span<const tribe::Settlement> view = world.settlements();
	for (std::size_t index = 0; index < view.size(); ++index) {
		if (view[index].is_capital && view[index].owner == TribeId::from(1u)) {
			return const_cast<tribe::Settlement*>(&view[index]);
		}
	}
	return nullptr;
}

[[nodiscard]] tribe::Tribe* mutable_player_tribe(WorldSim& world) {
	const std::span<const tribe::Tribe> view = world.tribes();
	for (std::size_t index = 0; index < view.size(); ++index) {
		if (view[index].is_player) {
			return const_cast<tribe::Tribe*>(&view[index]);
		}
	}
	return nullptr;
}

[[nodiscard]] uint32_t count_player_humans(const WorldSim& world) {
	uint32_t count = 0;
	for (const core::agent::Human& human : world.humans()) {
		if (human.alive && human.tribe == TribeId::from(1u)) {
			++count;
		}
	}
	return count;
}

[[nodiscard]] const core::agent::Human* find_human_by_id(const WorldSim& world, HumanId id) {
	for (const core::agent::Human& human : world.humans()) {
		if (human.id == id) {
			return &human;
		}
	}
	return nullptr;
}

// 玩家出生点相邻的四方向第一块陆地（先遣队一日可达，避开行军遭遇）。
[[nodiscard]] bool pick_adjacent_land(const WorldSim& world, TilePos& target) {
	const world::WorldMap& map = world.map();
	const TilePos spawn = world.player_spawn();
	for (const TilePos& delta : core::TILE_CARDINALS) {
		const TilePos candidate = core::tile_add(spawn, delta);
		if (!core::tile_in_bounds(
				candidate,
				static_cast<int32_t>(map.width()),
				static_cast<int32_t>(map.height())
			)) {
			continue;
		}
		if (map.tile_at(candidate.x, candidate.y).biome == world::Biome::Water) {
			continue;
		}
		target = candidate;
		return true;
	}
	return false;
}

[[nodiscard]] uint64_t tech_bit(data::Tech tech) noexcept {
	return static_cast<uint64_t>(data::bit_of(data::index_of(tech)));
}

} // namespace

TEST_CASE(sim_world, create_rejects_invalid_config) {
	sim::StartConfig config = make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0x1001ull);

	// 人口越界（小型氏族 12..15）。
	config.population = 2;
	auto created = WorldSim::create(config);
	ASSERT_FALSE(created.has_value());
	ASSERT_TRUE(created.error() == core::Error::InvalidArgument);

	config.population = 99;
	created = WorldSim::create(config);
	ASSERT_FALSE(created.has_value());
	ASSERT_TRUE(created.error() == core::Error::InvalidArgument);

	// 域越界。
	config.population = 13;
	config.domain = static_cast<data::Domain>(9);
	created = WorldSim::create(config);
	ASSERT_FALSE(created.has_value());
	ASSERT_TRUE(created.error() == core::Error::InvalidArgument);

	// 地图尺寸越界。
	config.domain = data::Domain::FertilePlains;
	config.width = 32;
	created = WorldSim::create(config);
	ASSERT_FALSE(created.has_value());

	// 合法配置仍可创建。
	config.width = FAST_MAP_SIDE;
	created = WorldSim::create(config);
	ASSERT_TRUE(created.has_value());

	// 火种流亡者（3~5 人 + 气运返还）同样可创建。
	sim::StartConfig exiles = make_config(data::Domain::FertilePlains, data::Scale::EmberExiles, 0x1002ull);
	exiles.population = 4;
	created = WorldSim::create(exiles);
	ASSERT_TRUE(created.has_value());
	ASSERT_TRUE(created->start_config().population == 4u);
}

TEST_CASE(sim_world, create_builds_player_settlement_and_people) {
	const sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0x2002ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	ASSERT_EQ(world.tick(), 0);
	ASSERT_TRUE(world.player_domain() == data::Domain::FertilePlains);
	ASSERT_TRUE(world.player_spawn() != TilePos{});

	// 部落：玩家 1 + 邻族 2~3。
	ASSERT_TRUE(world.tribes().size() >= 3u);
	ASSERT_TRUE(world.tribes().size() <= 4u);
	const std::size_t neighbor_count = world.tribes().size() - 1u;

	// 聚落：玩家主城 1 座 + 每个邻族 1 座。
	ASSERT_EQ(world.settlements().size(), 1u + neighbor_count);
	uint32_t capitals = 0;
	uint32_t player_settlements = 0;
	for (const tribe::Settlement& settlement : world.settlements()) {
		if (settlement.is_capital) {
			++capitals;
		}
		if (settlement.owner == TribeId::from(1u)) {
			++player_settlements;
		}
	}
	ASSERT_EQ(capitals, static_cast<uint32_t>(1u + neighbor_count));
	ASSERT_EQ(player_settlements, 1u);

	const tribe::Settlement* capital = player_capital(world);
	ASSERT_TRUE(capital != nullptr);
	ASSERT_EQ(capital->population, config.population);
	ASSERT_TRUE(capital->territory_radius >= 1u);
	ASSERT_TRUE(tribe::stock_non_negative(capital->stock));
	ASSERT_FALSE(capital->jobs.empty());
	ASSERT_FALSE(capital->improvements.empty());

	// 初始人口 == config.population（玩家部落），初始兽群 > 0。
	ASSERT_EQ(count_player_humans(world), static_cast<uint32_t>(config.population));
	ASSERT_TRUE(world.stats().beasts > 0u);
	ASSERT_EQ(world.stats().settlements, static_cast<uint32_t>(world.settlements().size()));
	ASSERT_EQ(world.stats().humans, static_cast<uint32_t>(world.humans().size()));

	// 每个初始族人都活着、有血脉、hp == human_stats(human).max_hp。
	for (const core::agent::Human& human : world.humans()) {
		ASSERT_TRUE(human.alive);
		ASSERT_TRUE(human.bloodline_slots[0] == data::domain_def(world.player_domain()).innate_bloodline ||
					human.tribe != TribeId::from(1u));
		ASSERT_EQ(human.hp, core::agent::human_stats(human).max_hp);
	}
}

TEST_CASE(sim_world, step_100_ticks_keeps_world_alive) {
	const sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0x3003ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	world.step(100);
	ASSERT_EQ(world.tick(), 100);
	ASSERT_TRUE(world.stats().humans > 0u);
	ASSERT_TRUE(world.stats().beasts > 0u);
	for (const tribe::Settlement& settlement : world.settlements()) {
		ASSERT_TRUE(tribe::stock_non_negative(settlement.stock));
	}
	// 世界不会冻结：地图仍然可用，聚灵调度指针前移。
	ASSERT_EQ(world.map().width(), FAST_MAP_SIDE);
	ASSERT_TRUE(world.heaven().next_surge_tick > 0);
}

TEST_CASE(sim_world, determinism_same_seed_same_hash) {
	const sim::StartConfig config =
		make_config(data::Domain::VerdantForest, data::Scale::SmallClan, 0x4004ull);
	auto created_a = WorldSim::create(config);
	auto created_b = WorldSim::create(config);
	ASSERT_TRUE(created_a.has_value());
	ASSERT_TRUE(created_b.has_value());
	WorldSim world_a = std::move(*created_a);
	WorldSim world_b = std::move(*created_b);

	ASSERT_EQ(world_a.state_hash(), world_b.state_hash());
	for (int checkpoint = 0; checkpoint < 8; ++checkpoint) {
		world_a.step(25);
		world_b.step(25);
		ASSERT_EQ(world_a.tick(), world_b.tick());
		ASSERT_EQ(world_a.state_hash(), world_b.state_hash());
	}
	ASSERT_EQ(world_a.tick(), 200);
}

TEST_CASE(sim_world, determinism_with_commands) {
	const sim::StartConfig config =
		make_config(data::Domain::GreatMarsh, data::Scale::SmallClan, 0x5005ull);
	auto created_a = WorldSim::create(config);
	auto created_b = WorldSim::create(config);
	ASSERT_TRUE(created_a.has_value());
	ASSERT_TRUE(created_b.has_value());
	WorldSim world_a = std::move(*created_a);
	WorldSim world_b = std::move(*created_b);

	const SettlementId capital = player_capital_id(world_a);
	ASSERT_TRUE(capital.valid());

	const sim::Command commands[] = {
		sim::Command{sim::SetFocusCmd{.focus = data::DevFocus::Crafting}},
		sim::Command{sim::SetLaborPolicyCmd{
			.settlement = capital,
			.weights = {10, 40, 20, 20, 10},
		}},
		sim::Command{sim::QueueBuildCmd{
			.settlement = capital,
			.building = data::Building::ThatchHut,
		}},
		sim::Command{sim::SetResearchCmd{.tech = data::Tech::FlintKnapping}},
		sim::Command{sim::CancelBuildCmd{.settlement = capital, .index = 3}},
	};
	for (const sim::Command& command : commands) {
		const auto ack_a = world_a.submit(command);
		const auto ack_b = world_b.submit(command);
		ASSERT_EQ(ack_a.has_value(), ack_b.has_value());
		if (ack_a.has_value()) {
			ASSERT_TRUE(ack_a->accepted == ack_b->accepted);
			ASSERT_EQ(ack_a->entity.kind, ack_b->entity.kind);
			ASSERT_EQ(ack_a->entity.index, ack_b->entity.index);
		} else {
			ASSERT_TRUE(ack_a.error() == ack_b.error());
		}
	}

	for (int checkpoint = 0; checkpoint < 3; ++checkpoint) {
		world_a.step(20);
		world_b.step(20);
		ASSERT_EQ(world_a.state_hash(), world_b.state_hash());
	}
}

TEST_CASE(sim_world, submit_commands_are_acknowledged) {
	const sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0x6006ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());

	// SetFocus：成功。
	{
		const auto ack = world.submit(sim::Command{sim::SetFocusCmd{.focus = data::DevFocus::Martial}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
		ASSERT_TRUE(ack->entity.kind == core::EntityKind::Tribe);
		ASSERT_TRUE(world.events().has(sim::EventKind::CommandAccepted));
		const tribe::Tribe* player = nullptr;
		for (const tribe::Tribe& item : world.tribes()) {
			if (item.is_player) {
				player = &item;
			}
		}
		ASSERT_TRUE(player != nullptr);
		ASSERT_TRUE(player->focus == data::DevFocus::Martial);
	}

	// QueueBuild：主城库存够造一座茅草屋 → 成功。
	{
		const auto ack = world.submit(sim::Command{sim::QueueBuildCmd{
			.settlement = capital,
			.building = data::Building::ThatchHut,
		}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
	}

	// CancelBuild：取消刚入队的茅草屋（下标 0）→ 成功，队列清空。
	{
		const auto ack = world.submit(sim::Command{sim::CancelBuildCmd{
			.settlement = capital,
			.index = 0,
		}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
		const tribe::Settlement* settlement = player_capital(world);
		ASSERT_TRUE(settlement != nullptr);
		ASSERT_TRUE(settlement->build_queue.empty());
	}

	// SetResearch：T1 无前置 → 成功。
	{
		const auto ack = world.submit(sim::Command{sim::SetResearchCmd{.tech = data::Tech::FlintKnapping}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
	}

	// SetGovernor：合法枚举 → 成功。
	{
		const auto ack = world.submit(sim::Command{sim::SetGovernorCmd{
			.settlement = capital,
			.mode = static_cast<uint8_t>(tribe::GovernorMode::Delegated),
			.order = static_cast<uint8_t>(tribe::GovernorOrder::MaxGrain),
		}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
	}

	// 非法取消（下标越界）→ 错误 + CommandRejected 事件。
	{
		const auto ack = world.submit(sim::Command{sim::CancelBuildCmd{
			.settlement = capital,
			.index = 99,
		}});
		ASSERT_FALSE(ack.has_value());
		ASSERT_TRUE(world.events().has(sim::EventKind::CommandRejected));
	}

	// SetLaborPolicy：合法权重 → 成功并写回聚落政令。
	{
		const auto ack = world.submit(sim::Command{sim::SetLaborPolicyCmd{
			.settlement = capital,
			.weights = {20, 30, 20, 20, 10},
		}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
		const tribe::Settlement* settlement = player_capital(world);
		ASSERT_TRUE(settlement != nullptr);
		ASSERT_EQ(settlement->labor.weight(tribe::LaborChannel::Produce), 30u);
	}

	// 全零劳力政令 → InvalidArgument。
	{
		const auto ack = world.submit(sim::Command{sim::SetLaborPolicyCmd{
			.settlement = capital,
			.weights = {0, 0, 0, 0, 0},
		}});
		ASSERT_FALSE(ack.has_value());
		ASSERT_TRUE(ack.error() == sim::CmdError::InvalidArgument);
	}

	// 未知聚落 → NotFound。
	{
		const auto ack = world.submit(sim::Command{sim::QueueBuildCmd{
			.settlement = SettlementId::from(999),
			.building = data::Building::ThatchHut,
		}});
		ASSERT_FALSE(ack.has_value());
		ASSERT_TRUE(ack.error() == sim::CmdError::NotFound);
	}

	// StartHunt：挑一只活兽 + 3 名族人，Phase 1 立即走抽象结算并产出 HuntResolved。
	{
		core::BeastId target{};
		for (const core::agent::Beast& beast : world.beasts()) {
			if (beast.alive) {
				target = beast.id;
				break;
			}
		}
		ASSERT_TRUE(target.valid());
		std::array<HumanId, 5> members{};
		uint8_t member_count = 0;
		for (const core::agent::Human& human : world.humans()) {
			if (human.alive && human.tribe == TribeId::from(1u) && member_count < 3u) {
				members[member_count] = human.id;
				++member_count;
			}
		}
		ASSERT_EQ(member_count, 3);
		const auto ack = world.submit(sim::Command{sim::StartHuntCmd{
			.origin = capital,
			.target = target,
			.members = members,
			.member_count = member_count,
			.auto_resolve = true,
		}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
		ASSERT_TRUE(world.events().has(sim::EventKind::HuntResolved));
	}
}

TEST_CASE(sim_world, state_hash_changes_over_time) {
	const sim::StartConfig config =
		make_config(data::Domain::SpiritVein, data::Scale::SmallClan, 0x7007ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	const uint64_t initial_hash = world.state_hash();
	world.step(10);
	ASSERT_NE(initial_hash, world.state_hash());
	world.step(10);
	ASSERT_NE(world.state_hash(), initial_hash);
}

TEST_CASE(sim_world, snapshot_is_consistent) {
	const sim::StartConfig config =
		make_config(data::Domain::BlightWaste, data::Scale::SmallClan, 0x8008ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	world.step(5);

	const sim::Snapshot snapshot = world.snapshot();
	ASSERT_TRUE(snapshot.consistent());
	const std::size_t expected_tiles =
		static_cast<std::size_t>(config.width) * static_cast<std::size_t>(config.height);
	ASSERT_EQ(snapshot.tile_count(), expected_tiles);
	ASSERT_EQ(snapshot.biome.size(), expected_tiles);
	ASSERT_EQ(snapshot.domain.size(), expected_tiles);
	ASSERT_EQ(snapshot.qi.size(), expected_tiles);
	ASSERT_EQ(snapshot.blight.size(), expected_tiles);
	ASSERT_EQ(snapshot.width, config.width);
	ASSERT_EQ(snapshot.height, config.height);

	uint32_t alive_humans = 0;
	for (const core::agent::Human& human : world.humans()) {
		if (human.alive) {
			++alive_humans;
		}
	}
	ASSERT_EQ(snapshot.human_id.size(), static_cast<std::size_t>(alive_humans));
	ASSERT_EQ(snapshot.settlement_id.size(), world.settlements().size());
	ASSERT_EQ(snapshot.tribe_id.size(), world.tribes().size());
	uint32_t alive_beasts = 0;
	for (const core::agent::Beast& beast : world.beasts()) {
		if (beast.alive) {
			++alive_beasts;
		}
	}
	ASSERT_EQ(snapshot.beast_id.size(), static_cast<std::size_t>(alive_beasts));
}

TEST_CASE(sim_world, events_are_cleared_each_tick) {
	const sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0x9009ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());

	// 指令事件先进日志，随后 step(1) 在 tick 开头清空。
	ASSERT_TRUE(world.submit(sim::Command{sim::SetFocusCmd{.focus = data::DevFocus::Farming}}).has_value());
	ASSERT_TRUE(world.events().has(sim::EventKind::CommandAccepted));

	world.step(1);
	ASSERT_FALSE(world.events().has(sim::EventKind::CommandAccepted));
	for (const sim::Event& event : world.events().events()) {
		ASSERT_EQ(event.tick, world.tick() - 1);
	}

	world.step(1);
	ASSERT_FALSE(world.events().has(sim::EventKind::CommandAccepted));
	for (const sim::Event& event : world.events().events()) {
		ASSERT_EQ(event.tick, world.tick() - 1);
	}

	// 再提交一条：只应看到本次指令的事件，不会累积历史。
	ASSERT_TRUE(world.submit(sim::Command{sim::SetResearchCmd{.tech = data::Tech::FlintKnapping}}).has_value());
	ASSERT_EQ(world.events().count(sim::EventKind::CommandAccepted), 1u);
}

TEST_CASE(sim_world, five_domains_x_two_difficulties_survive_30_days) {
	const data::Difficulty difficulties[] = {data::Difficulty::Comfort, data::Difficulty::Primordial};
	uint32_t seed = 0xA100u;
	for (std::size_t domain_index = 0; domain_index < static_cast<std::size_t>(data::Domain::Count);
		 ++domain_index) {
		for (const data::Difficulty difficulty : difficulties) {
			sim::StartConfig config = make_config(
				static_cast<data::Domain>(domain_index),
				data::Scale::SmallClan,
				seed,
				128
			);
			config.difficulty = difficulty;
			++seed;

			WorldSim world;
			ASSERT_TRUE(create_sim(config, world));
			world.step(30);
			ASSERT_EQ(world.tick(), 30);
			ASSERT_TRUE(count_player_humans(world) > 0u);
			for (const tribe::Settlement& settlement : world.settlements()) {
				ASSERT_TRUE(tribe::stock_non_negative(settlement.stock));
			}
		}
	}
}

TEST_CASE(sim_world, tribulation_and_surge_occur_in_100_years) {
	// 2000 tick ≈ 5.5 年（设计基线 100 年太长，这里按 P1.7 出口门的轻量口径）。
	const sim::StartConfig config =
		make_config(data::Domain::SpiritVein, data::Scale::SmallClan, 0xB00Bull, 64);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	uint32_t warned = 0;
	uint32_t burst = 0;
	uint32_t faded = 0;
	for (int tick_index = 0; tick_index < 2000; ++tick_index) {
		world.step(1);
		warned += world.events().count(sim::EventKind::QiSurgeWarned);
		burst += world.events().count(sim::EventKind::QiSurgeBurst);
		faded += world.events().count(sim::EventKind::QiSurgeFaded);
	}
	ASSERT_TRUE(warned >= 10u);
	ASSERT_TRUE(burst >= 10u);
	ASSERT_TRUE(faded >= 1u);
	ASSERT_TRUE(world.stats().surges >= 10u);
}

TEST_CASE(sim_world, vanguard_form_and_settle_flow) {
	sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0xC00Cull);
	config.population = 15; // 先遣队组建门槛：主城人口 ≥ 15
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());

	// 注入资源与交通科技（公开头只有只读视图；见 mutable_player_capital 说明）。
	tribe::Settlement* capital_mut = mutable_player_capital(world);
	ASSERT_TRUE(capital_mut != nullptr);
	tribe::stock_add(capital_mut->stock, data::ResourceKind::Grain, 800);
	tribe::stock_add(capital_mut->stock, data::ResourceKind::Wood, 500);
	tribe::stock_add(capital_mut->stock, data::ResourceKind::Stone, 300);
	tribe::Tribe* player_mut = mutable_player_tribe(world);
	ASSERT_TRUE(player_mut != nullptr);
	player_mut->tech_mask |= tech_bit(data::Tech::Wheelbarrow);

	// 目标：出生点相邻的陆地（一日可达，抵达判定发生在遭遇掷骰之前）。
	TilePos target{};
	ASSERT_TRUE(pick_adjacent_land(world, target));

	// Improve：在领土内（半径 1）的另一块陆地直接落一座农田（Phase 1 的改良入口）。
	{
		TilePos improvement_pos{};
		bool picked = false;
		for (const TilePos& delta : core::TILE_CARDINALS) {
			const TilePos candidate = core::tile_add(world.player_spawn(), delta);
			if (candidate == target) {
				continue;
			}
			if (world.map().tile_at(candidate.x, candidate.y).biome == world::Biome::Water) {
				continue;
			}
			improvement_pos = candidate;
			picked = true;
			break;
		}
		ASSERT_TRUE(picked);
		const std::size_t improvements_before = capital_mut->improvements.size();
		const auto ack = world.submit(sim::Command{sim::ImproveCmd{
			.settlement = capital,
			.kind = data::Building::Farmland,
			.pos = improvement_pos,
		}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
		ASSERT_EQ(capital_mut->improvements.size(), improvements_before + 1u);
	}

	std::array<HumanId, 5> members{};
	uint8_t member_count = 0;
	for (const core::agent::Human& human : world.humans()) {
		if (human.alive && human.tribe == TribeId::from(1u) && member_count < 3u) {
			members[member_count] = human.id;
			++member_count;
		}
	}
	ASSERT_EQ(member_count, 3);

	const std::size_t settlements_before = world.settlements().size();
	const auto formed = world.submit(sim::Command{sim::FormVanguardCmd{
		.origin = capital,
		.target = target,
		.members = members,
		.member_count = member_count,
	}});
	ASSERT_TRUE(formed.has_value());
	ASSERT_TRUE(formed->accepted);
	ASSERT_TRUE(formed->entity.kind == core::EntityKind::Vanguard);
	ASSERT_EQ(world.vanguards().size(), 1u);
	const VanguardId vanguard_id = world.vanguards()[0].id;
	ASSERT_TRUE(world.events().has(sim::EventKind::VanguardFormed));

	// MoveVanguard：改到同一目标 → 成功（不改行军时长，仅验证指令通路）。
	{
		const auto ack = world.submit(sim::Command{sim::MoveVanguardCmd{
			.vanguard = vanguard_id,
			.target = target,
		}});
		ASSERT_TRUE(ack.has_value());
		ASSERT_TRUE(ack->accepted);
		ASSERT_TRUE(world.vanguards()[0].target == target);
	}

	// 行军直到抵达（相邻格 → 1 tick）。
	bool arrived = false;
	for (int day = 0; day < 10; ++day) {
		world.step(1);
		if (!world.vanguards().empty() && world.vanguards()[0].arrived) {
			arrived = true;
			break;
		}
	}
	ASSERT_TRUE(arrived);
	ASSERT_TRUE(world.vanguards()[0].alive);
	ASSERT_TRUE(world.events().has(sim::EventKind::VanguardArrived));

	// 定居：新聚落 +1，幸存成员迁入。
	const auto settled = world.submit(sim::Command{sim::SettleVanguardCmd{.vanguard = vanguard_id}});
	ASSERT_TRUE(settled.has_value());
	ASSERT_TRUE(settled->accepted);
	ASSERT_TRUE(settled->entity.kind == core::EntityKind::Settlement);
	ASSERT_EQ(world.settlements().size(), settlements_before + 1u);
	ASSERT_TRUE(world.events().has(sim::EventKind::VanguardSettled));

	const SettlementId founded_id = SettlementId::from(settled->entity.index);
	const tribe::Settlement* founded = nullptr;
	for (const tribe::Settlement& settlement : world.settlements()) {
		if (settlement.id == founded_id) {
			founded = &settlement;
		}
	}
	ASSERT_TRUE(founded != nullptr);
	ASSERT_EQ(founded->owner, TribeId::from(1u));
	ASSERT_EQ(founded->population, 3u);
	ASSERT_TRUE(founded->center == target);
	ASSERT_TRUE(tribe::stock_non_negative(founded->stock));

	for (uint8_t index = 0; index < member_count; ++index) {
		const core::agent::Human* human = find_human_by_id(world, members[index]);
		ASSERT_TRUE(human != nullptr);
		ASSERT_TRUE(human->alive);
		ASSERT_TRUE(human->settlement == founded_id);
		ASSERT_TRUE(human->pos == target);
	}

	// TransferResource：未解锁【驿道商路】→ PrerequisiteMissing；解锁后 all-or-nothing。
	{
		const tribe::Settlement* capital_view = player_capital(world);
		ASSERT_TRUE(capital_view != nullptr);
		const int32_t capital_grain_before =
			tribe::stock_amount(capital_view->stock, data::ResourceKind::Grain);
		const int32_t founded_grain_before =
			tribe::stock_amount(founded->stock, data::ResourceKind::Grain);

		const auto locked = world.submit(sim::Command{sim::TransferResourceCmd{
			.from = capital,
			.to = founded_id,
			.kind = data::ResourceKind::Grain,
			.amount = 10,
		}});
		ASSERT_FALSE(locked.has_value());
		ASSERT_TRUE(locked.error() == sim::CmdError::PrerequisiteMissing);

		player_mut->tech_mask |= tech_bit(data::Tech::PostRoads);
		const auto moved = world.submit(sim::Command{sim::TransferResourceCmd{
			.from = capital,
			.to = founded_id,
			.kind = data::ResourceKind::Grain,
			.amount = 10,
		}});
		ASSERT_TRUE(moved.has_value());
		ASSERT_TRUE(moved->accepted);
		ASSERT_EQ(
			tribe::stock_amount(capital_view->stock, data::ResourceKind::Grain),
			capital_grain_before - 10
		);
		ASSERT_EQ(
			tribe::stock_amount(founded->stock, data::ResourceKind::Grain),
			founded_grain_before + 10
		);
	}
}

TEST_CASE(sim_world, state_hash_detects_injected_perturbations) {
	// P1.7 出口门「state_hash 覆盖完备性」：逐字段注入扰动后哈希必变。
	// 公开头只有只读视图，测试通过 const_cast 改真实非 const 对象（见上文说明）。
	const sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0xE00Eull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	// 地图 qi。
	uint64_t before = world.state_hash();
	{
		const std::span<const world::MapTile> tiles = world.map().tiles();
		ASSERT_FALSE(tiles.empty());
		world::MapTile* tile = const_cast<world::MapTile*>(&tiles[0]);
		tile->qi += 1.0f;
	}
	ASSERT_NE(before, world.state_hash());

	// 地图 biome。
	before = world.state_hash();
	{
		const std::span<const world::MapTile> tiles = world.map().tiles();
		world::MapTile* tile = const_cast<world::MapTile*>(&tiles[1]);
		tile->biome = tile->biome == world::Biome::Plains ? world::Biome::Forest : world::Biome::Plains;
	}
	ASSERT_NE(before, world.state_hash());

	// 五域归属。
	before = world.state_hash();
	{
		world::DomainLayout* layout = const_cast<world::DomainLayout*>(&world.layout());
		const TilePos pos{.x = 0, .y = 0};
		const data::Domain current = layout->domain_at(pos);
		const data::Domain flipped =
			current == data::Domain::FertilePlains ? data::Domain::GreatMarsh : data::Domain::FertilePlains;
		layout->set_domain_at(pos, flipped);
	}
	ASSERT_NE(before, world.state_hash());

	// 人类 hp。
	before = world.state_hash();
	{
		const std::span<const core::agent::Human> humans = world.humans();
		ASSERT_FALSE(humans.empty());
		core::agent::Human* human = const_cast<core::agent::Human*>(&humans[0]);
		human->hp = human->hp + 1;
	}
	ASSERT_NE(before, world.state_hash());

	// 异兽 hp。
	before = world.state_hash();
	{
		bool found = false;
		for (const core::agent::Beast& beast : world.beasts()) {
			if (!beast.alive) {
				continue;
			}
			core::agent::Beast* mutable_beast = const_cast<core::agent::Beast*>(&beast);
			mutable_beast->hp = mutable_beast->hp > 1u ? mutable_beast->hp - 1u : 2u;
			found = true;
			break;
		}
		ASSERT_TRUE(found);
	}
	ASSERT_NE(before, world.state_hash());

	// 聚落库存。
	before = world.state_hash();
	{
		tribe::Settlement* capital = mutable_player_capital(world);
		ASSERT_TRUE(capital != nullptr);
		tribe::stock_add(capital->stock, data::ResourceKind::Wood, 1);
	}
	ASSERT_NE(before, world.state_hash());

	// 部落科技掩码。
	before = world.state_hash();
	{
		tribe::Tribe* player = mutable_player_tribe(world);
		ASSERT_TRUE(player != nullptr);
		player->tech_mask |= tech_bit(data::Tech::FlintKnapping);
	}
	ASSERT_NE(before, world.state_hash());

	// 天道调度指针。
	before = world.state_hash();
	{
		core::heaven::HeavenState* state = const_cast<core::heaven::HeavenState*>(&world.heaven());
		state->next_surge_tick += 1;
	}
	ASSERT_NE(before, world.state_hash());
}

TEST_CASE(sim_world, tribulation_strikes_individuals_only) {
	// A5 轻量版：天罚落雷只改变目标个体 hp/属性，同聚落其他个体 hp 与建筑数量不变。
	sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0xD00Dull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	// 补粮：避免测试窗口内出现饥荒死亡干扰「非目标个体不变」的断言。
	tribe::Settlement* capital_mut = mutable_player_capital(world);
	ASSERT_TRUE(capital_mut != nullptr);
	tribe::stock_add(capital_mut->stock, data::ResourceKind::Grain, 2000);
	const std::size_t improvements_before = capital_mut->improvements.size();

	// 构造一个「任一六维 ≥ 80」的渡劫候选人（三九；血脉 < 80 避免六九）。
	const std::span<const core::agent::Human> humans_view = world.humans();
	core::agent::Human* target = nullptr;
	HumanId target_id{};
	for (std::size_t index = 0; index < humans_view.size(); ++index) {
		if (humans_view[index].alive && humans_view[index].tribe == TribeId::from(1u)) {
			target = const_cast<core::agent::Human*>(&humans_view[index]);
			target_id = humans_view[index].id;
			break;
		}
	}
	ASSERT_TRUE(target != nullptr);
	target->attrs.values[static_cast<std::size_t>(data::Attr::Str)] = 90;
	target->attrs.values[static_cast<std::size_t>(data::Attr::Con)] = 60;
	target->attrs.values[static_cast<std::size_t>(data::Attr::Agi)] = 50;
	target->attrs.values[static_cast<std::size_t>(data::Attr::Spi)] = 50;
	target->attrs.values[static_cast<std::size_t>(data::Attr::Int)] = 50;
	target->attrs.values[static_cast<std::size_t>(data::Attr::Bld)] = 50;
	target->hp = core::agent::human_stats(*target).max_hp;

	// 记录同聚落非目标个体的 hp（邻族聚落会饥荒死亡，不参与 A5 断言）。
	const SettlementId capital_id = player_capital_id(world);
	std::vector<HumanId> other_ids{};
	std::vector<int32_t> other_hp{};
	for (const core::agent::Human& human : humans_view) {
		if (!human.alive || human.id == target_id) {
			continue;
		}
		if (human.tribe != TribeId::from(1u) || human.settlement != capital_id) {
			continue;
		}
		other_ids.push_back(human.id);
		other_hp.push_back(human.hp);
	}
	ASSERT_FALSE(other_ids.empty());

	bool begun = false;
	bool prepared = false;
	bool struck = false;
	bool resolved = false;
	for (int tick_index = 0; tick_index < 60; ++tick_index) {
		world.step(1);
		if (!begun && world.events().has(sim::EventKind::TribulationBegun)) {
			begun = true;
			ASSERT_FALSE(world.heaven().tribulations.empty());
			const core::TribulationId tribulation_id = world.heaven().tribulations[0].id;
			const auto ack = world.submit(sim::Command{sim::PrepareTribulationCmd{
				.tribulation = tribulation_id,
				.response = static_cast<uint8_t>(core::heaven::TribulationResponse::GearSwapped),
			}});
			ASSERT_TRUE(ack.has_value());
			ASSERT_TRUE(ack->accepted);
			prepared = true;
		}
		for (const sim::Event& event : world.events().events()) {
			if (event.kind == sim::EventKind::TribulationStruck) {
				ASSERT_EQ(event.primary, core::EntityRef::human(target_id));
				ASSERT_TRUE(event.value > 0);
				struck = true;
			}
		}
		if (world.events().has(sim::EventKind::TribulationResolved)) {
			resolved = true;
			break;
		}
	}
	ASSERT_TRUE(begun);
	ASSERT_TRUE(prepared);
	ASSERT_TRUE(struck);
	ASSERT_TRUE(resolved);

	const core::agent::Human* resolved_target = find_human_by_id(world, target_id);
	ASSERT_TRUE(resolved_target != nullptr);
	ASSERT_TRUE(resolved_target->alive);
	// 成功 → 全属性 ×1.3（90 → 117）；失败（安居/标准）→ ×0.8（90 → 72）。
	const int16_t strength = resolved_target->attrs.values[static_cast<std::size_t>(data::Attr::Str)];
	ASSERT_TRUE(strength == 117 || strength == 72);

	// 非目标个体 hp 完全不变。
	for (std::size_t index = 0; index < other_ids.size(); ++index) {
		const core::agent::Human* human = find_human_by_id(world, other_ids[index]);
		ASSERT_TRUE(human != nullptr);
		ASSERT_EQ(human->hp, other_hp[index]);
	}
	// 建筑数量不变（天罚只作用于个体，A5 硬约束）。
	ASSERT_EQ(capital_mut->improvements.size(), improvements_before);
}

TEST_CASE(sim_world, generation_traits_and_faith_evolve) {
	const sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0xFA17ull);
	WorldSim world_a;
	WorldSim world_b;
	ASSERT_TRUE(create_sim(config, world_a));
	ASSERT_TRUE(create_sim(config, world_b));

	for (const core::agent::Human& human : world_a.humans()) {
		ASSERT_EQ(human.generation, 1u);
	}
	ASSERT_EQ(world_a.stats().max_generation, 1u);
	ASSERT_EQ(world_a.stats().faith_total, 0.0f);

	// 推进 30 年（10,800 ticks）以产生多代繁衍与香火累积。
	world_a.step(360u * 30u);
	world_b.step(360u * 30u);

	ASSERT_EQ(world_a.state_hash(), world_b.state_hash());
	const sim::SimStats st = world_a.stats();
	ASSERT_TRUE(st.max_generation >= 2u);
	ASSERT_TRUE(st.faith_total > 0.0f);
	ASSERT_TRUE(!world_a.tribes().empty());
	ASSERT_TRUE(world_a.tribes()[0].faith_pool > 0.0f);
	ASSERT_TRUE(world_a.tribes()[0].totem_id > 0u);
}

TEST_CASE(sim_world, state_hash_detects_generation_traits_faith) {
	const sim::StartConfig config =
		make_config(data::Domain::FertilePlains, data::Scale::SmallClan, 0xCA75ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));

	uint64_t before = world.state_hash();
	{
		const std::span<const core::agent::Human> humans = world.humans();
		ASSERT_FALSE(humans.empty());
		auto* mutable_human = const_cast<core::agent::Human*>(&humans[0]);
		mutable_human->generation = 3u;
	}
	ASSERT_NE(before, world.state_hash());

	before = world.state_hash();
	{
		const std::span<const core::agent::Human> humans = world.humans();
		auto* mutable_human = const_cast<core::agent::Human*>(&humans[0]);
		mutable_human->traits |= core::agent::HumanTrait::LONGEVITY;
	}
	ASSERT_NE(before, world.state_hash());

	before = world.state_hash();
	{
		const std::span<const tribe::Tribe> tribes = world.tribes();
		ASSERT_FALSE(tribes.empty());
		auto* mutable_tribe = const_cast<tribe::Tribe*>(&tribes[0]);
		mutable_tribe->faith_pool += 12.5f;
	}
	ASSERT_NE(before, world.state_hash());
}
