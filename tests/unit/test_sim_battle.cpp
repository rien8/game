// P2.8 自动战斗 + 世界回写单测（12 条）：
//   flag 开关 / start hunt 走战棋 / 逐位确定性 / 安居·标准重伤不死 / 洪荒永久死亡 /
//   战利品入库存 / 首杀 previous_kills / 部位破坏掩码进掉落上下文 / 玩家兽袭走战棋 /
//   AI 邻族兽袭仍抽象 / 事件字段良构 / 单场耗时预算。
//
// 全部用例都通过 WorldSim::create(StartConfig{tactical_battles = ...}) 构造真实世界，
// 再用 sim/battle_hook.h 的桥接入口（或指令总线）驱动战棋；弱化 / 强化个体一律经
// detail::mutable_humans / mutable_beasts（WorldSim 冻结头下的可写视图），
// 与 tests/unit/test_sim_world.cpp 的注入手法一致。断言全部是整数逐位比较。

#include "test_framework.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <print>
#include <span>

#include "agent/attributes.h"
#include "agent/beast.h"
#include "agent/human.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/defs_common.h"
#include "data/difficulty_defs.h"
#include "data/scale_defs.h"
#include "data/species_defs.h"
#include "sim/battle_hook.h"
#include "sim/commands.h"
#include "sim/events.h"
#include "sim/start_config.h"
#include "sim/world_sim.h"
#include "tribe/loot_flow.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"

namespace {

namespace agent = core::agent;
namespace data = core::data;
namespace sim = core::sim;
namespace tribe = core::tribe;

using core::BeastId;
using core::HumanId;
using core::SettlementId;
using core::TilePos;
using core::TribeId;
using core::sim::HuntBridgeResult;
using core::sim::HuntLootTrace;
using core::sim::WorldSim;

inline constexpr uint32_t FAST_MAP_SIDE = 96;
inline constexpr uint8_t FIGHTER_CAPACITY = 8;

[[nodiscard]] sim::StartConfig make_config(
	data::Difficulty difficulty,
	bool tactical_battles,
	uint64_t seed
) {
	sim::StartConfig config =
		sim::make_start_config(data::Domain::FertilePlains, data::Scale::SmallClan, seed);
	config.width = FAST_MAP_SIDE;
	config.height = FAST_MAP_SIDE;
	config.difficulty = difficulty;
	config.tactical_battles = tactical_battles;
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
	const TribeId player = world.tribes().empty() ? TribeId{} : world.tribes().front().id;
	for (const tribe::Settlement& settlement : world.settlements()) {
		if (settlement.is_capital && settlement.owner == player) {
			return settlement.id;
		}
	}
	return SettlementId{};
}

[[nodiscard]] const tribe::Settlement* capital_view(const WorldSim& world, SettlementId id) {
	for (const tribe::Settlement& settlement : world.settlements()) {
		if (settlement.id == id) {
			return &settlement;
		}
	}
	return nullptr;
}

[[nodiscard]] agent::Beast* mutable_beast(WorldSim& world, BeastId id) {
	for (agent::Beast& beast : sim::detail::mutable_beasts(world)) {
		if (beast.id == id) {
			return &beast;
		}
	}
	return nullptr;
}

[[nodiscard]] uint32_t alive_beast_count(const WorldSim& world) {
	uint32_t alive = 0;
	for (const agent::Beast& beast : world.beasts()) {
		if (beast.alive) {
			++alive;
		}
	}
	return alive;
}

[[nodiscard]] std::array<BeastId, FIGHTER_CAPACITY> first_alive_beasts(
	const WorldSim& world,
	uint8_t& out_count
) {
	std::array<BeastId, FIGHTER_CAPACITY> ids{};
	out_count = 0;
	for (const agent::Beast& beast : world.beasts()) {
		if (!beast.alive) {
			continue;
		}
		if (out_count >= FIGHTER_CAPACITY) {
			break;
		}
		ids[out_count] = beast.id;
		++out_count;
	}
	return ids;
}

// 把目标兽改成指定物种 + 指定血量（用强敌 / 一击必杀两种极端制造可控战局）。
void configure_beast(WorldSim& world, BeastId id, data::Species species, uint32_t hp) {
	agent::Beast* beast = mutable_beast(world, id);
	if (beast == nullptr) {
		return;
	}
	beast->species = species;
	beast->hp = hp;
	beast->hp_max = hp;
	beast->alive = true;
	beast->kills = 0;
}

// 战棋桥接的玩家选取口径（战力降序，同分 id 升序，前 8）：单测复刻以断言回写对象。
[[nodiscard]] std::array<HumanId, FIGHTER_CAPACITY> expected_fighters(
	WorldSim& world,
	SettlementId settlement,
	uint8_t& out_count
) {
	struct Pick {
		HumanId id{};
		int32_t power{0};
	};
	std::array<Pick, FIGHTER_CAPACITY> picks{};
	out_count = 0;
	for (const agent::Human& human : sim::detail::mutable_humans(world)) {
		if (!human.alive || human.settlement != settlement) {
			continue;
		}
		const int32_t power = agent::human_stats(human).power;
		std::size_t position = 0;
		while (position < out_count) {
			const Pick& other = picks[position];
			const bool before = other.power < power
								|| (other.power == power && human.id.raw() < other.id.raw());
			if (before) {
				break;
			}
			++position;
		}
		if (position >= FIGHTER_CAPACITY) {
			continue;
		}
		const std::size_t last = out_count < FIGHTER_CAPACITY
									 ? static_cast<std::size_t>(out_count)
									 : FIGHTER_CAPACITY - 1;
		for (std::size_t index = last; index > position; --index) {
			picks[index] = picks[index - 1];
		}
		picks[position] = Pick{.id = human.id, .power = power};
		if (out_count < FIGHTER_CAPACITY) {
			++out_count;
		}
	}
	std::array<HumanId, FIGHTER_CAPACITY> ids{};
	for (uint8_t index = 0; index < out_count; ++index) {
		ids[index] = picks[index].id;
	}
	return ids;
}

[[nodiscard]] agent::Human* mutable_human(WorldSim& world, HumanId id) {
	for (agent::Human& human : sim::detail::mutable_humans(world)) {
		if (human.id == id) {
			return &human;
		}
	}
	return nullptr;
}

[[nodiscard]] const agent::Human* human_view(const WorldSim& world, HumanId id) {
	for (const agent::Human& human : world.humans()) {
		if (human.id == id) {
			return &human;
		}
	}
	return nullptr;
}

void set_all_attrs(agent::Human& human, int16_t value) {
	for (int16_t& attr : human.attrs.values) {
		attr = value;
	}
}

void weaken_capital(WorldSim& world, SettlementId settlement) {
	for (agent::Human& human : sim::detail::mutable_humans(world)) {
		if (!human.alive || human.settlement != settlement) {
			continue;
		}
		set_all_attrs(human, 1);
		human.health = agent::HealthState::Healthy;
		human.injury_days = 0;
		human.hp = agent::human_stats(human).max_hp;
	}
}

void buff_capital(WorldSim& world, SettlementId settlement) {
	for (agent::Human& human : sim::detail::mutable_humans(world)) {
		if (!human.alive || human.settlement != settlement) {
			continue;
		}
		human.attrs.values[static_cast<std::size_t>(data::Attr::Str)] = 3000;
		human.attrs.values[static_cast<std::size_t>(data::Attr::Con)] = 1000;
		human.attrs.values[static_cast<std::size_t>(data::Attr::Agi)] = 200;
		human.attrs.values[static_cast<std::size_t>(data::Attr::Spi)] = 100;
		human.hp = agent::human_stats(human).max_hp;
	}
}

[[nodiscard]] int32_t beast_material(const WorldSim& world, SettlementId settlement) {
	const tribe::Settlement* view = capital_view(world, settlement);
	return view == nullptr ? 0 : view->stock.get(data::ResourceKind::BeastMaterial);
}

[[nodiscard]] bool has_event(
	const WorldSim& world,
	sim::EventKind kind,
	SettlementId settlement
) {
	for (const sim::Event& event : world.events().events()) {
		if (event.kind == kind && event.settlement == settlement) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] uint32_t count_events(const WorldSim& world, sim::EventKind kind) {
	uint32_t total = 0;
	for (const sim::Event& event : world.events().events()) {
		if (event.kind == kind) {
			++total;
		}
	}
	return total;
}

[[nodiscard]] bool same_bridge_result(const HuntBridgeResult& lhs, const HuntBridgeResult& rhs) {
	if (lhs.resolved != rhs.resolved || lhs.player_won != rhs.player_won
		|| lhs.turns != rhs.turns || lhs.enemy_killed != rhs.enemy_killed
		|| lhs.player_wounded != rhs.player_wounded || lhs.player_dead != rhs.player_dead
		|| lhs.loot_amount != rhs.loot_amount || lhs.part_break_mask != rhs.part_break_mask
		|| lhs.battle_hash != rhs.battle_hash
		|| lhs.killed_species_count != rhs.killed_species_count
		|| lhs.contribution_count != rhs.contribution_count) {
		return false;
	}
	for (std::size_t index = 0; index < lhs.killed_species.size(); ++index) {
		if (static_cast<uint8_t>(lhs.killed_species[index])
			!= static_cast<uint8_t>(rhs.killed_species[index])) {
			return false;
		}
	}
	for (std::size_t index = 0; index < lhs.contribution_damage.size(); ++index) {
		if (lhs.contribution_damage[index] != rhs.contribution_damage[index]) {
			return false;
		}
	}
	return true;
}

} // namespace

// 1) flag=false：StartHunt 仍走抽象结算（只有 HuntResolved，没有战棋专属 CombatResolved）。
TEST_CASE(sim_battle, tactical_battles_off_keeps_abstract_path) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, false, 0x2801ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	ASSERT_FALSE(world.start_config().tactical_battles);

	uint8_t beast_count = 0;
	const std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count > 0);

	std::array<HumanId, 5> members{};
	uint8_t member_count = 0;
	for (const agent::Human& human : world.humans()) {
		if (human.alive && human.settlement == capital && member_count < members.size()) {
			members[member_count] = human.id;
			++member_count;
		}
	}
	ASSERT_EQ(member_count, 5);
	const auto ack = world.submit(sim::Command{sim::StartHuntCmd{
		.origin = capital,
		.target = beasts[0],
		.members = members,
		.member_count = member_count,
		.auto_resolve = true,
	}});
	ASSERT_TRUE(ack.has_value());
	ASSERT_TRUE(ack->accepted);
	// 抽象路径：HuntResolved 在；战棋桥接专属的 CombatResolved 不在。
	ASSERT_TRUE(world.events().has(sim::EventKind::HuntResolved));
	ASSERT_FALSE(world.events().has(sim::EventKind::CombatResolved));
}

// 2) flag=true：StartHunt 真的跑了一场战棋（resolved / 双事件 / 异兽减少）。
TEST_CASE(sim_battle, start_hunt_tactical_runs_battle) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x2802ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	ASSERT_TRUE(world.start_config().tactical_battles);

	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count >= 2);
	// 一击必杀目标：保证桥接一场内分出胜负。
	configure_beast(world, beasts[0], data::Species::Zheng, 1);
	const std::array<BeastId, 1> direct_targets{beasts[0]};
	const HuntBridgeResult direct = sim::run_hunt_battle(
		world,
		capital,
		std::span<const BeastId>{direct_targets},
		0x2802u
	);
	ASSERT_TRUE(direct.resolved);
	ASSERT_TRUE(direct.player_won);
	ASSERT_EQ(direct.enemy_killed, 1u);
	ASSERT_TRUE(direct.battle_hash != 0u);
	ASSERT_TRUE(has_event(world, sim::EventKind::CombatResolved, capital));
	ASSERT_TRUE(has_event(world, sim::EventKind::HuntResolved, capital));

	// 指令总线同样走战棋：第二个目标 + 3 名族人（members 仍做合法性校验）。
	const uint32_t alive_before = alive_beast_count(world);
	configure_beast(world, beasts[1], data::Species::GuDiao, 1);
	std::array<HumanId, 5> members{};
	uint8_t member_count = 0;
	for (const agent::Human& human : world.humans()) {
		if (human.alive && human.settlement == capital && member_count < members.size()) {
			members[member_count] = human.id;
			++member_count;
		}
	}
	ASSERT_EQ(member_count, 5);
	const auto ack = world.submit(sim::Command{sim::StartHuntCmd{
		.origin = capital,
		.target = beasts[1],
		.members = members,
		.member_count = member_count,
		.auto_resolve = true,
	}});
	ASSERT_TRUE(ack.has_value());
	ASSERT_TRUE(ack->accepted);
	ASSERT_TRUE(world.events().has(sim::EventKind::CombatResolved));
	ASSERT_TRUE(world.events().has(sim::EventKind::HuntResolved));
	ASSERT_TRUE(alive_beast_count(world) < alive_before);
}

// 3) 确定性：同 seed 同世界状态两次桥接 → battle_hash / 战果逐位一致，世界哈希一致。
TEST_CASE(sim_battle, tactical_battle_deterministic) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x2803ull);
	WorldSim first_world;
	WorldSim second_world;
	ASSERT_TRUE(create_sim(config, first_world));
	ASSERT_TRUE(create_sim(config, second_world));
	ASSERT_EQ(first_world.state_hash(), second_world.state_hash());
	const SettlementId capital = player_capital_id(first_world);
	ASSERT_TRUE(capital.valid());
	ASSERT_TRUE(capital == player_capital_id(second_world));

	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(first_world, beast_count);
	ASSERT_TRUE(beast_count >= 2);
	configure_beast(first_world, beasts[0], data::Species::Zheng, 1);
	configure_beast(second_world, beasts[0], data::Species::Zheng, 1);
	configure_beast(first_world, beasts[1], data::Species::YongHe, 1);
	configure_beast(second_world, beasts[1], data::Species::YongHe, 1);
	// 目标血量改动必须两边一致，否则世界哈希本来就不同。
	ASSERT_EQ(first_world.state_hash(), second_world.state_hash());

	const std::array<BeastId, 2> targets{beasts[0], beasts[1]};
	const HuntBridgeResult lhs = sim::run_hunt_battle(
		first_world,
		capital,
		std::span<const BeastId>{targets},
		0x9E37ull
	);
	const HuntBridgeResult rhs = sim::run_hunt_battle(
		second_world,
		capital,
		std::span<const BeastId>{targets},
		0x9E37ull
	);
	ASSERT_TRUE(lhs.resolved);
	ASSERT_TRUE(rhs.resolved);
	ASSERT_TRUE(same_bridge_result(lhs, rhs));
	ASSERT_TRUE(lhs.battle_hash != 0u);
	ASSERT_TRUE(lhs.turns >= 1u);
	ASSERT_EQ(first_world.state_hash(), second_world.state_hash());
	ASSERT_EQ(first_world.events().size(), second_world.events().size());
}

// 4) 安居 / 标准：玩家战棋 hp==0 → 重伤 30 天（alive 仍 true、不永久死）。
TEST_CASE(sim_battle, wounded_not_dead_on_comfort_and_standard) {
	const std::array<data::Difficulty, 2> difficulties{
		data::Difficulty::Comfort,
		data::Difficulty::Standard,
	};
	for (const data::Difficulty difficulty : difficulties) {
		sim::StartConfig config = make_config(difficulty, true, 0x2804ull);
		WorldSim world;
		ASSERT_TRUE(create_sim(config, world));
		const SettlementId capital = player_capital_id(world);
		ASSERT_TRUE(capital.valid());

		// 族人全属性 1（hp 47）vs 两只 5000 hp 妖王：必败且玩家不会击杀敌人。
		weaken_capital(world, capital);
		uint8_t beast_count = 0;
		std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
		ASSERT_TRUE(beast_count >= 2);
		configure_beast(world, beasts[0], data::Species::QiongQi, 5000);
		configure_beast(world, beasts[1], data::Species::QiongQi, 5000);
		const std::array<BeastId, 2> targets{beasts[0], beasts[1]};

		uint8_t expected_count = 0;
		const std::array<HumanId, FIGHTER_CAPACITY> fighters =
			expected_fighters(world, capital, expected_count);
		ASSERT_TRUE(expected_count > 0);
		const HuntBridgeResult result = sim::run_hunt_battle(
			world,
			capital,
			std::span<const BeastId>{targets},
			0x2804u
		);
		ASSERT_TRUE(result.resolved);
		ASSERT_FALSE(result.player_won);
		ASSERT_EQ(result.player_dead, 0u);
		ASSERT_EQ(result.player_wounded, expected_count);
		ASSERT_FALSE(world.events().has(sim::EventKind::Death));
		ASSERT_TRUE(world.events().has(sim::EventKind::Injured));
		for (uint8_t index = 0; index < expected_count; ++index) {
			const agent::Human* human = human_view(world, fighters[index]);
			ASSERT_TRUE(human != nullptr);
			ASSERT_TRUE(human->alive);
			ASSERT_TRUE(human->health == agent::HealthState::Wounded);
			ASSERT_EQ(human->injury_days, 30u);
			ASSERT_TRUE(human->hp >= 1);
		}
		// 伤病恢复：step 一天后 injury_days 递减（4f 战棋伤病恢复段）。
		world.step(1);
		for (uint8_t index = 0; index < expected_count; ++index) {
			const agent::Human* human = human_view(world, fighters[index]);
			ASSERT_TRUE(human != nullptr);
			if (human->alive) {
				ASSERT_TRUE(human->injury_days <= 29u);
			}
		}
	}
}

// 5) 洪荒：战棋倒地 → 永久死亡（Death 事件 + player_dead > 0 + alive=false）。
TEST_CASE(sim_battle, primordial_battle_can_permadeath) {
	sim::StartConfig config = make_config(data::Difficulty::Primordial, true, 0x2804ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	weaken_capital(world, capital);
	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count >= 2);
	configure_beast(world, beasts[0], data::Species::QiongQi, 5000);
	configure_beast(world, beasts[1], data::Species::QiongQi, 5000);
	const std::array<BeastId, 2> targets{beasts[0], beasts[1]};

	uint8_t expected_count = 0;
	const std::array<HumanId, FIGHTER_CAPACITY> fighters =
		expected_fighters(world, capital, expected_count);
	ASSERT_TRUE(expected_count > 0);
	const uint16_t population_before = capital_view(world, capital)->population;
	const HuntBridgeResult result = sim::run_hunt_battle(
		world,
		capital,
		std::span<const BeastId>{targets},
		0x2805u
	);
	ASSERT_TRUE(result.resolved);
	ASSERT_TRUE(result.player_dead > 0u);
	ASSERT_TRUE(world.events().has(sim::EventKind::Death));
	ASSERT_EQ(count_events(world, sim::EventKind::Death), result.player_dead);

	uint32_t dead_fighters = 0;
	for (uint8_t index = 0; index < expected_count; ++index) {
		const agent::Human* human = human_view(world, fighters[index]);
		ASSERT_TRUE(human != nullptr);
		if (!human->alive) {
			ASSERT_EQ(human->hp, 0);
			++dead_fighters;
		}
	}
	ASSERT_EQ(dead_fighters, result.player_dead);
	// 永久死亡回写聚落人口（kill 口径一致）。
	const uint16_t population_after = capital_view(world, capital)->population;
	ASSERT_EQ(
		static_cast<uint32_t>(population_before - population_after),
		result.player_dead
	);
}

// 6) 战利品：击杀后聚落 BeastMaterial 库存增加，增量 == result.loot_amount。
TEST_CASE(sim_battle, loot_goes_to_settlement_stock) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x2806ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count > 0);
	configure_beast(world, beasts[0], data::Species::Zheng, 1);
	const int32_t stock_before = beast_material(world, capital);
	const std::array<BeastId, 1> targets{beasts[0]};
	const HuntBridgeResult result = sim::run_hunt_battle(
		world,
		capital,
		std::span<const BeastId>{targets},
		0x2806u
	);
	ASSERT_TRUE(result.resolved);
	ASSERT_TRUE(result.player_won);
	ASSERT_EQ(result.enemy_killed, 1u);
	ASSERT_TRUE(result.loot_amount > 0u);
	ASSERT_EQ(result.killed_species_count, 1u);
	ASSERT_TRUE(result.killed_species[0] == data::Species::Zheng);
	const int32_t stock_after = beast_material(world, capital);
	ASSERT_TRUE(stock_after > stock_before);
	ASSERT_EQ(
		static_cast<uint32_t>(stock_after - stock_before),
		result.loot_amount
	);
	ASSERT_TRUE(has_event(world, sim::EventKind::HuntResolved, capital));
}

// 7) 首杀加成：同一场战斗击杀两只同种异兽 → previous_kills 依次 0 / 1
//    （首杀 1500‰，第二次 1000‰），且掉落总量与库存增量一致。
TEST_CASE(sim_battle, first_kill_bonus_applies) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x2807ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count >= 2);
	configure_beast(world, beasts[0], data::Species::Bo, 1);
	configure_beast(world, beasts[1], data::Species::Bo, 1);
	const std::array<BeastId, 2> targets{beasts[0], beasts[1]};
	const int32_t stock_before = beast_material(world, capital);
	const HuntBridgeResult result = sim::run_hunt_battle(
		world,
		capital,
		std::span<const BeastId>{targets},
		0x2807u
	);
	ASSERT_TRUE(result.resolved);
	ASSERT_TRUE(result.player_won);
	ASSERT_EQ(result.enemy_killed, 2u);
	ASSERT_EQ(result.killed_species_count, 2u);
	const HuntLootTrace& trace = sim::last_hunt_loot_trace();
	ASSERT_EQ(trace.count, 2u);
	ASSERT_TRUE(trace.records[0].species == data::Species::Bo);
	ASSERT_TRUE(trace.records[1].species == data::Species::Bo);
	ASSERT_EQ(trace.records[0].previous_kills, 0u); // 同场首杀 → 1500‰
	ASSERT_EQ(trace.records[1].previous_kills, 1u); // 第二只 → 1000‰
	ASSERT_EQ(tribe::first_kill_loot_mul(trace.records[0].previous_kills), 1500);
	ASSERT_EQ(tribe::first_kill_loot_mul(trace.records[1].previous_kills), 1000);
	ASSERT_TRUE(trace.records[0].amount > 0u);
	ASSERT_TRUE(trace.records[1].amount > 0u);
	ASSERT_EQ(
		result.loot_amount,
		trace.records[0].amount + trace.records[1].amount
	);
	const int32_t stock_after = beast_material(world, capital);
	ASSERT_EQ(static_cast<uint32_t>(stock_after - stock_before), result.loot_amount);
}

// 8) 部位破坏掩码进掉落上下文：妖王战 mask 非 0，且与战棋结果 / 掉落记录一致。
TEST_CASE(sim_battle, part_break_mask_reaches_loot_context) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x2808ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	// 把族人强化到「一击 2000+ 伤害」：满足部位破坏阈值（妖王部位 hp 的 250‰）。
	buff_capital(world, capital);
	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count > 0);
	configure_beast(world, beasts[0], data::Species::QiongQi, 2000);
	const std::array<BeastId, 1> targets{beasts[0]};
	const HuntBridgeResult result = sim::run_hunt_battle(
		world,
		capital,
		std::span<const BeastId>{targets},
		0x2808u
	);
	ASSERT_TRUE(result.resolved);
	ASSERT_TRUE(result.player_won);
	ASSERT_EQ(result.enemy_killed, 1u);
	ASSERT_TRUE(result.part_break_mask != 0u);
	// 穷奇体型 3 → 3 个部位，掩码只允许低 3 位。
	ASSERT_TRUE((result.part_break_mask & ~0x7u) == 0u);
	const HuntLootTrace& trace = sim::last_hunt_loot_trace();
	ASSERT_EQ(trace.count, 1u);
	ASSERT_TRUE(trace.records[0].species == data::Species::QiongQi);
	ASSERT_EQ(trace.records[0].part_break_mask, result.part_break_mask);
	ASSERT_TRUE(has_event(world, sim::EventKind::HuntResolved, capital));
}

// 9) 玩家聚落被兽袭 → 兽袭结算走战棋（同一 tick 出现 HuntResolved，仅桥接会发）。
TEST_CASE(sim_battle, raid_resolution_uses_tactics_for_player_settlement) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x2809ull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const TribeId player = world.tribes().front().id;
	bool found = false;
	SettlementId raided{};
	for (uint32_t day = 0; day < 180 && !found; ++day) {
		world.step(1);
		for (const sim::Event& event : world.events().events()) {
			if (event.kind != sim::EventKind::BeastRaid) {
				continue;
			}
			if (event.tribe == player && event.settlement.valid()) {
				found = true;
				raided = event.settlement;
				break;
			}
		}
	}
	ASSERT_TRUE(found);
	ASSERT_TRUE(has_event(world, sim::EventKind::CombatResolved, raided));
	ASSERT_TRUE(has_event(world, sim::EventKind::HuntResolved, raided));
}

// 10) AI 邻族被兽袭 → 仍走抽象结算（没有桥接专属的 HuntResolved）。
TEST_CASE(sim_battle, neighbour_raids_stay_abstract) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x280Aull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const TribeId player = world.tribes().front().id;
	bool found = false;
	SettlementId raided{};
	for (uint32_t day = 0; day < 180 && !found; ++day) {
		world.step(1);
		for (const sim::Event& event : world.events().events()) {
			if (event.kind != sim::EventKind::BeastRaid) {
				continue;
			}
			if (event.tribe != player && event.settlement.valid()) {
				found = true;
				raided = event.settlement;
				break;
			}
		}
	}
	ASSERT_TRUE(found);
	ASSERT_TRUE(has_event(world, sim::EventKind::CombatResolved, raided));
	ASSERT_FALSE(has_event(world, sim::EventKind::HuntResolved, raided));
}

// 11) 事件良构：kind / tick / pos / tribe / settlement 合法，聚合事件落在聚落中心。
TEST_CASE(sim_battle, battle_events_are_well_formed) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x280Bull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	const tribe::Settlement* capital_before = capital_view(world, capital);
	ASSERT_TRUE(capital_before != nullptr);
	const TilePos center = capital_before->center;
	const TribeId owner = capital_before->owner;
	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count >= 2);
	configure_beast(world, beasts[0], data::Species::Zheng, 1);
	configure_beast(world, beasts[1], data::Species::GuDiao, 1);
	const std::array<BeastId, 2> targets{beasts[0], beasts[1]};
	const HuntBridgeResult result = sim::run_hunt_battle(
		world,
		capital,
		std::span<const BeastId>{targets},
		0x280Bu
	);
	ASSERT_TRUE(result.resolved);
	ASSERT_TRUE(world.events().size() > 0u);

	uint32_t combat_events = 0;
	uint32_t hunt_events = 0;
	uint32_t slain_events = 0;
	for (const sim::Event& event : world.events().events()) {
		ASSERT_TRUE(core::tile_in_bounds(
			event.pos,
			static_cast<int32_t>(world.map().width()),
			static_cast<int32_t>(world.map().height())
		));
		switch (event.kind) {
			case sim::EventKind::CombatResolved:
				++combat_events;
				ASSERT_EQ(event.tick, world.tick());
				ASSERT_TRUE(event.settlement == capital);
				ASSERT_TRUE(event.tribe == owner);
				ASSERT_TRUE(event.pos == center);
				ASSERT_TRUE(event.primary.kind == core::EntityKind::Settlement);
				ASSERT_TRUE(event.value >= 0);
				break;
			case sim::EventKind::HuntResolved:
				++hunt_events;
				ASSERT_EQ(event.tick, world.tick());
				ASSERT_TRUE(event.settlement == capital);
				ASSERT_TRUE(event.tribe == owner);
				ASSERT_TRUE(event.pos == center);
				ASSERT_TRUE(event.primary.kind == core::EntityKind::Settlement);
				ASSERT_EQ(event.value, static_cast<int32_t>(result.loot_amount));
				break;
			case sim::EventKind::BeastSlain:
				++slain_events;
				ASSERT_TRUE(event.primary.kind == core::EntityKind::Beast);
				ASSERT_TRUE(event.primary.index != 0u);
				break;
			case sim::EventKind::Injured:
			case sim::EventKind::Death:
				ASSERT_EQ(event.tick, world.tick());
				ASSERT_TRUE(event.primary.kind == core::EntityKind::Human);
				ASSERT_TRUE(event.settlement == capital);
				ASSERT_TRUE(event.tribe == owner);
				break;
			default:
				break;
		}
	}
	ASSERT_EQ(combat_events, 1u);
	ASSERT_EQ(hunt_events, 1u);
	ASSERT_EQ(slain_events, result.enemy_killed);
}

// 12) 单场耗时预算：8v8 debug 口径 ≤ 500 ms（release 目标 ≤ 30 ms，见汇报）。
TEST_CASE(sim_battle, tactical_battle_time_budget) {
	sim::StartConfig config = make_config(data::Difficulty::Standard, true, 0x280Cull);
	WorldSim world;
	ASSERT_TRUE(create_sim(config, world));
	const SettlementId capital = player_capital_id(world);
	ASSERT_TRUE(capital.valid());
	uint8_t beast_count = 0;
	std::array<BeastId, FIGHTER_CAPACITY> beasts = first_alive_beasts(world, beast_count);
	ASSERT_TRUE(beast_count >= 8);
	std::array<BeastId, FIGHTER_CAPACITY> targets{};
	for (uint8_t index = 0; index < FIGHTER_CAPACITY; ++index) {
		targets[index] = beasts[index];
	}
	const auto started = std::chrono::steady_clock::now();
	const HuntBridgeResult result = sim::run_hunt_battle(
		world,
		capital,
		std::span<const BeastId>{targets},
		0x280Cu
	);
	const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - started
	);
	ASSERT_TRUE(result.resolved);
	std::println(
		"[sim_battle] 8v8 turns={} elapsed={} ms",
		result.turns,
		elapsed.count()
	);
	// 松门：debug（/Od）约为 release 的 5~10 倍；spec 的 30 ms（release）门另行汇报。
	ASSERT_TRUE(elapsed.count() <= 500);
}
