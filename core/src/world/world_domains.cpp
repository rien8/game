// 五域宏观划分 + 区内地形偏置 (P1.2).
//
// Layout: five domain seeds on a jittered regular pentagon around the map centre.
// Tiles are assigned to the nearest seed under a domain-warped metric (organic
// borders), then a deterministic *rebalance* pass moves the least-confident
// boundary tiles from oversized domains to undersized ones. That keeps the five
// shares at exactly 1/5 (+-1 tile) and therefore always inside the gate's
// "20% +-15%" band, without making the five regions look like pie slices.

#include "world/world_gen.h"

#include "base/fixed_types.h"
#include "base/rng.h"
#include "map_noise.h"
#include "world/map_config.h"
#include "world/region_types.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <expected>
#include <vector>

namespace core::world {

namespace {

constexpr uint32_t MIN_MAP_SIDE = 64;
constexpr uint32_t MAX_MAP_SIDE = 1024;
constexpr std::size_t DOMAIN_SLOTS = static_cast<std::size_t>(core::data::Domain::Count);

struct SeedPoint {
	float x = 0.0f;
	float y = 0.0f;
};

struct TileScore {
	float confidence = 0.0f; // second_best_distance - best_distance; low == boundary tile
	uint32_t tile_index = 0;
};

[[nodiscard]] std::size_t tile_index(uint32_t x, uint32_t y, uint32_t width) noexcept {
	return static_cast<std::size_t>(y) * width + x;
}

[[nodiscard]] core::data::Domain domain_from_index(std::size_t index) noexcept {
	return static_cast<core::data::Domain>(index % DOMAIN_SLOTS);
}

// Moves the least-confident tiles of oversized domains to the closest undersized
// domain until every domain owns exactly its target count.
void rebalance_layout(
	DomainLayout& layout,
	const std::array<SeedPoint, DOMAIN_SLOTS>& seeds,
	std::array<std::vector<TileScore>, DOMAIN_SLOTS>& scores,
	std::array<uint32_t, DOMAIN_SLOTS>& counts
) noexcept {
	const uint64_t total = static_cast<uint64_t>(layout.width()) * layout.height();
	const uint32_t base_target = static_cast<uint32_t>(total / DOMAIN_SLOTS);
	const uint32_t remainder = static_cast<uint32_t>(total % DOMAIN_SLOTS);

	std::array<uint32_t, DOMAIN_SLOTS> targets{};
	for (std::size_t slot = 0; slot < DOMAIN_SLOTS; ++slot) {
		targets[slot] = base_target + (slot < remainder ? 1u : 0u);
	}

	for (std::size_t slot = 0; slot < DOMAIN_SLOTS; ++slot) {
		if (counts[slot] <= targets[slot]) {
			continue;
		}
		std::vector<TileScore>& owned = scores[slot];
		std::sort(owned.begin(), owned.end(), [](const TileScore& lhs, const TileScore& rhs) {
			if (lhs.confidence != rhs.confidence) {
				return lhs.confidence < rhs.confidence;
			}
			return lhs.tile_index < rhs.tile_index;
		});
		for (const TileScore& entry : owned) {
			if (counts[slot] <= targets[slot]) {
				break;
			}
			const uint32_t x = entry.tile_index % layout.width();
			const uint32_t y = entry.tile_index / layout.width();
			const TilePos pos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)};

			// Pick the closest domain that still needs tiles.
			std::size_t best_receiver = DOMAIN_SLOTS;
			float best_distance = 1.0e30f;
			for (std::size_t receiver = 0; receiver < DOMAIN_SLOTS; ++receiver) {
				if (counts[receiver] >= targets[receiver]) {
					continue;
				}
				const float dx = static_cast<float>(x) - seeds[receiver].x;
				const float dy = static_cast<float>(y) - seeds[receiver].y;
				const float distance = dx * dx + dy * dy;
				if (distance < best_distance) {
					best_distance = distance;
					best_receiver = receiver;
				}
			}
			if (best_receiver == DOMAIN_SLOTS) {
				break;
			}
			layout.set_domain_at(pos, domain_from_index(best_receiver));
			--counts[slot];
			++counts[best_receiver];
		}
	}
}

} // namespace

std::expected<DomainLayout, core::Error> partition_domains(
	uint32_t width,
	uint32_t height,
	uint64_t seed
) noexcept {
	if (width < MIN_MAP_SIDE || height < MIN_MAP_SIDE || width > MAX_MAP_SIDE || height > MAX_MAP_SIDE) {
		return std::unexpected{core::Error::InvalidArgument};
	}

	const float cx = static_cast<float>(width) * 0.5f;
	const float cy = static_cast<float>(height) * 0.5f;
	const float ring_radius = 0.285f * static_cast<float>(std::min(width, height));

	// Rebalance guarantees balanced shares, so one attempt always succeeds.
	{
		constexpr uint32_t attempt = 0;
		core::Rng rng = core::Rng::from_stream(
			seed ^ (0x9E3779B97F4A7C15ull * (static_cast<uint64_t>(attempt) + 1ull)),
			core::RngStream::Terrain
		);

		const float phase = static_cast<float>(rng.below(6283u)) / 1000.0f; // 0..2pi
		std::array<SeedPoint, DOMAIN_SLOTS> seeds{};
		for (std::size_t slot = 0; slot < DOMAIN_SLOTS; ++slot) {
			const float base_angle =
				phase + (6.2831853f * static_cast<float>(slot)) / static_cast<float>(DOMAIN_SLOTS);
			const float radial = 1.0f + static_cast<float>(rng.range(-60, 60)) / 1000.0f;
			const float angle = base_angle + static_cast<float>(rng.range(-60, 60)) / 1000.0f;
			seeds[slot] = SeedPoint{
				.x = cx + std::cos(angle) * ring_radius * radial,
				.y = cy + std::sin(angle) * ring_radius * radial,
			};
		}

		DomainLayout layout;
		layout.reset(width, height);

		std::array<std::vector<TileScore>, DOMAIN_SLOTS> scores{};
		std::array<uint32_t, DOMAIN_SLOTS> counts{};
		constexpr float WARP_AMPLITUDE = 26.0f;

		for (uint32_t y = 0; y < height; ++y) {
			for (uint32_t x = 0; x < width; ++x) {
				const float fx = static_cast<float>(x);
				const float fy = static_cast<float>(y);
				const float warp_x =
					(detail::fbm(fx, fy, 0.021f, 3, seed + 7717ull + attempt) - 0.5f) * WARP_AMPLITUDE;
				const float warp_y =
					(detail::fbm(fx, fy, 0.021f, 3, seed + 9913ull + attempt) - 0.5f) * WARP_AMPLITUDE;
				const float px = fx + warp_x;
				const float py = fy + warp_y;

				std::size_t best = 0;
				float best_distance = 1.0e30f;
				float second_distance = 1.0e30f;
				for (std::size_t slot = 0; slot < DOMAIN_SLOTS; ++slot) {
					const float dx = px - seeds[slot].x;
					const float dy = py - seeds[slot].y;
					const float distance = dx * dx + dy * dy;
					if (distance < best_distance) {
						second_distance = best_distance;
						best_distance = distance;
						best = slot;
					} else if (distance < second_distance) {
						second_distance = distance;
					}
				}
				const auto pos = TilePos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)};
				layout.set_domain_at(pos, domain_from_index(best));
				++counts[best];
				scores[best].push_back(TileScore{
					.confidence = second_distance - best_distance,
					.tile_index = static_cast<uint32_t>(tile_index(x, y, width)),
				});
			}
		}

		rebalance_layout(layout, seeds, scores, counts);

		// Regions: centroid of the tiles each domain owns, plus its tile count.
		std::array<double, DOMAIN_SLOTS> sum_x{};
		std::array<double, DOMAIN_SLOTS> sum_y{};
		for (uint32_t y = 0; y < height; ++y) {
			for (uint32_t x = 0; x < width; ++x) {
				const std::size_t slot = layout.domain_index_at(
					TilePos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)}
				);
				if (slot >= DOMAIN_SLOTS) {
					continue;
				}
				sum_x[slot] += static_cast<double>(x);
				sum_y[slot] += static_cast<double>(y);
			}
		}

		std::vector<DomainRegion> regions;
		regions.reserve(DOMAIN_SLOTS);
		for (std::size_t slot = 0; slot < DOMAIN_SLOTS; ++slot) {
			const double count = static_cast<double>(counts[slot] > 0 ? counts[slot] : 1);
			regions.push_back(DomainRegion{
				.domain = domain_from_index(slot),
				.center = TilePos{
					.x = static_cast<int32_t>(sum_x[slot] / count),
					.y = static_cast<int32_t>(sum_y[slot] / count),
				},
				.tile_count = counts[slot],
			});
		}
		layout.set_regions(std::move(regions));
		return layout;
	}
}

void apply_domain_terrain_bias(WorldMap& map, const DomainLayout& layout, uint64_t seed) noexcept {
	if (!layout.valid() || map.width() != layout.width() || map.height() != layout.height()) {
		return;
	}

	auto tiles = map.tiles_mutable();
	const uint32_t width = map.width();
	const uint32_t height = map.height();

	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			MapTile& tile = tiles[tile_index(x, y, width)];
			const core::data::Domain domain = layout.domain_at(
				TilePos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)}
			);

			// Independent per-tile roughness so the bias does not look banded.
			const float jitter = detail::hash_f01(static_cast<int32_t>(x), static_cast<int32_t>(y), seed + 31ull);

			switch (domain) {
				case core::data::Domain::FertilePlains: {
					tile.moisture = std::min(1.0f, tile.moisture + 0.10f + jitter * 0.05f);
					if (tile.biome == Biome::Wasteland && tile.moisture > 0.38f) {
						tile.biome = Biome::Plains;
					}
					if (tile.biome == Biome::Plains && jitter > 0.72f) {
						tile.biome = Biome::LushGrassland;
					}
					tile.blight = std::max(0.0f, tile.blight * 0.5f);
					tile.qi = std::min(100.0f, tile.qi + 4.0f);
					break;
				}
				case core::data::Domain::VerdantForest: {
					tile.moisture = std::min(1.0f, tile.moisture + 0.12f);
					if (tile.elevation > 0.66f) {
						tile.biome = Biome::Mountain;
					} else if (tile.biome == Biome::Plains || tile.biome == Biome::LushGrassland) {
						tile.biome = Biome::Forest;
					}
					tile.qi = std::min(100.0f, tile.qi + 10.0f);
					break;
				}
				case core::data::Domain::GreatMarsh: {
					if (tile.elevation < 0.46f + jitter * 0.06f) {
						tile.biome = Biome::Water;
					} else if (tile.biome != Biome::Water) {
						tile.moisture = std::min(1.0f, tile.moisture + 0.25f);
						if (tile.biome == Biome::Wasteland || tile.biome == Biome::Plains) {
							tile.biome = Biome::LushGrassland;
						}
					}
					tile.blight = std::min(100.0f, tile.blight + 8.0f);
					break;
				}
				case core::data::Domain::SpiritVein: {
					tile.qi = std::min(100.0f, tile.qi + 28.0f + jitter * 8.0f);
					if (tile.biome == Biome::Wasteland) {
						tile.biome = Biome::LushGrassland;
					}
					break;
				}
				case core::data::Domain::BlightWaste: {
					tile.blight = std::min(100.0f, tile.blight + 26.0f + jitter * 10.0f);
					tile.qi = std::max(0.0f, tile.qi - 6.0f);
					if (tile.biome == Biome::Forest) {
						tile.biome = Biome::Wasteland;
					} else if (tile.biome == Biome::LushGrassland) {
						tile.biome = Biome::Plains;
					}
					break;
				}
				default: break;
			}

			const BiomeSpec& spec = biome_spec(tile.biome);
			const float blight_penalty = std::clamp(1.0f - tile.blight / 140.0f, 0.15f, 1.0f);
			tile.herb_food = std::min(tile.herb_food, spec.max_herb * blight_penalty);
			tile.meat_food = std::min(tile.meat_food, spec.max_meat * blight_penalty);
			tile.target_biome = tile.biome;
			tile.qi = std::clamp(tile.qi, 0.0f, 100.0f);
			tile.blight = std::clamp(tile.blight, 0.0f, 100.0f);
		}
	}

	map.refresh_after_external_edit();
}

} // namespace core::world
