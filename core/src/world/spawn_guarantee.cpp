// 出生点保底校验与局部地形雕刻 (plan §2.1).
//
// Strategy: carving is *constructive*. Every op directly creates the feature the
// validator checks, so a carved candidate always passes validation -- that is
// what makes "所有难度前 30 天存活率 100%" achievable without balance luck.
//
// Cost: at most 3 carve ops per domain (one atomic site op + an optional blight
// clean-up), matching the P1.2 gate "雕刻次数 ≤ 3".

#include "world/spawn_guarantee.h"

#include "data/domain_defs.h"
#include "world/map_config.h"
#include "world/map_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

namespace core::world {

namespace {

using core::data::Domain;
using core::data::SpawnTemplate;

constexpr uint32_t MAX_CANDIDATES = 16;
constexpr uint32_t SAMPLE_TRIES = 512;
constexpr int32_t MAP_MARGIN = 4;
constexpr float SAFE_BLIGHT = 55.0f;

[[nodiscard]] bool is_land_passable(const MapTile& tile) noexcept {
	return tile.biome != Biome::Water && biome_spec(tile.biome).passable;
}

[[nodiscard]] int32_t clamp_axis(int32_t value, int32_t limit) noexcept {
	if (limit <= 0) {
		return 0;
	}
	return std::clamp(value, int32_t{0}, limit - 1);
}

[[nodiscard]] TilePos clamp_to_map(TilePos pos, const WorldMap& map) noexcept {
	return TilePos{
		.x = clamp_axis(pos.x, static_cast<int32_t>(map.width())),
		.y = clamp_axis(pos.y, static_cast<int32_t>(map.height())),
	};
}

// Iterates a Chebyshev square (including the centre) and calls visit only for
// in-bounds tiles.
template <typename Visitor>
void for_each_square(const WorldMap& map, TilePos center, int32_t radius, Visitor&& visit) {
	for (int32_t dy = -radius; dy <= radius; ++dy) {
		for (int32_t dx = -radius; dx <= radius; ++dx) {
			const TilePos pos{.x = center.x + dx, .y = center.y + dy};
			if (tile_in_bounds(pos, static_cast<int32_t>(map.width()), static_cast<int32_t>(map.height()))) {
				visit(pos, dx, dy);
			}
		}
	}
}

template <typename Visitor>
void for_each_ring(const WorldMap& map, TilePos center, int32_t radius, Visitor&& visit) {
	for (int32_t dy = -radius; dy <= radius; ++dy) {
		for (int32_t dx = -radius; dx <= radius; ++dx) {
			if (std::max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy) != radius) {
				continue;
			}
			const TilePos pos{.x = center.x + dx, .y = center.y + dy};
			if (tile_in_bounds(pos, static_cast<int32_t>(map.width()), static_cast<int32_t>(map.height()))) {
				visit(pos);
			}
		}
	}
}

[[nodiscard]] uint32_t count_water_within(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	uint32_t count = 0;
	for_each_square(map, center, radius, [&](TilePos pos, int32_t, int32_t) {
		if (map.tile_at(pos.x, pos.y).biome == Biome::Water) {
			++count;
		}
	});
	return count;
}

[[nodiscard]] uint32_t count_water_in_ring(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	uint32_t count = 0;
	for_each_ring(map, center, radius, [&](TilePos pos) {
		if (map.tile_at(pos.x, pos.y).biome == Biome::Water) {
			++count;
		}
	});
	return count;
}

[[nodiscard]] uint32_t count_lush_within(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	uint32_t count = 0;
	for_each_square(map, center, radius, [&](TilePos pos, int32_t, int32_t) {
		if (map.tile_at(pos.x, pos.y).biome == Biome::LushGrassland) {
			++count;
		}
	});
	return count;
}

// Water tile that touches at least one non-water tile == shallow fishing/reed water.
[[nodiscard]] uint32_t count_shallow_water_within(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	uint32_t count = 0;
	for_each_square(map, center, radius, [&](TilePos pos, int32_t, int32_t) {
		if (map.tile_at(pos.x, pos.y).biome != Biome::Water) {
			return;
		}
		for (const TilePos& offset : TILE_CARDINALS) {
			const TilePos neighbor{.x = pos.x + offset.x, .y = pos.y + offset.y};
			if (!tile_in_bounds(neighbor, static_cast<int32_t>(map.width()), static_cast<int32_t>(map.height()))) {
				continue;
			}
			if (map.tile_at(neighbor.x, neighbor.y).biome != Biome::Water) {
				++count;
				return;
			}
		}
	});
	return count;
}

[[nodiscard]] uint32_t count_flag_within(
	const WorldMap& map,
	TilePos center,
	int32_t radius,
	uint8_t flag
) noexcept {
	uint32_t count = 0;
	for_each_square(map, center, radius, [&](TilePos pos, int32_t, int32_t) {
		if ((map.tile_at(pos.x, pos.y).surface_flags & flag) != 0u) {
			++count;
		}
	});
	return count;
}

[[nodiscard]] uint32_t count_mountain_in_ring(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	uint32_t count = 0;
	for_each_ring(map, center, radius, [&](TilePos pos) {
		if (map.tile_at(pos.x, pos.y).biome == Biome::Mountain) {
			++count;
		}
	});
	return count;
}

[[nodiscard]] uint32_t count_open_in_ring(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	uint32_t count = 0;
	for_each_ring(map, center, radius, [&](TilePos pos) {
		if (map.tile_at(pos.x, pos.y).biome != Biome::Mountain) {
			++count;
		}
	});
	return count;
}

[[nodiscard]] float max_blight_within(const WorldMap& map, TilePos center, int32_t radius) noexcept {
	float worst = 0.0f;
	for_each_square(map, center, radius, [&](TilePos pos, int32_t, int32_t) {
		worst = std::max(worst, map.tile_at(pos.x, pos.y).blight);
	});
	return worst;
}

// --- terrain mutation helpers ----------------------------------------------

void set_biome(MapTile& tile, Biome biome) noexcept {
	tile.biome = biome;
	tile.target_biome = biome;
	const BiomeSpec& spec = biome_spec(biome);
	tile.herb_food = biome == Biome::Water ? 0.0f : spec.max_herb;
	tile.meat_food = biome == Biome::Water ? 0.0f : spec.max_meat;
	if (biome == Biome::Water) {
		tile.moisture = 1.0f;
	}
}

void carve_plains_site(WorldMap& map, TilePos center) noexcept {
	auto tiles = map.tiles_mutable();
	const uint32_t width = map.width();
	const auto tile_mut = [&](TilePos pos) -> MapTile& {
		return tiles[static_cast<std::size_t>(pos.y) * width + static_cast<std::size_t>(pos.x)];
	};

	// 引水成河：向东开一条 3 格水道（3 格内必有淡水河）。
	for (int32_t step = 1; step <= 3; ++step) {
		const TilePos pos = clamp_to_map(TilePos{.x = center.x + step, .y = center.y}, map);
		MapTile& tile = tile_mut(pos);
		set_biome(tile, Biome::Water);
		tile.qi = std::min(100.0f, tile.qi + 4.0f);
	}
	// 铺肥沃黑土：十字形 4 格富饶草地。
	constexpr std::array<TilePos, 4> FERTILE_OFFSETS = {{
		{.x = 1, .y = 0},
		{.x = -1, .y = 0},
		{.x = 0, .y = 1},
		{.x = 0, .y = -1},
	}};
	for (const TilePos& offset : FERTILE_OFFSETS) {
		const TilePos pos = clamp_to_map(TilePos{.x = center.x + offset.x, .y = center.y + offset.y}, map);
		MapTile& tile = tile_mut(pos);
		set_biome(tile, Biome::LushGrassland);
		tile.moisture = 0.85f;
	}
}

void carve_forest_site(WorldMap& map, TilePos center) noexcept {
	auto tiles = map.tiles_mutable();
	const int32_t width = static_cast<int32_t>(map.width());

	// 围山成谷：半径 3 的山环，只在 +x 侧留 2 格窄口。
	for_each_ring(map, center, 3, [&](TilePos pos) {
		const bool gate = (pos.x == center.x + 3) && (pos.y == center.y - 1 || pos.y == center.y);
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * static_cast<std::size_t>(width) +
							 static_cast<std::size_t>(pos.x)];
		if (gate) {
			set_biome(tile, Biome::Forest);
		} else {
			set_biome(tile, Biome::Mountain);
			tile.elevation = std::max(tile.elevation, 0.82f);
		}
	});
	// 谷内林草。
	for_each_square(map, center, 2, [&](TilePos pos, int32_t, int32_t) {
		if (pos == center) {
			return;
		}
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * static_cast<std::size_t>(width) +
							 static_cast<std::size_t>(pos.x)];
		if (tile.biome != Biome::Mountain) {
			set_biome(tile, Biome::Forest);
		}
	});
	// 山泉：半径 1 的一格水。
	{
		const TilePos spring = clamp_to_map(TilePos{.x = center.x - 1, .y = center.y}, map);
		set_biome(tiles[static_cast<std::size_t>(spring.y) * static_cast<std::size_t>(width) +
						static_cast<std::size_t>(spring.x)],
				  Biome::Water);
	}
	// 露天矿脉：两格带 ORE_DEPOSIT 的山体。
	constexpr std::array<TilePos, 2> ORE_OFFSETS = {{
		{.x = -3, .y = 0},
		{.x = 0, .y = -3},
	}};
	for (const TilePos& offset : ORE_OFFSETS) {
		const TilePos pos = clamp_to_map(TilePos{.x = center.x + offset.x, .y = center.y + offset.y}, map);
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * static_cast<std::size_t>(width) +
							 static_cast<std::size_t>(pos.x)];
		set_biome(tile, Biome::Mountain);
		tile.surface_flags = static_cast<uint8_t>(tile.surface_flags | SurfaceFlag::ORE_DEPOSIT);
		tile.elevation = std::max(tile.elevation, 0.8f);
	}
}

void carve_marsh_site(WorldMap& map, TilePos center) noexcept {
	auto tiles = map.tiles_mutable();
	const uint32_t width = map.width();
	// 沙洲：半径 1 陆地，半径 2 全部环水。
	for_each_square(map, center, 1, [&](TilePos pos, int32_t, int32_t) {
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * width + static_cast<std::size_t>(pos.x)];
		if (tile.biome != Biome::Water) {
			set_biome(tile, Biome::LushGrassland);
			tile.moisture = 1.0f;
		}
	});
	for_each_ring(map, center, 2, [&](TilePos pos) {
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * width + static_cast<std::size_t>(pos.x)];
		set_biome(tile, Biome::Water);
	});
}

void carve_vein_site(WorldMap& map, TilePos center) noexcept {
	auto tiles = map.tiles_mutable();
	const uint32_t width = map.width();
	// 上古结界：半径 2 内的每一格都挂 SANCTUARY（妖兽畏惧上古威压）。
	for_each_square(map, center, 2, [&](TilePos pos, int32_t, int32_t) {
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * width + static_cast<std::size_t>(pos.x)];
		if (tile.biome == Biome::Water) {
			set_biome(tile, Biome::LushGrassland);
		}
		tile.surface_flags = static_cast<uint8_t>(tile.surface_flags | SurfaceFlag::SANCTUARY);
		tile.qi = 100.0f;
	});
}

void carve_blight_site(WorldMap& map, TilePos center) noexcept {
	auto tiles = map.tiles_mutable();
	const uint32_t width = map.width();
	constexpr std::array<TilePos, 3> RELIC_OFFSETS = {{
		{.x = 2, .y = 2},
		{.x = -2, .y = 3},
		{.x = 3, .y = -2},
	}};
	for (const TilePos& offset : RELIC_OFFSETS) {
		const TilePos pos = clamp_to_map(TilePos{.x = center.x + offset.x, .y = center.y + offset.y}, map);
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * width + static_cast<std::size_t>(pos.x)];
		if (tile.biome == Biome::Water) {
			set_biome(tile, Biome::Wasteland);
		}
		tile.surface_flags = static_cast<uint8_t>(tile.surface_flags | SurfaceFlag::RELIC_SITE);
		tile.blight = std::max(tile.blight, 40.0f); // 遗骸自带煞气，挖完需净煞
	}
	// 地热温泉眼：洁净水源 + 微量食物苔藓。
	{
		const TilePos spring = clamp_to_map(TilePos{.x = center.x - 2, .y = center.y}, map);
		MapTile& tile = tiles[static_cast<std::size_t>(spring.y) * width + static_cast<std::size_t>(spring.x)];
		if (tile.biome == Biome::Water) {
			set_biome(tile, Biome::Wasteland);
		}
		tile.surface_flags = static_cast<uint8_t>(tile.surface_flags | SurfaceFlag::HOT_SPRING);
		tile.herb_food = std::max(tile.herb_food, 6.0f);
		tile.qi = std::max(tile.qi, 35.0f);
	}
}

void clamp_blight_near(WorldMap& map, TilePos center) noexcept {
	auto tiles = map.tiles_mutable();
	const uint32_t width = map.width();
	for_each_square(map, center, 3, [&](TilePos pos, int32_t, int32_t) {
		MapTile& tile = tiles[static_cast<std::size_t>(pos.y) * width + static_cast<std::size_t>(pos.x)];
		tile.blight = std::min(tile.blight, SAFE_BLIGHT);
	});
}

[[nodiscard]] bool carve_site_for_domain(WorldMap& map, Domain domain, TilePos center) noexcept {
	switch (domain_def(domain).spawn_template) {
		case core::data::SpawnTemplateId::PlainsRiver:
			carve_plains_site(map, center);
			return true;
		case core::data::SpawnTemplateId::ForestValley:
			carve_forest_site(map, center);
			return true;
		case core::data::SpawnTemplateId::MarshIsland:
			carve_marsh_site(map, center);
			return true;
		case core::data::SpawnTemplateId::VeinSanctuary:
			carve_vein_site(map, center);
			return true;
		case core::data::SpawnTemplateId::BlightRelics:
			carve_blight_site(map, center);
			return true;
		default:
			return false;
	}
}

// Samples a land tile inside `domain` with enough room for carving.
[[nodiscard]] TilePos sample_domain_land(
	const WorldMap& map,
	const DomainLayout& layout,
	Domain domain,
	core::Rng& rng
) noexcept {
	const int32_t width = static_cast<int32_t>(map.width());
	const int32_t height = static_cast<int32_t>(map.height());
	for (uint32_t attempt = 0; attempt < SAMPLE_TRIES; ++attempt) {
		const TilePos pos{
			.x = static_cast<int32_t>(rng.below(static_cast<uint32_t>(width))),
			.y = static_cast<int32_t>(rng.below(static_cast<uint32_t>(height))),
		};
		if (pos.x < MAP_MARGIN || pos.y < MAP_MARGIN || pos.x >= width - MAP_MARGIN ||
			pos.y >= height - MAP_MARGIN) {
			continue;
		}
		if (layout.domain_at(pos) != domain) {
			continue;
		}
		if (!is_land_passable(map.tile_at(pos.x, pos.y))) {
			continue;
		}
		return pos;
	}
	// Deterministic fallback: first valid tile of the domain in row-major order.
	for (int32_t y = MAP_MARGIN; y < height - MAP_MARGIN; ++y) {
		for (int32_t x = MAP_MARGIN; x < width - MAP_MARGIN; ++x) {
			const TilePos pos{.x = x, .y = y};
			if (layout.domain_at(pos) == domain && is_land_passable(map.tile_at(x, y))) {
				return pos;
			}
		}
	}
	return TilePos{.x = -1, .y = -1};
}

} // namespace

bool meets_spawn_requirements(
	const WorldMap& map,
	const DomainLayout& layout,
	Domain domain,
	TilePos pos
) noexcept {
	const int32_t width = static_cast<int32_t>(map.width());
	const int32_t height = static_cast<int32_t>(map.height());
	if (!tile_in_bounds(pos, width, height)) {
		return false;
	}
	if (!layout.valid() || layout.domain_at(pos) != domain) {
		return false;
	}
	if (!is_land_passable(map.tile_at(pos.x, pos.y))) {
		return false;
	}

	const SpawnTemplate& tpl = spawn_template(domain_def(domain).spawn_template);

	if (tpl.river_within > 0 && count_water_within(map, pos, tpl.river_within) < 1u) {
		return false;
	}
	if (tpl.fertile_tiles_within > 0) {
		const int32_t radius = tpl.fertile_radius > 0 ? tpl.fertile_radius : tpl.river_within;
		if (count_lush_within(map, pos, radius) < tpl.fertile_tiles_within) {
			return false;
		}
	}
	if (tpl.needs_valley) {
		const uint32_t mountains = count_mountain_in_ring(map, pos, 3);
		const uint32_t exits = count_open_in_ring(map, pos, 3);
		if (mountains < 18u) {
			return false;
		}
		if (exits < tpl.valley_exit_min || exits > tpl.valley_exit_max) {
			return false;
		}
	}
	if (tpl.spring_within > 0 && count_water_within(map, pos, tpl.spring_within) < 1u) {
		return false;
	}
	if (tpl.ore_within > 0 && count_flag_within(map, pos, tpl.ore_within, SurfaceFlag::ORE_DEPOSIT) < 1u) {
		return false;
	}
	if (tpl.needs_island) {
		if (count_water_in_ring(map, pos, 2) < 14u) {
			return false;
		}
		if (count_shallow_water_within(map, pos, 4) < tpl.fish_reed_tiles) {
			return false;
		}
	}
	if (tpl.sanctuary_radius > 0 &&
		count_flag_within(map, pos, tpl.sanctuary_radius, SurfaceFlag::SANCTUARY) < 20u) {
		return false;
	}
	if (tpl.relic_sites_within > 0 &&
		count_flag_within(map, pos, tpl.relic_radius, SurfaceFlag::RELIC_SITE) < tpl.relic_sites_within) {
		return false;
	}
	if (tpl.hot_spring_within > 0 &&
		count_flag_within(map, pos, tpl.hot_spring_within, SurfaceFlag::HOT_SPRING) < 1u) {
		return false;
	}
	// Safety floor: the spawn itself must not sit in lethal blight.
	if (max_blight_within(map, pos, 2) > 60.0f) {
		return false;
	}
	return true;
}

std::expected<SpawnCandidate, core::Error> place_player_spawn(
	WorldMap& map,
	const DomainLayout& layout,
	Domain domain,
	Rng& rng,
	SpawnReport& report
) noexcept {
	if (!layout.valid() || map.width() != layout.width() || map.height() != layout.height()) {
		return std::unexpected{core::Error::InvalidArgument};
	}

	for (uint32_t attempt = 0; attempt < MAX_CANDIDATES; ++attempt) {
		++report.candidates_tried;
		const TilePos pos = sample_domain_land(map, layout, domain, rng);
		if (pos.x < 0) {
			continue;
		}
		if (meets_spawn_requirements(map, layout, domain, pos)) {
			return SpawnCandidate{.pos = pos, .domain = domain, .carve_count = 0, .carves = {}};
		}

		SpawnCandidate candidate{.pos = pos, .domain = domain};

		// 1) Atomic site construction for the domain template.
		if (!carve_site_for_domain(map, domain, pos)) {
			++report.candidates_rejected;
			continue;
		}
		candidate.carves[candidate.carve_count++] = SpawnCarve{
			.kind = SpawnCarve::Kind::SiteConstruction,
			.target = pos,
			.radius = 3,
		};
		++report.carves_applied;

		// 2) Blight clean-up only when needed.
		if (max_blight_within(map, pos, 3) > SAFE_BLIGHT) {
			clamp_blight_near(map, pos);
			candidate.carves[candidate.carve_count++] = SpawnCarve{
				.kind = SpawnCarve::Kind::ClearBlight,
				.target = pos,
				.radius = 3,
			};
			++report.carves_applied;
		}

		map.refresh_after_external_edit();

		if (meets_spawn_requirements(map, layout, domain, pos)) {
			return candidate;
		}
		++report.candidates_rejected;
	}

	return std::unexpected{core::Error::GenerationFailed};
}

std::expected<SpawnCandidate, core::Error> place_neighbor_spawn(
	const WorldMap& map,
	const DomainLayout& layout,
	Domain domain,
	Rng& rng,
	const NeighborSpawnRules& rules,
	const std::array<TilePos, 4>& taken_spawns,
	uint8_t taken_count
) noexcept {
	if (!layout.valid() || map.width() != layout.width() || map.height() != layout.height()) {
		return std::unexpected{core::Error::InvalidArgument};
	}

	const int32_t width = static_cast<int32_t>(map.width());
	const int32_t height = static_cast<int32_t>(map.height());

	for (uint32_t attempt = 0; attempt < SAMPLE_TRIES; ++attempt) {
		const TilePos pos{
			.x = static_cast<int32_t>(rng.below(static_cast<uint32_t>(width))),
			.y = static_cast<int32_t>(rng.below(static_cast<uint32_t>(height))),
		};
		if (pos.x < MAP_MARGIN || pos.y < MAP_MARGIN || pos.x >= width - MAP_MARGIN ||
			pos.y >= height - MAP_MARGIN) {
			continue;
		}
		if (layout.domain_at(pos) != domain) {
			continue;
		}
		if (!is_land_passable(map.tile_at(pos.x, pos.y))) {
			continue;
		}
		bool too_close = false;
		for (uint8_t index = 0; index < taken_count && index < taken_spawns.size(); ++index) {
			if (tile_chebyshev(pos, taken_spawns[index]) <
				static_cast<int32_t>(rules.min_distance_between_spawns)) {
				too_close = true;
				break;
			}
		}
		if (too_close) {
			continue;
		}
		return SpawnCandidate{.pos = pos, .domain = domain, .carve_count = 0, .carves = {}};
	}
	return std::unexpected{core::Error::GenerationFailed};
}

} // namespace core::world
