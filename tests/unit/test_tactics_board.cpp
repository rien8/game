#include "test_framework.h"

// P2.1 内核骨架单测：HexBoard 地形表 / 越界、CTB 确定性、寻路与可达范围、
// ZOC 附加费与借机攻击、同种子同指令序列的 state_hash 一致性。

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "base/error.h"
#include "base/hex.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_roles.h"
#include "tactics/battle_sim.h"
#include "tactics/battle_types.h"

namespace {

using core::HexPos;
using core::tactics::BattleSetup;
using core::tactics::BattleSim;
using core::tactics::BattleTile;
using core::tactics::BattleUnit;
using core::tactics::BattleUnitId;
using core::tactics::CtbTimeline;
using core::tactics::HexBoard;
using core::tactics::Team;
using core::tactics::Terrain;

[[nodiscard]] BattleUnit make_unit(
	uint32_t raw_id,
	Team team,
	HexPos pos,
	core::data::Weapon main_hand,
	core::data::Weapon off_hand,
	uint8_t speed,
	uint16_t hp
) {
	BattleUnit unit{
		.id = BattleUnitId::from(raw_id),
		.team = team,
		.pos = pos,
		.hp = hp,
		.hp_max = hp,
		.speed = speed,
		.main_hand = main_hand,
		.off_hand = off_hand,
	};
	unit.attrs[static_cast<std::size_t>(core::data::Attr::Str)] = 40;
	unit.attrs[static_cast<std::size_t>(core::data::Attr::Con)] = 30;
	unit.attrs[static_cast<std::size_t>(core::data::Attr::Agi)] = 20;
	return unit;
}

// 近战 + 副手弓：定位 Melee，无 ZOC，方便独立验证寻路。
[[nodiscard]] BattleSetup make_duel_setup(uint64_t seed) {
	BattleSetup setup{};
	setup.width = 5;
	setup.height = 5;
	setup.seed = seed;
	BattleUnit hero = make_unit(
		1,
		Team::Player,
		core::hex_from_offset(0, 0),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		200
	);
	BattleUnit enemy = make_unit(
		2,
		Team::Enemy,
		core::hex_from_offset(3, 3),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		200
	);
	setup.units = {hero, enemy};
	return setup;
}

// 独立实现的参考地形 AP 表（与 HexBoard::move_cost 完全分开写，用于穷举对照）。
[[nodiscard]] int32_t reference_step_cost(const BattleTile& tile) noexcept {
	if (tile.blocks) {
		return -1;
	}
	switch (tile.terrain) {
		case Terrain::Plain:
			return 1;
		case Terrain::Forest:
		case Terrain::Hill:
			return 2;
		case Terrain::Swamp:
			return 3;
		case Terrain::Water:
			return 4;
		case Terrain::Lava:
			return 5;
		case Terrain::Rock:
		case Terrain::Count:
			return -1;
	}
	return -1;
}

} // namespace

TEST_CASE(tactics_board, tile_at_out_of_bounds_returns_null) {
	HexBoard board;
	board.reset(5, 5);
	ASSERT_TRUE(board.tile_at(HexPos{.q = 0, .r = 0}) != nullptr);
	ASSERT_TRUE(board.tile_at(HexPos{.q = 2, .r = 4}) != nullptr); // offset (4, 4)
	ASSERT_TRUE(board.tile_at(HexPos{.q = 4, .r = 4}) == nullptr);
	ASSERT_TRUE(board.tile_at(HexPos{.q = -1, .r = 0}) == nullptr);
	ASSERT_TRUE(board.tile_at(HexPos{.q = 5, .r = 0}) == nullptr);
	ASSERT_TRUE(board.tile_at(HexPos{.q = 0, .r = -1}) == nullptr);
	ASSERT_TRUE(board.tile_at(HexPos{.q = 0, .r = 5}) == nullptr);

	ASSERT_TRUE(board.tile_mut(HexPos{.q = 1, .r = 1}) != nullptr);
	ASSERT_TRUE(board.tile_mut(HexPos{.q = -3, .r = 3}) == nullptr);
	ASSERT_TRUE(board.in_bounds(HexPos{.q = 0, .r = 4}));
	ASSERT_FALSE(board.in_bounds(HexPos{.q = 0, .r = 5}));
}

TEST_CASE(tactics_board, move_cost_matches_terrain_table) {
	HexBoard board;
	board.reset(7, 1);

	struct TerrainCase {
		Terrain terrain;
		uint8_t expected;
	};
	const std::array<TerrainCase, 7> cases{{
		{.terrain = Terrain::Plain, .expected = 1},
		{.terrain = Terrain::Forest, .expected = 2},
		{.terrain = Terrain::Hill, .expected = 2},
		{.terrain = Terrain::Swamp, .expected = 3},
		{.terrain = Terrain::Water, .expected = 4},
		{.terrain = Terrain::Lava, .expected = 5},
		{.terrain = Terrain::Rock, .expected = core::tactics::IMPASSABLE_MOVE_COST},
	}};

	for (std::size_t index = 0; index < cases.size(); ++index) {
		const HexPos pos = core::hex_from_offset(static_cast<int32_t>(index), 0);
		BattleTile* tile = board.tile_mut(pos);
		ASSERT_TRUE(tile != nullptr);
		tile->terrain = cases[index].terrain;
		ASSERT_EQ(board.move_cost(pos), cases[index].expected);
		ASSERT_EQ(
			board.passable(pos),
			cases[index].expected != core::tactics::IMPASSABLE_MOVE_COST
		);
		// 飞行忽略地形；山岩仍然不可通行。
		const uint8_t flying_cost = board.move_cost(pos, true);
		if (cases[index].terrain == Terrain::Rock) {
			ASSERT_EQ(flying_cost, core::tactics::IMPASSABLE_MOVE_COST);
		} else {
			ASSERT_EQ(flying_cost, uint8_t{1});
		}
	}

	// blocks 是动态阻挡：任何地形 + 任何移动方式都不可通行。
	const HexPos blocked_pos = core::hex_from_offset(0, 0);
	BattleTile* blocked = board.tile_mut(blocked_pos);
	ASSERT_TRUE(blocked != nullptr);
	blocked->terrain = Terrain::Plain;
	blocked->blocks = true;
	ASSERT_EQ(board.move_cost(blocked_pos), core::tactics::IMPASSABLE_MOVE_COST);
	ASSERT_FALSE(board.passable(blocked_pos));
	ASSERT_FALSE(board.passable(blocked_pos, true));

	// 越界同样返回哨兵值（无异常）。
	ASSERT_EQ(board.move_cost(HexPos{.q = -2, .r = 0}), core::tactics::IMPASSABLE_MOVE_COST);
}

TEST_CASE(tactics_board, ctb_orders_by_next_act) {
	CtbTimeline timeline;
	timeline.push(BattleUnitId::from(10), 10); // next_act 100
	timeline.push(BattleUnitId::from(20), 20); // next_act 50
	timeline.push(BattleUnitId::from(40), 40); // next_act 25
	ASSERT_EQ(timeline.size(), std::size_t{3});
	ASSERT_EQ(timeline.entries()[0].next_act, 25u);
	ASSERT_EQ(timeline.entries()[1].next_act, 50u);
	ASSERT_EQ(timeline.entries()[2].next_act, 100u);
	ASSERT_EQ(timeline.next().raw(), 40u);

	timeline.advance(); // 40 -> 25 + 25 = 50，与 20 并列，id 小者先
	ASSERT_EQ(timeline.next().raw(), 20u);
	timeline.advance(); // 20 -> 100
	ASSERT_EQ(timeline.next().raw(), 40u);
	timeline.advance(); // 40 -> 75
	ASSERT_EQ(timeline.next().raw(), 40u);
	timeline.advance(); // 40 -> 100，三者并列，id 最小者 10 先
	ASSERT_EQ(timeline.next().raw(), 10u);
}

TEST_CASE(tactics_board, ctb_tie_breaks_by_unit_id) {
	CtbTimeline timeline;
	timeline.push(BattleUnitId::from(3), 20);
	timeline.push(BattleUnitId::from(2), 20);
	ASSERT_EQ(timeline.next().raw(), 2u);
	// 重复 push 幂等。
	timeline.push(BattleUnitId::from(2), 20);
	ASSERT_EQ(timeline.size(), std::size_t{2});
	ASSERT_TRUE(timeline.remove(BattleUnitId::from(2)));
	ASSERT_EQ(timeline.next().raw(), 3u);
	timeline.clear();
	ASSERT_EQ(timeline.size(), std::size_t{0});
	ASSERT_FALSE(timeline.next().valid());
}

TEST_CASE(tactics_board, create_is_deterministic) {
	const BattleSetup setup = make_duel_setup(0xABCDEFull);
	auto first = BattleSim::create(setup);
	auto second = BattleSim::create(setup);
	ASSERT_OK(first);
	ASSERT_OK(second);

	ASSERT_EQ(first->state_hash(), second->state_hash());
	ASSERT_EQ(first->current().raw(), second->current().raw());
	ASSERT_EQ(first->timeline().size(), second->timeline().size());

	const auto first_units = first->units();
	const auto second_units = second->units();
	ASSERT_EQ(first_units.size(), second_units.size());
	for (std::size_t index = 0; index < first_units.size(); ++index) {
		ASSERT_EQ(first_units[index].id.raw(), second_units[index].id.raw());
		ASSERT_EQ(first_units[index].pos.q, second_units[index].pos.q);
		ASSERT_EQ(first_units[index].pos.r, second_units[index].pos.r);
		ASSERT_EQ(first_units[index].hp, second_units[index].hp);
		ASSERT_EQ(first_units[index].stance, second_units[index].stance);
	}
	// CTB 顺序逐项一致。
	const auto first_entries = first->timeline().entries();
	const auto second_entries = second->timeline().entries();
	ASSERT_EQ(first_entries.size(), second_entries.size());
	for (std::size_t index = 0; index < first_entries.size(); ++index) {
		ASSERT_EQ(first_entries[index].unit.raw(), second_entries[index].unit.raw());
		ASSERT_EQ(first_entries[index].next_act, second_entries[index].next_act);
	}
}

TEST_CASE(tactics_board, reachable_matches_reference_bellman_ford) {
	constexpr uint32_t WIDTH = 5;
	constexpr uint32_t HEIGHT = 5;
	constexpr uint32_t BUDGET = 4;

	std::vector<BattleTile> tiles(static_cast<std::size_t>(WIDTH) * HEIGHT);
	auto flat = [](uint32_t col, uint32_t row) {
		return static_cast<std::size_t>(row) * WIDTH + static_cast<std::size_t>(col);
	};
	tiles[flat(1, 1)].terrain = Terrain::Forest; // 2
	tiles[flat(2, 2)].terrain = Terrain::Hill;   // 2
	tiles[flat(3, 1)].terrain = Terrain::Swamp;  // 3
	tiles[flat(1, 3)].terrain = Terrain::Rock;   // 不可通行
	tiles[flat(4, 4)].terrain = Terrain::Water;  // 4
	tiles[flat(0, 4)].blocks = true;             // 动态阻挡

	BattleUnit hero = make_unit(
		1,
		Team::Player,
		core::hex_from_offset(0, 0),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		100
	);
	hero.ap_max = 4;
	BattleSetup setup{};
	setup.width = WIDTH;
	setup.height = HEIGHT;
	setup.seed = 7;
	setup.units = {hero};
	setup.tiles = tiles;

	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);
	ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{BUDGET});

	// 参考实现：Bellman-Ford 全松弛（与 Dijkstra 实现互相独立）。
	constexpr int32_t UNREACHABLE = 1000000;
	std::vector<int32_t> cost(static_cast<std::size_t>(WIDTH) * HEIGHT, UNREACHABLE);
	cost[flat(0, 0)] = 0;
	for (uint32_t iteration = 0; iteration < WIDTH * HEIGHT; ++iteration) {
		bool changed = false;
		for (uint32_t row = 0; row < HEIGHT; ++row) {
			for (uint32_t col = 0; col < WIDTH; ++col) {
				const std::size_t slot = flat(col, row);
				if (cost[slot] >= UNREACHABLE) {
					continue;
				}
				const HexPos pos =
					core::hex_from_offset(static_cast<int32_t>(col), static_cast<int32_t>(row));
				for (std::size_t direction = 0; direction < core::HEX_DIRECTION_COUNT;
					 ++direction) {
					const HexPos next = core::hex_neighbor(pos, direction);
					const int32_t next_col = core::hex_offset_col(next);
					const int32_t next_row = core::hex_offset_row(next);
					if (next_col < 0 || next_row < 0 || next_col >= static_cast<int32_t>(WIDTH)
						|| next_row >= static_cast<int32_t>(HEIGHT)) {
						continue;
					}
					const std::size_t next_slot =
						flat(static_cast<uint32_t>(next_col), static_cast<uint32_t>(next_row));
					const int32_t step = reference_step_cost(tiles[next_slot]);
					if (step < 0) {
						continue;
					}
					const int32_t candidate = cost[slot] + step;
					if (candidate < cost[next_slot]) {
						cost[next_slot] = candidate;
						changed = true;
					}
				}
			}
		}
		if (!changed) {
			break;
		}
	}

	std::vector<HexPos> expected;
	for (uint32_t col = 0; col < WIDTH; ++col) {
		for (uint32_t row = 0; row < HEIGHT; ++row) {
			const std::size_t slot = flat(col, row);
			if (cost[slot] <= static_cast<int32_t>(BUDGET)) {
				expected.push_back(core::hex_from_offset(
					static_cast<int32_t>(col),
					static_cast<int32_t>(row)
				));
			}
		}
	}

	const std::vector<HexPos> actual = sim->reachable(BattleUnitId::from(1));
	ASSERT_EQ(actual.size(), expected.size());
	for (std::size_t index = 0; index < actual.size(); ++index) {
		ASSERT_EQ(actual[index].q, expected[index].q);
		ASSERT_EQ(actual[index].r, expected[index].r);
	}
	// 按 (x, y) 升序：col 优先，其次 row。
	for (std::size_t index = 1; index < actual.size(); ++index) {
		const HexPos previous = actual[index - 1];
		const HexPos current = actual[index];
		ASSERT_TRUE(
			core::hex_offset_col(previous) < core::hex_offset_col(current)
			|| (core::hex_offset_col(previous) == core::hex_offset_col(current)
				&& core::hex_offset_row(previous) < core::hex_offset_row(current))
		);
	}
}

TEST_CASE(tactics_board, move_rejects_invalid_targets) {
	BattleSetup setup{};
	setup.width = 5;
	setup.height = 5;
	setup.seed = 11;
	BattleUnit hero = make_unit(
		1,
		Team::Player,
		core::hex_from_offset(2, 2),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		100
	);
	hero.ap_max = 4;
	BattleUnit ally = make_unit(
		2,
		Team::Player,
		core::hex_from_offset(3, 2),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		10,
		100
	);
	setup.units = {hero, ally};
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);

	auto out_of_bounds = sim->move(BattleUnitId::from(1), HexPos{.q = 99, .r = 0});
	ASSERT_ERR(out_of_bounds);
	ASSERT_EQ(out_of_bounds.error(), core::Error::OutOfBounds);

	auto blocked = sim->move(BattleUnitId::from(1), core::hex_from_offset(3, 2));
	ASSERT_ERR(blocked);
	ASSERT_EQ(blocked.error(), core::Error::PathBlocked);

	// 非当前行动单位不能行动。
	auto not_current = sim->move(BattleUnitId::from(2), core::hex_from_offset(0, 0));
	ASSERT_ERR(not_current);
	ASSERT_EQ(not_current.error(), core::Error::InvalidState);
}

TEST_CASE(tactics_board, move_reports_unreachable_and_insufficient_ap) {
	BattleSetup setup{};
	setup.width = 5;
	setup.height = 5;
	setup.seed = 12;
	BattleUnit hero = make_unit(
		1,
		Team::Player,
		core::hex_from_offset(0, 0),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		100
	);
	hero.ap_max = 1;
	setup.units = {hero};
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);
	ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{1});

	// 距离 3 的平地最短消耗 3 AP > 1 AP。
	auto insufficient = sim->move(BattleUnitId::from(1), core::hex_from_offset(3, 0));
	ASSERT_ERR(insufficient);
	ASSERT_EQ(insufficient.error(), core::Error::InsufficientResource);

	// 被岩石完全包围 → 目标不可达。
	BattleSetup enclosed_setup{};
	enclosed_setup.width = 5;
	enclosed_setup.height = 5;
	enclosed_setup.seed = 13;
	std::vector<BattleTile> tiles(25);
	const HexPos center = core::hex_from_offset(2, 2);
	BattleUnit trapped = make_unit(
		1,
		Team::Player,
		center,
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		100
	);
	enclosed_setup.units = {trapped};
	for (const HexPos neighbor : core::hex_neighbors(center)) {
		BattleTile* tile = nullptr;
		const int32_t col = core::hex_offset_col(neighbor);
		const int32_t row = core::hex_offset_row(neighbor);
		if (col >= 0 && row >= 0 && col < 5 && row < 5) {
			tile = &tiles[static_cast<std::size_t>(row) * 5 + static_cast<std::size_t>(col)];
		}
		ASSERT_TRUE(tile != nullptr);
		tile->blocks = true;
	}
	enclosed_setup.tiles = tiles;
	auto enclosed = BattleSim::create(enclosed_setup);
	ASSERT_OK(enclosed);
	auto unreachable = enclosed->move(BattleUnitId::from(1), core::hex_from_offset(0, 0));
	ASSERT_ERR(unreachable);
	ASSERT_EQ(unreachable.error(), core::Error::TargetUnreachable);
}

TEST_CASE(tactics_board, move_deducts_terrain_ap) {
	BattleSetup setup{};
	setup.width = 5;
	setup.height = 5;
	setup.seed = 21;
	std::vector<BattleTile> tiles(25);
	// offset (1, 0) 改为森林（进入消耗 2）。
	tiles[1].terrain = Terrain::Forest;
	BattleUnit hero = make_unit(
		1,
		Team::Player,
		core::hex_from_offset(0, 0),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		100
	);
	hero.ap_max = 4;
	BattleUnit enemy = make_unit(
		2,
		Team::Enemy,
		core::hex_from_offset(4, 4),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		10,
		100
	);
	setup.units = {hero, enemy};
	setup.tiles = tiles;
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);
	ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{4});

	const HexPos forest_pos = core::hex_from_offset(1, 0);
	ASSERT_OK(sim->move(BattleUnitId::from(1), forest_pos));
	const BattleUnit* moved = sim->unit(BattleUnitId::from(1));
	ASSERT_TRUE(moved != nullptr);
	ASSERT_EQ(moved->ap, uint8_t{2});
	ASSERT_EQ(moved->pos.q, forest_pos.q);
	ASSERT_EQ(moved->pos.r, forest_pos.r);
	// 移动后朝向为最后一步方向：E（HEX_DIRECTIONS[0]）。
	ASSERT_EQ(moved->facing, uint8_t{0});
}

TEST_CASE(tactics_board, zoc_costs_extra_and_triggers_opportunity_attack) {
	// 对照组：没有 Tank 时移动 2 格平地消耗 2 AP。
	BattleSetup free_setup{};
	free_setup.width = 5;
	free_setup.height = 5;
	free_setup.seed = 31;
	BattleUnit solo = make_unit(
		1,
		Team::Player,
		core::hex_from_offset(0, 0),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		200
	);
	free_setup.units = {solo};
	auto free_sim = BattleSim::create(free_setup);
	ASSERT_OK(free_sim);
	const HexPos destination = core::hex_from_offset(0, 2);
	ASSERT_OK(free_sim->move(BattleUnitId::from(1), destination));
	ASSERT_EQ(free_sim->unit(BattleUnitId::from(1))->ap, uint8_t{2});

	// 实验组：相邻敌方 Tank（副手盾）→ 每步离开 ZOC +1 AP，且触发借机攻击。
	// 借机攻击是概率命中（上限 980‰），在固定种子区间内找一个确实命中的种子做断言。
	bool verified = false;
	for (uint64_t seed = 0; seed < 64 && !verified; ++seed) {
		BattleSetup zoc_setup{};
		zoc_setup.width = 5;
		zoc_setup.height = 5;
		zoc_setup.seed = seed;
		BattleUnit mover = make_unit(
			1,
			Team::Player,
			core::hex_from_offset(0, 0),
			core::data::Weapon::BoneSplittingAxe,
			core::data::Weapon::SinewHornRecurve,
			20,
			200
		);
		BattleUnit tank = make_unit(
			2,
			Team::Enemy,
			core::hex_from_offset(1, 0),
			core::data::Weapon::BoneSplittingAxe,
			core::data::Weapon::XuanGuiRoundShield,
			10,
			200
		);
		zoc_setup.units = {mover, tank};
		auto zoc_sim = BattleSim::create(zoc_setup);
		ASSERT_OK(zoc_sim);
		const BattleUnit* tank_unit = zoc_sim->unit(BattleUnitId::from(2));
		ASSERT_TRUE(tank_unit != nullptr);
		ASSERT_EQ(
			static_cast<uint8_t>(core::tactics::role_of(*tank_unit)),
			static_cast<uint8_t>(core::data::CombatRole::Tank)
		);
		ASSERT_EQ(zoc_sim->opportunity_attacks(), 0u);
		ASSERT_OK(zoc_sim->move(BattleUnitId::from(1), destination));

		const BattleUnit* moved = zoc_sim->unit(BattleUnitId::from(1));
		ASSERT_TRUE(moved != nullptr);
		ASSERT_EQ(zoc_sim->opportunity_attacks(), 1u);
		// 2 步平地各被 ZOC 附加 1 AP → 4 AP 全部消耗。
		ASSERT_EQ(moved->ap, uint8_t{0});
		if (moved->hp < 200) {
			verified = true;
		}
	}
	ASSERT_TRUE(verified);
}

TEST_CASE(tactics_board, turn_start_grants_ap) {
	const BattleSetup setup = make_duel_setup(0x5151ull);
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);
	ASSERT_EQ(sim->current().raw(), 1u); // speed 20 > 10
	ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{4});
	ASSERT_EQ(sim->unit(BattleUnitId::from(2))->ap, uint8_t{4});

	ASSERT_OK(sim->move(BattleUnitId::from(1), core::hex_from_offset(0, 2)));
	ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{2});
	sim->end_turn();
	ASSERT_EQ(sim->current().raw(), 2u);
	ASSERT_EQ(sim->unit(BattleUnitId::from(2))->ap, uint8_t{4});
	sim->end_turn();
	ASSERT_EQ(sim->current().raw(), 1u);
	ASSERT_EQ(sim->unit(BattleUnitId::from(1))->ap, uint8_t{4}); // 新回合重置 AP
}

TEST_CASE(tactics_board, same_seed_same_commands_same_hash) {
	auto run = [](uint64_t seed) {
		std::vector<uint64_t> hashes;
		const BattleSetup setup = make_duel_setup(seed);
		auto sim = BattleSim::create(setup);
		if (!sim) {
			return hashes;
		}
		hashes.push_back(sim->state_hash());
		const BattleUnitId hero = BattleUnitId::from(1);
		const BattleUnitId enemy = BattleUnitId::from(2);
		(void)sim->move(hero, core::hex_from_offset(1, 1));
		hashes.push_back(sim->state_hash());
		(void)sim->end_turn();
		hashes.push_back(sim->state_hash());
		(void)sim->move(enemy, core::hex_from_offset(2, 2));
		hashes.push_back(sim->state_hash());
		(void)sim->end_turn();
		hashes.push_back(sim->state_hash());
		(void)sim->attack(hero, enemy);
		hashes.push_back(sim->state_hash());
		(void)sim->end_turn();
		hashes.push_back(sim->state_hash());
		return hashes;
	};

	const std::vector<uint64_t> first = run(0x102030405ull);
	const std::vector<uint64_t> second = run(0x102030405ull);
	ASSERT_EQ(first.size(), second.size());
	ASSERT_TRUE(first.size() >= std::size_t{6});
	for (std::size_t index = 0; index < first.size(); ++index) {
		ASSERT_EQ(first[index], second[index]);
	}
}

TEST_CASE(tactics_board, retreat_requires_edge_tile) {
	BattleSetup setup{};
	setup.width = 5;
	setup.height = 5;
	setup.seed = 41;
	BattleUnit hero = make_unit(
		1,
		Team::Player,
		core::hex_from_offset(2, 2),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		20,
		100
	);
	BattleUnit enemy = make_unit(
		2,
		Team::Enemy,
		core::hex_from_offset(4, 4),
		core::data::Weapon::BoneSplittingAxe,
		core::data::Weapon::SinewHornRecurve,
		10,
		100
	);
	setup.units = {hero, enemy};
	auto sim = BattleSim::create(setup);
	ASSERT_OK(sim);
	auto center_retreat = sim->retreat(BattleUnitId::from(1));
	ASSERT_ERR(center_retreat);
	ASSERT_EQ(center_retreat.error(), core::Error::InvalidState);

	ASSERT_OK(sim->move(BattleUnitId::from(1), core::hex_from_offset(0, 0)));
	ASSERT_OK(sim->retreat(BattleUnitId::from(1)));
	ASSERT_TRUE(sim->extracted(BattleUnitId::from(1)));
	ASSERT_EQ(sim->current().raw(), 2u);
}
