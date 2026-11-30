#include "test_framework.h"

// P2.4 战场生成单测：
//   尺寸 / 部署区 / 目标格合法性，连通性（5 域 × 32 种子），目标可达，确定性，
//   种子差异，水域阻挡，部署区高度平滑，副本 2~3 层 / 层间独立，统计与独立 BFS 对照，
//   生成耗时 ≤ 10 ms/次（spec 出口门 5 ms，放宽防 CI 抖动），域元素风味差异。

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>

#include "base/error.h"
#include "base/hash.h"
#include "base/hex.h"
#include "data/defs_common.h"
#include "tactics/battle_types.h"
#include "tactics/battlefield.h"
#include "world/map_types.h"
#include "world/region_types.h"
#include "world/world_map.h"

namespace {

using core::HexPos;
using core::tactics::Battlefield;
using core::tactics::BattleKind;
using core::tactics::BattleTile;
using core::tactics::FieldRequest;
using core::tactics::FieldSize;
using core::tactics::FieldSizeSpec;
using core::tactics::FieldStats;
using core::tactics::FieldZone;
using core::tactics::HexBoard;

constexpr std::size_t TEST_MAX_TILES = 21u * 17u;
constexpr uint8_t TEST_MAX_HEIGHT = 3;

// --- 构造 / 比较工具 ---------------------------------------------------------

[[nodiscard]] FieldRequest hunt_request(
	uint64_t seed,
	core::data::Domain domain,
	FieldSize size
) {
	FieldRequest request{};
	request.seed = seed;
	request.kind = BattleKind::Hunt;
	request.size = size;
	request.world_center = core::TilePos{.x = 24, .y = 24};
	request.domain = domain;
	return request;
}

[[nodiscard]] FieldRequest dungeon_request(
	uint64_t seed,
	core::data::Domain domain,
	FieldSize size,
	uint8_t layers
) {
	FieldRequest request = hunt_request(seed, domain, size);
	request.kind = BattleKind::Dungeon;
	request.dungeon_layers = layers;
	return request;
}

[[nodiscard]] bool generate_test_map(core::world::WorldMap& map, uint64_t seed) {
	return map.generate(48u, 48u, seed).has_value();
}

[[nodiscard]] HexPos hex_of_flat(const HexBoard& board, std::size_t flat) {
	const std::size_t width = static_cast<std::size_t>(board.width());
	return core::hex_from_offset(static_cast<int32_t>(flat % width), static_cast<int32_t>(flat / width));
}

// 同 seed 两次生成必须逐位一致：tile 全字段 + 部署 / 目标 / 元数据。
[[nodiscard]] bool same_field(const Battlefield& lhs, const Battlefield& rhs) {
	if (lhs.board.width() != rhs.board.width() || lhs.board.height() != rhs.board.height()) {
		return false;
	}
	if (lhs.kind != rhs.kind || lhs.size != rhs.size || lhs.layer != rhs.layer || lhs.layers != rhs.layers) {
		return false;
	}
	if (lhs.player_deploy_count != rhs.player_deploy_count
		|| lhs.enemy_deploy_count != rhs.enemy_deploy_count
		|| lhs.objective_count != rhs.objective_count) {
		return false;
	}
	const std::span<const BattleTile> lhs_tiles = lhs.board.tiles();
	const std::span<const BattleTile> rhs_tiles = rhs.board.tiles();
	if (lhs_tiles.size() != rhs_tiles.size()) {
		return false;
	}
	for (std::size_t index = 0; index < lhs_tiles.size(); ++index) {
		if (lhs_tiles[index].terrain != rhs_tiles[index].terrain
			|| lhs_tiles[index].height != rhs_tiles[index].height
			|| lhs_tiles[index].element != rhs_tiles[index].element
			|| lhs_tiles[index].blocks != rhs_tiles[index].blocks) {
			return false;
		}
	}
	for (std::size_t index = 0; index < lhs.player_deploy.size(); ++index) {
		if (!(lhs.player_deploy[index] == rhs.player_deploy[index])) {
			return false;
		}
	}
	for (std::size_t index = 0; index < lhs.enemy_deploy.size(); ++index) {
		if (!(lhs.enemy_deploy[index] == rhs.enemy_deploy[index])) {
			return false;
		}
	}
	for (std::size_t index = 0; index < lhs.objectives.size(); ++index) {
		if (!(lhs.objectives[index] == rhs.objectives[index])) {
			return false;
		}
	}
	return true;
}

// 含 field 布局信息的 64 位 hash（用于种子差异 / 层间差异断言）。
[[nodiscard]] uint64_t field_hash(const Battlefield& field) {
	core::StableHash hash;
	hash.u32(field.board.width());
	hash.u32(field.board.height());
	hash.u8(static_cast<uint8_t>(field.kind));
	hash.u8(static_cast<uint8_t>(field.size));
	hash.u8(field.layer);
	hash.u8(field.layers);
	hash.u8(field.player_deploy_count);
	hash.u8(field.enemy_deploy_count);
	hash.u8(field.objective_count);
	for (const BattleTile& tile : field.board.tiles()) {
		hash.u8(static_cast<uint8_t>(tile.terrain));
		hash.u8(tile.height);
		hash.u8(static_cast<uint8_t>(tile.element));
		hash.u8(static_cast<uint8_t>(tile.blocks ? 1u : 0u));
	}
	for (const HexPos& cell : field.player_deploy) {
		hash.i32(cell.q);
		hash.i32(cell.r);
	}
	for (const HexPos& cell : field.enemy_deploy) {
		hash.i32(cell.q);
		hash.i32(cell.r);
	}
	for (const HexPos& cell : field.objectives) {
		hash.i32(cell.q);
		hash.i32(cell.r);
	}
	return hash.digest();
}

// --- 独立 BFS 参照实现（不复用 battlefield.cpp 内部实现） -------------------

struct IndependentReach {
	std::array<uint8_t, TEST_MAX_TILES> visited{};
	uint16_t count{};
};

[[nodiscard]] std::size_t independent_flat(const HexBoard& board, HexPos pos) {
	const auto column = static_cast<std::size_t>(core::hex_offset_col(pos));
	const auto row = static_cast<std::size_t>(core::hex_offset_row(pos));
	return row * static_cast<std::size_t>(board.width()) + column;
}

[[nodiscard]] IndependentReach independent_reach(const HexBoard& board, HexPos start) {
	IndependentReach reach{};
	if (!board.in_bounds(start) || board.move_cost(start) == core::tactics::IMPASSABLE_MOVE_COST) {
		return reach;
	}
	std::array<uint16_t, TEST_MAX_TILES> queue{};
	std::size_t head = 0;
	std::size_t tail = 0;
	const std::size_t start_flat = independent_flat(board, start);
	reach.visited[start_flat] = 1u;
	queue[tail] = static_cast<uint16_t>(start_flat);
	++tail;
	while (head < tail) {
		const uint16_t flat = queue[head];
		++head;
		const HexPos pos = hex_of_flat(board, flat);
		for (std::size_t direction = 0; direction < core::HEX_DIRECTION_COUNT; ++direction) {
			const HexPos next = core::hex_neighbor(pos, direction);
			if (!board.in_bounds(next)) {
				continue;
			}
			const std::size_t next_flat = independent_flat(board, next);
			if (reach.visited[next_flat] != 0) {
				continue;
			}
			if (board.move_cost(next) == core::tactics::IMPASSABLE_MOVE_COST) {
				continue;
			}
			reach.visited[next_flat] = 1u;
			queue[tail] = static_cast<uint16_t>(next_flat);
			++tail;
		}
	}
	reach.count = static_cast<uint16_t>(tail);
	return reach;
}

[[nodiscard]] uint16_t independent_walkable(const HexBoard& board) {
	uint16_t walkable = 0;
	for (std::size_t flat = 0; flat < board.tiles().size(); ++flat) {
		if (board.move_cost(hex_of_flat(board, flat)) != core::tactics::IMPASSABLE_MOVE_COST) {
			++walkable;
		}
	}
	return walkable;
}

// 部署区高度差 ≤ 1。
[[nodiscard]] bool deploy_height_spread_within_one(
	const HexBoard& board,
	std::span<const HexPos> cells,
	uint8_t count
) {
	const std::size_t bounded =
		static_cast<std::size_t>(count) < cells.size() ? static_cast<std::size_t>(count) : cells.size();
	uint8_t lowest = 255u;
	uint8_t highest = 0u;
	for (std::size_t index = 0; index < bounded; ++index) {
		const BattleTile* tile = board.tile_at(cells[index]);
		if (tile == nullptr) {
			return false;
		}
		if (tile->height > TEST_MAX_HEIGHT) {
			return false;
		}
		if (tile->height < lowest) {
			lowest = tile->height;
		}
		if (tile->height > highest) {
			highest = tile->height;
		}
	}
	return static_cast<int32_t>(highest) - static_cast<int32_t>(lowest) <= 1;
}

// 目标格到某侧部署区的最近六边形距离（用于验证「目标远离敌部署区」）。
[[nodiscard]] int32_t min_hex_distance_to(std::span<const HexPos> cells, uint8_t count, HexPos from) {
	int32_t best = 255;
	const std::size_t bounded =
		static_cast<std::size_t>(count) < cells.size() ? static_cast<std::size_t>(count) : cells.size();
	for (std::size_t index = 0; index < bounded; ++index) {
		const int32_t distance = core::hex_distance(from, cells[index]);
		if (distance < best) {
			best = distance;
		}
	}
	return best;
}

// 在测试地图上刷一片水域（模拟湖），用于验证「深水阻挡 / 浅水可通行」。
void paint_water_square(core::world::WorldMap& map, int32_t begin_x, int32_t begin_y, int32_t extent) {
	const std::span<core::world::MapTile> tiles = map.tiles_mutable();
	for (int32_t y = begin_y; y < begin_y + extent; ++y) {
		for (int32_t x = begin_x; x < begin_x + extent; ++x) {
			const std::size_t flat = static_cast<std::size_t>(y) * map.width() + static_cast<std::size_t>(x);
			tiles[flat].biome = core::world::Biome::Water;
		}
	}
	map.refresh_after_external_edit();
}

struct FlavorCounts {
	uint32_t soaked{};
	uint32_t burning{};
	uint32_t poisoned{};
	uint32_t hills{};
};

[[nodiscard]] FlavorCounts flavor_counts(core::data::Domain domain) {
	FlavorCounts counts{};
	for (uint64_t seed = 0; seed < 16; ++seed) {
		const FieldRequest request = hunt_request(seed, domain, FieldSize::Medium);
		const auto generated = core::tactics::generate_battlefield(request);
		if (!generated.has_value()) {
			continue;
		}
		for (const BattleTile& tile : generated->board.tiles()) {
			switch (tile.element) {
				case core::tactics::GroundElement::Soaked:
					++counts.soaked;
					break;
				case core::tactics::GroundElement::Burning:
					++counts.burning;
					break;
				case core::tactics::GroundElement::Poisoned:
					++counts.poisoned;
					break;
				case core::tactics::GroundElement::None:
				case core::tactics::GroundElement::Count:
					break;
			}
			if (tile.terrain == core::tactics::Terrain::Hill) {
				++counts.hills;
			}
		}
	}
	return counts;
}

struct SeedPair {
	uint64_t first{};
	uint64_t second{};
};

} // namespace

TEST_CASE(tactics_field, generates_valid_board_for_all_domains) {
	for (uint8_t domain_index = 0; domain_index < static_cast<uint8_t>(core::data::Domain::Count);
		 ++domain_index) {
		for (uint8_t size_index = 0; size_index < static_cast<uint8_t>(FieldSize::Count); ++size_index) {
			const FieldRequest request = hunt_request(
				0x5EED0000ull + static_cast<uint64_t>(domain_index) * 100ull + size_index,
				static_cast<core::data::Domain>(domain_index),
				static_cast<FieldSize>(size_index)
			);
			const auto generated = core::tactics::generate_battlefield(request);
			ASSERT_OK(generated);
			const Battlefield& field = *generated;

			const FieldSizeSpec spec = core::tactics::field_size_spec(request.size);
			ASSERT_EQ(field.board.width(), spec.width);
			ASSERT_EQ(field.board.height(), spec.height);
			ASSERT_EQ(field.board.tiles().size(), static_cast<std::size_t>(spec.width) * spec.height);
			ASSERT_TRUE(field.kind == BattleKind::Hunt);
			ASSERT_TRUE(field.size == request.size);
			ASSERT_EQ(field.layer, uint8_t{0});
			ASSERT_EQ(field.layers, uint8_t{1});

			ASSERT_TRUE(field.player_deploy_count >= core::tactics::FIELD_DEPLOY_MIN);
			ASSERT_TRUE(field.player_deploy_count <= core::tactics::FIELD_DEPLOY_MAX);
			ASSERT_TRUE(field.enemy_deploy_count >= core::tactics::FIELD_DEPLOY_MIN);
			ASSERT_TRUE(field.enemy_deploy_count <= core::tactics::FIELD_DEPLOY_MAX);
			ASSERT_TRUE(field.objective_count >= 1);
			ASSERT_TRUE(field.objective_count <= core::tactics::FIELD_OBJECTIVE_CAPACITY);

			for (uint8_t index = 0; index < field.player_deploy_count; ++index) {
				const HexPos cell = field.player_deploy[index];
				ASSERT_TRUE(field.board.in_bounds(cell));
				ASSERT_TRUE(field.board.passable(cell));
				ASSERT_TRUE(field.zone_at(cell) == FieldZone::DeployPlayer);
			}
			for (uint8_t index = 0; index < field.enemy_deploy_count; ++index) {
				const HexPos cell = field.enemy_deploy[index];
				ASSERT_TRUE(field.board.in_bounds(cell));
				ASSERT_TRUE(field.board.passable(cell));
				ASSERT_TRUE(field.zone_at(cell) == FieldZone::DeployEnemy);
			}
			for (uint8_t index = 0; index < field.objective_count; ++index) {
				const HexPos cell = field.objectives[index];
				ASSERT_TRUE(field.board.in_bounds(cell));
				ASSERT_TRUE(field.board.passable(cell));
				// 目标格不与其他分区重叠（zone_at 优先级：玩家 → 敌人 → 目标）。
				ASSERT_TRUE(field.zone_at(cell) == FieldZone::Objective);
				// 目标放在远离敌方部署区的一侧：到玩家部署区比到敌方部署区更近。
				const int32_t to_player = min_hex_distance_to(
					std::span<const HexPos>{field.player_deploy.data(), field.player_deploy_count},
					field.player_deploy_count,
					cell
				);
				const int32_t to_enemy = min_hex_distance_to(
					std::span<const HexPos>{field.enemy_deploy.data(), field.enemy_deploy_count},
					field.enemy_deploy_count,
					cell
				);
				ASSERT_TRUE(to_player >= 0);
				ASSERT_TRUE(to_player < to_enemy);
			}
			// 全图高度 0..3。
			for (std::size_t flat = 0; flat < field.board.tiles().size(); ++flat) {
				ASSERT_TRUE(field.board.tiles()[flat].height <= TEST_MAX_HEIGHT);
			}
		}
	}
}

TEST_CASE(tactics_field, generated_fields_are_connected) {
	for (uint8_t domain_index = 0; domain_index < static_cast<uint8_t>(core::data::Domain::Count);
		 ++domain_index) {
		core::world::WorldMap map;
		ASSERT_TRUE(generate_test_map(map, 0x0C0FFEEull + domain_index));
		for (uint64_t seed = 0; seed < 32; ++seed) {
			FieldRequest request = hunt_request(
				seed,
				static_cast<core::data::Domain>(domain_index),
				FieldSize::Medium
			);
			request.map = &map;
			request.world_center = core::TilePos{
				.x = 6 + static_cast<int32_t>((seed * 11u) % 36u),
				.y = 6 + static_cast<int32_t>((seed * 17u) % 36u),
			};
			const auto generated = core::tactics::generate_battlefield(request);
			ASSERT_OK(generated);
			ASSERT_TRUE(core::tactics::battlefield_connected(*generated));
		}
	}
	// 越界 world_center 由 WorldMap::tile_at 夹取，仍须生成出连通战场。
	core::world::WorldMap edge_map;
	ASSERT_TRUE(generate_test_map(edge_map, 0xED6Eull));
	FieldRequest edge_request = hunt_request(0xED6E01ull, core::data::Domain::BlightWaste, FieldSize::Large);
	edge_request.map = &edge_map;
	edge_request.world_center = core::TilePos{.x = -9000, .y = 7000};
	const auto edge_field = core::tactics::generate_battlefield(edge_request);
	ASSERT_OK(edge_field);
	ASSERT_TRUE(core::tactics::battlefield_connected(*edge_field));
}

TEST_CASE(tactics_field, objectives_reachable_from_player_deploy) {
	core::world::WorldMap map;
	ASSERT_TRUE(generate_test_map(map, 0x0B1EC71ull));
	for (uint8_t domain_index = 0; domain_index < static_cast<uint8_t>(core::data::Domain::Count);
		 ++domain_index) {
		for (uint64_t seed = 0; seed < 32; ++seed) {
			FieldRequest request = hunt_request(
				seed + 0x7000ull,
				static_cast<core::data::Domain>(domain_index),
				FieldSize::Medium
			);
			request.map = &map;
			request.world_center = core::TilePos{
				.x = 8 + static_cast<int32_t>((seed * 7u) % 32u),
				.y = 8 + static_cast<int32_t>((seed * 13u) % 32u),
			};
			const auto generated = core::tactics::generate_battlefield(request);
			ASSERT_OK(generated);
			ASSERT_TRUE(generated->objective_count >= 1);
			const IndependentReach reach =
				independent_reach(generated->board, generated->player_deploy[0]);
			for (uint8_t index = 0; index < generated->objective_count; ++index) {
				const HexPos objective = generated->objectives[index];
				ASSERT_TRUE(generated->board.passable(objective));
				ASSERT_TRUE(reach.visited[independent_flat(generated->board, objective)] != 0);
			}
		}
	}
}

TEST_CASE(tactics_field, generation_is_deterministic) {
	for (uint8_t domain_index = 0; domain_index < static_cast<uint8_t>(core::data::Domain::Count);
		 ++domain_index) {
		for (uint8_t size_index = 0; size_index < static_cast<uint8_t>(FieldSize::Count); ++size_index) {
			const FieldRequest request = hunt_request(
				0xD37E0000ull + domain_index * 31u + size_index,
				static_cast<core::data::Domain>(domain_index),
				static_cast<FieldSize>(size_index)
			);
			const auto first = core::tactics::generate_battlefield(request);
			const auto second = core::tactics::generate_battlefield(request);
			ASSERT_OK(first);
			ASSERT_OK(second);
			ASSERT_TRUE(same_field(*first, *second));
			ASSERT_EQ(field_hash(*first), field_hash(*second));
		}
	}
	// 副本逐层同样确定。
	const FieldRequest request = dungeon_request(0xD37E0001ull, core::data::Domain::GreatMarsh, FieldSize::Medium, 3);
	const auto first = core::tactics::generate_dungeon(request);
	const auto second = core::tactics::generate_dungeon(request);
	ASSERT_OK(first);
	ASSERT_OK(second);
	ASSERT_EQ(first->layer_count, second->layer_count);
	for (uint8_t layer = 0; layer < first->layer_count; ++layer) {
		ASSERT_TRUE(same_field(first->layers[layer], second->layers[layer]));
		ASSERT_EQ(field_hash(first->layers[layer]), field_hash(second->layers[layer]));
	}
	// 大地图采样路径同样逐位确定。
	core::world::WorldMap map;
	ASSERT_TRUE(generate_test_map(map, 0x11A6ull));
	FieldRequest map_request = hunt_request(0xD37E0002ull, core::data::Domain::GreatMarsh, FieldSize::Large);
	map_request.map = &map;
	map_request.world_center = core::TilePos{.x = 20, .y = 22};
	const auto first_map = core::tactics::generate_battlefield(map_request);
	const auto second_map = core::tactics::generate_battlefield(map_request);
	ASSERT_OK(first_map);
	ASSERT_OK(second_map);
	ASSERT_TRUE(same_field(*first_map, *second_map));
	ASSERT_EQ(field_hash(*first_map), field_hash(*second_map));
}

TEST_CASE(tactics_field, different_seeds_differ) {
	const std::array<SeedPair, 6> seed_pairs{{
		{.first = 0ull, .second = 1ull},
		{.first = 12345ull, .second = 54321ull},
		{.first = 0xABCull, .second = 0xDEFull},
		{.first = 0xFFFFFFFFull, .second = 0xFFFFFFFEull},
		{.first = 7ull, .second = 0x7000ull},
		{.first = 0x123456789ABCDEFull, .second = 0x123456789ABCDF0ull},
	}};
	for (const auto& pair : seed_pairs) {
		const auto first =
			core::tactics::generate_battlefield(hunt_request(pair.first, core::data::Domain::FertilePlains, FieldSize::Medium));
		const auto second =
			core::tactics::generate_battlefield(hunt_request(pair.second, core::data::Domain::FertilePlains, FieldSize::Medium));
		ASSERT_OK(first);
		ASSERT_OK(second);
		ASSERT_NE(field_hash(*first), field_hash(*second));
	}
}

TEST_CASE(tactics_field, water_is_blocked_and_land_walkable) {
	core::world::WorldMap map;
	ASSERT_TRUE(generate_test_map(map, 0x0A11CEull));
	paint_water_square(map, 20, 20, 8);

	FieldRequest request = hunt_request(0x0A11CE01ull, core::data::Domain::GreatMarsh, FieldSize::Medium);
	request.map = &map;
	request.world_center = core::TilePos{.x = 24, .y = 24};
	const auto generated = core::tactics::generate_battlefield(request);
	ASSERT_OK(generated);
	const Battlefield& field = *generated;

	uint32_t deep_water = 0;
	uint32_t shallow_water = 0;
	uint32_t walkable_land = 0;
	for (std::size_t flat = 0; flat < field.board.tiles().size(); ++flat) {
		const HexPos pos = hex_of_flat(field.board, flat);
		const BattleTile* tile = field.board.tile_at(pos);
		ASSERT_TRUE(tile != nullptr);
		if (tile->terrain == core::tactics::Terrain::Water) {
			if (tile->blocks) {
				++deep_water;
				ASSERT_EQ(field.board.move_cost(pos), core::tactics::IMPASSABLE_MOVE_COST);
			} else {
				++shallow_water;
				ASSERT_EQ(field.board.move_cost(pos), uint8_t{4}); // 浅水：可通行 AP4
			}
		} else if (tile->terrain == core::tactics::Terrain::Plain && !tile->blocks) {
			++walkable_land;
			ASSERT_TRUE(field.board.passable(pos));
		}
	}
	ASSERT_TRUE(deep_water > 0);
	ASSERT_TRUE(shallow_water > 0);
	ASSERT_TRUE(walkable_land > 0);

	// 水域采样对应的六边形仍然存在（地形 Water 保留），只是深水被 blocks 挡住。
	ASSERT_TRUE(deep_water + shallow_water >= 8);
	// 玩家部署格全部可走（不会被水 / 岩挡死）。
	for (uint8_t index = 0; index < field.player_deploy_count; ++index) {
		ASSERT_TRUE(field.board.passable(field.player_deploy[index]));
	}
}

TEST_CASE(tactics_field, height_is_smooth_in_deploy_zones) {
	for (uint8_t domain_index = 0; domain_index < static_cast<uint8_t>(core::data::Domain::Count);
		 ++domain_index) {
		for (uint8_t size_index = 0; size_index < static_cast<uint8_t>(FieldSize::Count); ++size_index) {
			for (uint64_t seed = 0; seed < 6; ++seed) {
				const FieldRequest request = hunt_request(
					seed * 0x9E37ull + domain_index * 17u + size_index,
					static_cast<core::data::Domain>(domain_index),
					static_cast<FieldSize>(size_index)
				);
				const auto generated = core::tactics::generate_battlefield(request);
				ASSERT_OK(generated);
				ASSERT_TRUE(deploy_height_spread_within_one(
					generated->board,
					std::span<const HexPos>{
						generated->player_deploy.data(),
						generated->player_deploy_count
					},
					generated->player_deploy_count
				));
				ASSERT_TRUE(deploy_height_spread_within_one(
					generated->board,
					std::span<const HexPos>{
						generated->enemy_deploy.data(),
						generated->enemy_deploy_count
					},
					generated->enemy_deploy_count
				));
			}
		}
	}
	// 大地图采样（含山地 / 水域）同样保证部署区高度平滑。
	core::world::WorldMap map;
	ASSERT_TRUE(generate_test_map(map, 0x1E16ull));
	for (uint64_t seed = 0; seed < 8; ++seed) {
		FieldRequest request =
			hunt_request(seed + 0x8800ull, core::data::Domain::VerdantForest, FieldSize::Medium);
		request.map = &map;
		request.world_center = core::TilePos{
			.x = 4 + static_cast<int32_t>(seed * 5ull),
			.y = 6 + static_cast<int32_t>(seed * 4ull),
		};
		const auto generated = core::tactics::generate_battlefield(request);
		ASSERT_OK(generated);
		ASSERT_TRUE(deploy_height_spread_within_one(
			generated->board,
			std::span<const HexPos>{generated->player_deploy.data(), generated->player_deploy_count},
			generated->player_deploy_count
		));
		ASSERT_TRUE(deploy_height_spread_within_one(
			generated->board,
			std::span<const HexPos>{generated->enemy_deploy.data(), generated->enemy_deploy_count},
			generated->enemy_deploy_count
		));
	}
}

TEST_CASE(tactics_field, dungeon_has_two_or_three_layers) {
	const std::array<uint8_t, 4> requested_layers{{1u, 2u, 3u, 5u}};
	for (const uint8_t requested : requested_layers) {
		const uint8_t expected = requested <= 2u ? 2u : 3u;
		const FieldRequest request =
			dungeon_request(0x0D00ull + requested, core::data::Domain::VerdantForest, FieldSize::Medium, requested);
		const auto generated = core::tactics::generate_dungeon(request);
		ASSERT_OK(generated);
		ASSERT_EQ(generated->layer_count, expected);
		const FieldSizeSpec spec = core::tactics::field_size_spec(request.size);
		for (uint8_t layer = 0; layer < generated->layer_count; ++layer) {
			const Battlefield& field = generated->layers[layer];
			ASSERT_TRUE(field.kind == BattleKind::Dungeon);
			ASSERT_EQ(field.layer, layer);
			ASSERT_EQ(field.layers, expected);
			ASSERT_EQ(field.board.width(), spec.width);
			ASSERT_EQ(field.board.height(), spec.height);
			ASSERT_TRUE(field.player_deploy_count >= core::tactics::FIELD_DEPLOY_MIN);
			ASSERT_TRUE(field.enemy_deploy_count >= core::tactics::FIELD_DEPLOY_MIN);
			ASSERT_TRUE(field.objective_count >= 1);
			ASSERT_TRUE(core::tactics::battlefield_connected(field));
		}
	}
	// 围猎（generate_battlefield + Dungeon kind）单层也 clamp 到 2 层。
	const FieldRequest single =
		dungeon_request(0x0D01ull, core::data::Domain::BlightWaste, FieldSize::Small, 1);
	const auto field = core::tactics::generate_battlefield(single);
	ASSERT_OK(field);
	ASSERT_EQ(field->layers, uint8_t{2});
	ASSERT_EQ(field->layer, uint8_t{0});
}

TEST_CASE(tactics_field, dungeon_layers_are_independent) {
	const FieldRequest request =
		dungeon_request(0x1D3ull, core::data::Domain::BlightWaste, FieldSize::Medium, 3);
	const auto generated = core::tactics::generate_dungeon(request);
	ASSERT_OK(generated);
	ASSERT_EQ(generated->layer_count, uint8_t{3});

	const std::array<uint64_t, 3> hashes{{
		field_hash(generated->layers[0]),
		field_hash(generated->layers[1]),
		field_hash(generated->layers[2]),
	}};
	ASSERT_NE(hashes[0], hashes[1]);
	ASSERT_NE(hashes[0], hashes[2]);
	ASSERT_NE(hashes[1], hashes[2]);

	for (uint8_t layer = 0; layer < generated->layer_count; ++layer) {
		ASSERT_TRUE(core::tactics::battlefield_connected(generated->layers[layer]));
		ASSERT_TRUE(deploy_height_spread_within_one(
			generated->layers[layer].board,
			std::span<const HexPos>{
				generated->layers[layer].player_deploy.data(),
				generated->layers[layer].player_deploy_count
			},
			generated->layers[layer].player_deploy_count
		));
	}

	// 层号越深：敌方部署越靠近玩家侧（每层左移 2 列）。
	for (uint8_t layer = 1; layer < 3; ++layer) {
		const int32_t layer_zero_column = core::hex_offset_col(generated->layers[0].enemy_deploy[0]);
		const int32_t layer_column = core::hex_offset_col(generated->layers[layer].enemy_deploy[0]);
		ASSERT_EQ(layer_zero_column - layer_column, 2 * static_cast<int32_t>(layer));
	}
	// 层号越深：目标格更多（撤离 + 宝箱）。
	ASSERT_EQ(generated->layers[0].objective_count, uint8_t{1});
	ASSERT_EQ(generated->layers[1].objective_count, uint8_t{2});
	ASSERT_EQ(generated->layers[2].objective_count, uint8_t{2});
}

TEST_CASE(tactics_field, field_stats_match_bfs) {
	for (uint8_t domain_index = 0; domain_index < static_cast<uint8_t>(core::data::Domain::Count);
		 ++domain_index) {
		for (uint64_t seed = 0; seed < 4; ++seed) {
			const FieldRequest request = hunt_request(
				seed + 0x5700ull,
				static_cast<core::data::Domain>(domain_index),
				static_cast<FieldSize>(seed % 3u)
			);
			const auto generated = core::tactics::generate_battlefield(request);
			ASSERT_OK(generated);
			const Battlefield& field = *generated;
			const FieldStats stats = core::tactics::field_stats(field);

			const uint16_t walkable = independent_walkable(field.board);
			ASSERT_EQ(stats.walkable, walkable);
			ASSERT_EQ(
				stats.blocked,
				static_cast<uint16_t>(field.board.tiles().size() - static_cast<std::size_t>(walkable))
			);

			ASSERT_TRUE(field.player_deploy_count > 0);
			const IndependentReach reach =
				independent_reach(field.board, field.player_deploy[0]);
			ASSERT_EQ(stats.reachable, reach.count);
			// 生成器保证全部可站立格单连通：可达 == 可站立。
			ASSERT_EQ(stats.reachable, stats.walkable);

			bool objectives_reachable = field.objective_count > 0;
			for (uint8_t index = 0; index < field.objective_count; ++index) {
				if (!field.board.passable(field.objectives[index])
					|| reach.visited[independent_flat(field.board, field.objectives[index])] == 0) {
					objectives_reachable = false;
				}
			}
			ASSERT_EQ(stats.objectives_reachable, objectives_reachable);
		}
	}
}

TEST_CASE(tactics_field, generation_time_budget) {
	core::world::WorldMap map;
	ASSERT_TRUE(generate_test_map(map, 0x24B0Bull));

	FieldRequest request = hunt_request(1, core::data::Domain::GreatMarsh, FieldSize::Large);
	request.map = &map;
	request.world_center = core::TilePos{.x = 24, .y = 24};
	constexpr int32_t HUNT_ITERATIONS = 32;
	const auto hunt_started = std::chrono::steady_clock::now();
	for (int32_t iteration = 0; iteration < HUNT_ITERATIONS; ++iteration) {
		request.seed = 0x1000ull + static_cast<uint64_t>(iteration);
		const auto generated = core::tactics::generate_battlefield(request);
		ASSERT_OK(generated);
	}
	const auto hunt_elapsed = std::chrono::steady_clock::now() - hunt_started;
	const double hunt_ms_per_field =
		std::chrono::duration<double, std::milli>(hunt_elapsed).count()
		/ static_cast<double>(HUNT_ITERATIONS);
	ASSERT_TRUE(hunt_ms_per_field <= 10.0);

	FieldRequest dungeon = dungeon_request(1, core::data::Domain::BlightWaste, FieldSize::Large, 3);
	dungeon.map = &map;
	dungeon.world_center = core::TilePos{.x = 24, .y = 24};
	constexpr int32_t DUNGEON_ITERATIONS = 8;
	const auto dungeon_started = std::chrono::steady_clock::now();
	for (int32_t iteration = 0; iteration < DUNGEON_ITERATIONS; ++iteration) {
		dungeon.seed = 0x2000ull + static_cast<uint64_t>(iteration);
		const auto generated = core::tactics::generate_dungeon(dungeon);
		ASSERT_OK(generated);
		ASSERT_EQ(generated->layer_count, uint8_t{3});
	}
	const auto dungeon_elapsed = std::chrono::steady_clock::now() - dungeon_started;
	const double dungeon_ms_per_field =
		std::chrono::duration<double, std::milli>(dungeon_elapsed).count()
		/ static_cast<double>(DUNGEON_ITERATIONS * 3);
	ASSERT_TRUE(dungeon_ms_per_field <= 10.0);
}

TEST_CASE(tactics_field, same_seed_across_domains_produces_domain_flavored_terrain) {
	const FlavorCounts spirit_vein = flavor_counts(core::data::Domain::SpiritVein);
	const FlavorCounts blight_waste = flavor_counts(core::data::Domain::BlightWaste);

	// 灵脉：灵气（用地形高低 + 积水代理）多、高地多；瘴渊：毒雾多、积水少。
	ASSERT_TRUE(spirit_vein.soaked > blight_waste.soaked);
	ASSERT_TRUE(blight_waste.poisoned > spirit_vein.poisoned);
	ASSERT_TRUE(spirit_vein.hills > blight_waste.hills);

	// 同一种子下两域布局必然不同。
	const auto spirit_field =
		core::tactics::generate_battlefield(hunt_request(0x5A11Eull, core::data::Domain::SpiritVein, FieldSize::Medium));
	const auto blight_field =
		core::tactics::generate_battlefield(hunt_request(0x5A11Eull, core::data::Domain::BlightWaste, FieldSize::Medium));
	ASSERT_OK(spirit_field);
	ASSERT_OK(blight_field);
	ASSERT_NE(field_hash(*spirit_field), field_hash(*blight_field));

	// layout 有效时以交战点实际所属域为准（世界真值优先）：
	// 全 SpiritVein 的 DomainLayout + domain=BlightWaste 必须与显式 domain=SpiritVein 逐位一致。
	core::world::WorldMap map;
	ASSERT_TRUE(generate_test_map(map, 0x1A406ull));
	core::world::DomainLayout layout;
	layout.reset(48u, 48u);
	for (int32_t y = 0; y < 48; ++y) {
		for (int32_t x = 0; x < 48; ++x) {
			layout.set_domain_at(core::TilePos{.x = x, .y = y}, core::data::Domain::SpiritVein);
		}
	}
	FieldRequest with_layout =
		hunt_request(0x5A11Eull, core::data::Domain::BlightWaste, FieldSize::Medium);
	with_layout.map = &map;
	with_layout.layout = &layout;
	with_layout.world_center = core::TilePos{.x = 24, .y = 24};
	FieldRequest explicit_domain = with_layout;
	explicit_domain.domain = core::data::Domain::SpiritVein;
	explicit_domain.layout = nullptr;
	const auto layout_field = core::tactics::generate_battlefield(with_layout);
	const auto domain_field = core::tactics::generate_battlefield(explicit_domain);
	ASSERT_OK(layout_field);
	ASSERT_OK(domain_field);
	ASSERT_EQ(field_hash(*layout_field), field_hash(*domain_field));
	ASSERT_TRUE(core::tactics::battlefield_connected(*layout_field));
}
