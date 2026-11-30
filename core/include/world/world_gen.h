#pragma once

// 世界生成入口 (P1.2): 五域划分 -> 区内 PCG -> 灵煞场 -> 出生点保底 -> 邻族落点.

#include "base/error.h"
#include "data/defs_common.h"
#include "world/region_types.h"
#include "world/spawn_guarantee.h"
#include "world/world_map.h"

#include <array>
#include <cstdint>
#include <expected>

namespace core::world {

struct WorldGenConfig {
	uint32_t width = 192;
	uint32_t height = 192;
	uint64_t seed = 0;
	core::data::Domain player_domain = core::data::Domain::FertilePlains;
	uint8_t neighbor_count = 2; // 2..3 (plan §0 Q6)
	bool randomize_player_domain = false; // 随机出生域额外 +25 气运（P1.7 处理气运）
};

struct WorldGenNeighbor {
	core::data::Domain domain{};
	TilePos spawn{};
};

struct WorldGenResult {
	core::data::Domain player_domain{};
	TilePos player_spawn{};
	std::array<WorldGenNeighbor, 3> neighbors{};
	uint8_t neighbor_count{};
	DomainLayout layout{};
	SpawnReport spawn_report{};
	uint8_t layout_attempts_used{};
};

// Generates the full overworld into `map` (which is re-initialised) and returns
// the domain ownership + validated spawn points. Deterministic for a given
// config.seed.
[[nodiscard]] std::expected<WorldGenResult, core::Error> generate_world(
	WorldMap& map,
	const WorldGenConfig& config
) noexcept;

// Partitions the map into five domains: jittered Voronoi seeds + noise-warped
// borders. Exposed separately for tests and for the renderer/debug tools.
[[nodiscard]] std::expected<DomainLayout, core::Error> partition_domains(
	uint32_t width,
	uint32_t height,
	uint64_t seed
) noexcept;

// Applies the per-domain terrain bias (marsh wetlands, blight saturation,
// spirit qi enrichment, ...) and the qi/blight field initialisation.
void apply_domain_terrain_bias(WorldMap& map, const DomainLayout& layout, uint64_t seed) noexcept;

} // namespace core::world
