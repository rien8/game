// 世界生成编排 (P1.2): 五域划分 -> 区内地形偏置 -> 玩家出生点保底 -> AI 邻族落点.

#include "world/world_gen.h"

#include "base/rng.h"
#include "data/defs_common.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <expected>
#include <utility>

namespace core::world {

namespace {

constexpr uint8_t MIN_NEIGHBORS = 2; // plan §0 Q6: 2~3 个 AI 邻族
constexpr uint8_t MAX_NEIGHBORS = 3;
constexpr uint32_t MIN_SPAWN_DISTANCE = 24;
constexpr uint32_t RELAXED_SPAWN_DISTANCE = 12;
constexpr uint32_t MIN_SIDE = 64;
constexpr uint32_t MAX_SIDE = 1024;

} // namespace

std::expected<WorldGenResult, core::Error> generate_world(
	WorldMap& map,
	const WorldGenConfig& config
) noexcept {
	if (config.width < MIN_SIDE || config.height < MIN_SIDE || config.width > MAX_SIDE ||
		config.height > MAX_SIDE) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (static_cast<std::size_t>(config.player_domain) >=
		static_cast<std::size_t>(core::data::Domain::Count)) {
		return std::unexpected{core::Error::InvalidArgument};
	}

	const auto generated = map.generate(config.width, config.height, config.seed);
	if (!generated) {
		return std::unexpected{core::Error::GenerationFailed};
	}

	core::Rng rng = core::Rng::from_stream(config.seed ^ 0x9F3A17C5ull, core::RngStream::Terrain);

	core::data::Domain player_domain = config.player_domain;
	if (config.randomize_player_domain) {
		player_domain = static_cast<core::data::Domain>(
			rng.below(static_cast<uint32_t>(core::data::Domain::Count))
		);
	}

	auto layout_result = partition_domains(config.width, config.height, config.seed);
	if (!layout_result) {
		return std::unexpected{core::Error::GenerationFailed};
	}

	WorldGenResult result{};
	result.player_domain = player_domain;
	result.layout = std::move(*layout_result);
	result.layout_attempts_used = 1;

	apply_domain_terrain_bias(map, result.layout, config.seed);

	const auto player_spawn = place_player_spawn(
		map,
		result.layout,
		player_domain,
		rng,
		result.spawn_report
	);
	if (!player_spawn) {
		return std::unexpected{core::Error::GenerationFailed};
	}
	result.player_spawn = player_spawn->pos;

	// Neighbour domains: every domain except the player's, deterministically shuffled.
	std::array<core::data::Domain, static_cast<std::size_t>(core::data::Domain::Count)> candidates{};
	std::size_t candidate_count = 0;
	for (std::size_t index = 0; index < candidates.size(); ++index) {
		const auto domain = static_cast<core::data::Domain>(index);
		if (domain != player_domain) {
			candidates[candidate_count++] = domain;
		}
	}
	for (std::size_t index = candidate_count; index > 1; --index) {
		const std::size_t swap_with = rng.below(static_cast<uint32_t>(index));
		std::swap(candidates[index - 1], candidates[swap_with]);
	}

	const uint8_t wanted = static_cast<uint8_t>(
		std::clamp(config.neighbor_count, MIN_NEIGHBORS, MAX_NEIGHBORS)
	);

	std::array<TilePos, 4> taken{};
	taken[0] = result.player_spawn;
	uint8_t taken_count = 1;

	for (std::size_t index = 0; index < candidate_count && result.neighbor_count < wanted; ++index) {
		const core::data::Domain domain = candidates[index];
		NeighborSpawnRules rules{.min_distance_between_spawns = MIN_SPAWN_DISTANCE};
		auto spawn = place_neighbor_spawn(map, result.layout, domain, rng, rules, taken, taken_count);
		if (!spawn) {
			rules.min_distance_between_spawns = RELAXED_SPAWN_DISTANCE;
			spawn = place_neighbor_spawn(map, result.layout, domain, rng, rules, taken, taken_count);
		}
		if (!spawn) {
			continue;
		}
		result.neighbors[result.neighbor_count] = WorldGenNeighbor{
			.domain = domain,
			.spawn = spawn->pos,
		};
		taken[taken_count++] = spawn->pos;
		++result.neighbor_count;
	}

	if (result.neighbor_count < MIN_NEIGHBORS) {
		return std::unexpected{core::Error::GenerationFailed};
	}

	map.refresh_after_external_edit();
	return result;
}

} // namespace core::world
