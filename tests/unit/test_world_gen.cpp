// world generation: domain partition, terrain bias, spawn guarantee (P1.2).

#include "base/rng.h"
#include "data/defs_common.h"
#include "data/domain_defs.h"
#include "world/map_config.h"
#include "world/region_types.h"
#include "world/spawn_guarantee.h"
#include "world/world_gen.h"
#include "test_framework.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace {

constexpr uint32_t TEST_SIZE = 128;
using core::data::Domain;

struct GeneratedWorld {
	core::world::WorldMap map{};
	core::world::WorldGenResult result{};
};

[[nodiscard]] bool generate_for(Domain domain, uint64_t seed, GeneratedWorld& out) {
	core::world::WorldGenConfig config{};
	config.width = TEST_SIZE;
	config.height = TEST_SIZE;
	config.seed = seed;
	config.player_domain = domain;
	config.neighbor_count = 2;
	auto result = core::world::generate_world(out.map, config);
	if (!result) {
		return false;
	}
	out.result = std::move(*result);
	return true;
}

} // namespace

TEST_CASE(world, partition_assigns_every_tile_to_one_of_five_domains) {
	const auto layout = core::world::partition_domains(TEST_SIZE, TEST_SIZE, 42ull);
	ASSERT_OK(layout);
	ASSERT_EQ(layout->width(), TEST_SIZE);
	ASSERT_EQ(layout->height(), TEST_SIZE);
	ASSERT_EQ(layout->regions().size(), 5u);

	// Rebalance gives every domain exactly its target share: 20% +-1 tile.
	const uint64_t total = static_cast<uint64_t>(TEST_SIZE) * TEST_SIZE;
	std::array<uint32_t, 5> counts{};
	for (uint32_t y = 0; y < TEST_SIZE; ++y) {
		for (uint32_t x = 0; x < TEST_SIZE; ++x) {
			const std::size_t slot = layout->domain_index_at(
				core::TilePos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)}
			);
			ASSERT_TRUE(slot < counts.size());
			++counts[slot];
		}
	}
	uint32_t sum = 0;
	for (std::size_t slot = 0; slot < counts.size(); ++slot) {
		sum += counts[slot];
		const uint64_t target = total / counts.size() + (slot < total % counts.size() ? 1u : 0u);
		ASSERT_EQ(static_cast<uint64_t>(counts[slot]), target);
	}
	ASSERT_EQ(static_cast<uint64_t>(sum), total);
}

TEST_CASE(world, partition_is_deterministic_per_seed) {
	const auto first = core::world::partition_domains(TEST_SIZE, TEST_SIZE, 777ull);
	const auto second = core::world::partition_domains(TEST_SIZE, TEST_SIZE, 777ull);
	ASSERT_OK(first);
	ASSERT_OK(second);
	ASSERT_EQ(first->tile_domains().size(), second->tile_domains().size());
	for (std::size_t index = 0; index < first->tile_domains().size(); ++index) {
		ASSERT_EQ(first->tile_domains()[index], second->tile_domains()[index]);
	}

	const auto different = core::world::partition_domains(TEST_SIZE, TEST_SIZE, 778ull);
	ASSERT_OK(different);
	uint32_t differences = 0;
	for (std::size_t index = 0; index < first->tile_domains().size(); ++index) {
		if (first->tile_domains()[index] != different->tile_domains()[index]) {
			++differences;
		}
	}
	ASSERT_TRUE(differences > 0);
}

TEST_CASE(world, terrain_bias_applies_domain_character) {
	// Compare qi/blight sampled inside two very different domains.
	core::world::WorldMap map;
	core::world::WorldGenConfig config{};
	config.width = TEST_SIZE;
	config.height = TEST_SIZE;
	config.seed = 2024ull;
	config.player_domain = Domain::FertilePlains;
	config.neighbor_count = 2;
	const auto result = core::world::generate_world(map, config);
	ASSERT_OK(result);

	auto average_for = [&](Domain domain, float core::world::MapTile::*field) -> double {
		double sum = 0.0;
		uint32_t count = 0;
		for (uint32_t y = 0; y < TEST_SIZE; ++y) {
			for (uint32_t x = 0; x < TEST_SIZE; ++x) {
				if (result->layout.domain_at(core::TilePos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)}) !=
					domain) {
					continue;
				}
				sum += static_cast<double>(map.tile_at(static_cast<int32_t>(x), static_cast<int32_t>(y)).*field);
				++count;
			}
		}
		return count == 0 ? 0.0 : sum / static_cast<double>(count);
	};

	const double vein_qi = average_for(Domain::SpiritVein, &core::world::MapTile::qi);
	const double blight_qi = average_for(Domain::BlightWaste, &core::world::MapTile::qi);
	const double vein_blight = average_for(Domain::SpiritVein, &core::world::MapTile::blight);
	const double blight_blight = average_for(Domain::BlightWaste, &core::world::MapTile::blight);
	const double plains_blight = average_for(Domain::FertilePlains, &core::world::MapTile::blight);

	ASSERT_TRUE(vein_qi > blight_qi);
	ASSERT_TRUE(blight_blight > vein_blight);
	ASSERT_TRUE(blight_blight > plains_blight);
}

TEST_CASE(world, spawn_guarantee_holds_for_every_domain) {
	for (std::size_t domain_index = 0; domain_index < 5; ++domain_index) {
		const auto domain = static_cast<Domain>(domain_index);
		GeneratedWorld world;
		ASSERT_TRUE(generate_for(domain, 1000ull + domain_index, world));

		// Player spawn: inside its domain, on passable land, all hard requirements met.
		ASSERT_TRUE(world.result.layout.domain_at(world.result.player_spawn) == domain);
		ASSERT_TRUE(core::world::meets_spawn_requirements(
			world.map,
			world.result.layout,
			domain,
			world.result.player_spawn
		));
		const core::world::MapTile& tile =
			world.map.tile_at(world.result.player_spawn.x, world.result.player_spawn.y);
		ASSERT_TRUE(tile.biome != core::world::Biome::Water);

		// Carving stays inside the gate budget (<= 3 ops) and never loops.
		ASSERT_TRUE(world.result.spawn_report.carves_applied <= 3u);
		ASSERT_TRUE(world.result.spawn_report.candidates_tried <= 8u);

		// 2~3 AI neighbours, each in a different domain, away from the player.
		ASSERT_TRUE(world.result.neighbor_count >= 2 && world.result.neighbor_count <= 3);
		for (std::size_t index = 0; index < world.result.neighbor_count; ++index) {
			const auto& neighbor = world.result.neighbors[index];
			ASSERT_TRUE(neighbor.domain != domain);
			ASSERT_TRUE(world.result.layout.domain_at(neighbor.spawn) == neighbor.domain);
			ASSERT_TRUE(core::tile_chebyshev(neighbor.spawn, world.result.player_spawn) > 12);
			const core::world::MapTile& neighbor_tile =
				world.map.tile_at(neighbor.spawn.x, neighbor.spawn.y);
			ASSERT_TRUE(neighbor_tile.biome != core::world::Biome::Water);
			for (std::size_t other = index + 1; other < world.result.neighbor_count; ++other) {
				ASSERT_TRUE(neighbor.domain != world.result.neighbors[other].domain);
			}
		}
	}
}

TEST_CASE(world, generation_is_deterministic_per_seed) {
	GeneratedWorld first;
	GeneratedWorld second;
	ASSERT_TRUE(generate_for(Domain::VerdantForest, 4242ull, first));
	ASSERT_TRUE(generate_for(Domain::VerdantForest, 4242ull, second));

	ASSERT_TRUE(first.result.player_spawn == second.result.player_spawn);
	ASSERT_EQ(first.result.neighbor_count, second.result.neighbor_count);
	for (std::size_t index = 0; index < first.result.neighbor_count; ++index) {
		ASSERT_TRUE(first.result.neighbors[index].spawn == second.result.neighbors[index].spawn);
		ASSERT_TRUE(first.result.neighbors[index].domain == second.result.neighbors[index].domain);
	}
	ASSERT_EQ(first.result.spawn_report.carves_applied, second.result.spawn_report.carves_applied);

	// Same seed => identical terrain across the two maps.
	for (uint32_t y = 0; y < TEST_SIZE; y += 7) {
		for (uint32_t x = 0; x < TEST_SIZE; x += 7) {
			ASSERT_EQ(
				static_cast<unsigned>(first.map.tile_at(static_cast<int32_t>(x), static_cast<int32_t>(y)).biome),
				static_cast<unsigned>(second.map.tile_at(static_cast<int32_t>(x), static_cast<int32_t>(y)).biome)
			);
		}
	}
}
