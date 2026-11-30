// `sim_cli world_dump` - ASCII overview of one generated world (P1.2).
//
// Two maps are printed: domain ownership (letters) and biome (symbols), each
// downsampled to fit a terminal. Statistics and the validated spawn points
// follow, so a human can eyeball whether the five domains look sane.

#include "world_check.h"

#include "data/defs_common.h"
#include "data/domain_defs.h"
#include "world/spawn_guarantee.h"
#include "world/world_gen.h"

#include <array>
#include <cstdint>
#include <print>
#include <vector>

namespace cli {

namespace {

constexpr char DOMAIN_LETTERS[] = {'P', 'F', 'M', 'V', 'B'}; // 平原/山林/大泽/灵脉/瘴渊

[[nodiscard]] char domain_letter(core::data::Domain domain) noexcept {
	const auto index = static_cast<std::size_t>(domain);
	return index < sizeof(DOMAIN_LETTERS) ? DOMAIN_LETTERS[index] : '?';
}

[[nodiscard]] char biome_symbol(core::world::Biome biome) noexcept {
	switch (biome) {
		case core::world::Biome::Water: return '~';
		case core::world::Biome::Wasteland: return 'x';
		case core::world::Biome::Plains: return '.';
		case core::world::Biome::LushGrassland: return '"';
		case core::world::Biome::Forest: return '*';
		case core::world::Biome::Mountain: return '^';
	}
	return '?';
}

struct DomainStats {
	uint32_t tiles = 0;
	double qi = 0.0;
	double blight = 0.0;
	double water_share = 0.0;
};

} // namespace

int run_world_dump(uint64_t seed, uint32_t size, uint32_t domain_index) {
	using namespace core::world;
	using core::data::Domain;

	if (size < 64 || size > 1024) {
		std::println(stderr, "[world_dump] --size must be in 64..1024");
		return 2;
	}
	if (domain_index >= static_cast<uint32_t>(Domain::Count)) {
		std::println(stderr, "[world_dump] --domain must be 0..4 (0=沃野 1=山林 2=大泽 3=灵脉 4=瘴渊)");
		return 2;
	}

	WorldMap map;
	WorldGenConfig config{};
	config.width = size;
	config.height = size;
	config.seed = seed;
	config.player_domain = static_cast<Domain>(domain_index);
	config.neighbor_count = 2;

	const auto result = generate_world(map, config);
	if (!result) {
		std::println(stderr, "[world_dump] generation failed for seed={}", seed);
		return 1;
	}

	const uint32_t step = size >= 160 ? 4 : 3;
	const uint32_t columns = size / step;
	const uint32_t rows = size / step / 2; // 2:1 character aspect ratio

	std::println(
		"[world_dump] seed={} size={} player_domain={} spawn=({}, {}) carves={} candidates={}",
		seed,
		size,
		core::data::domain_def(result->player_domain).name,
		result->player_spawn.x,
		result->player_spawn.y,
		result->spawn_report.carves_applied,
		result->spawn_report.candidates_tried
	);

	auto draw_vertical_border = [&]() {
		for (uint32_t i = 0; i < columns + 2; ++i) {
			std::print("-");
		}
		std::println("");
	};

	draw_vertical_border();
	for (uint32_t row = 0; row < rows; ++row) {
		std::print("|");
		for (uint32_t column = 0; column < columns; ++column) {
			const int32_t x = static_cast<int32_t>(column * step);
			const int32_t y = static_cast<int32_t>(row * step * 2);
			std::print("{}", domain_letter(result->layout.domain_at(core::TilePos{.x = x, .y = y})));
		}
		std::print("|\n");
	}
	draw_vertical_border();

	std::vector<DomainStats> stats(static_cast<std::size_t>(Domain::Count));
	for (uint32_t y = 0; y < size; ++y) {
		for (uint32_t x = 0; x < size; ++x) {
			const auto tile = map.tile_at(static_cast<int32_t>(x), static_cast<int32_t>(y));
			const std::size_t slot = static_cast<std::size_t>(
				result->layout.domain_at(core::TilePos{.x = static_cast<int32_t>(x), .y = static_cast<int32_t>(y)})
			);
			if (slot >= stats.size()) {
				continue;
			}
			DomainStats& entry = stats[slot];
			++entry.tiles;
			entry.qi += static_cast<double>(tile.qi);
			entry.blight += static_cast<double>(tile.blight);
			if (tile.biome == Biome::Water) {
				entry.water_share += 1.0;
			}
		}
	}

	std::println("");
	std::println("== 域统计 ==");
	const double total_tiles = static_cast<double>(size) * static_cast<double>(size);
	for (std::size_t slot = 0; slot < stats.size(); ++slot) {
		const DomainStats& entry = stats[slot];
		const double count = entry.tiles > 0 ? static_cast<double>(entry.tiles) : 1.0;
		std::println(
			"  {} {} share={:.3f} qi={:.1f} blight={:.1f} water={:.2f}",
			domain_letter(static_cast<Domain>(slot)),
			core::data::domain_def(static_cast<Domain>(slot)).name,
			static_cast<double>(entry.tiles) / total_tiles,
			entry.qi / count,
			entry.blight / count,
			entry.water_share / count
		);
	}

	std::println("");
	std::println("== 出生点 ==");
	std::println(
		"  玩家 {} @ ({}, {}) carve={} candidates={}",
		core::data::domain_def(result->player_domain).name,
		result->player_spawn.x,
		result->player_spawn.y,
		result->spawn_report.carves_applied,
		result->spawn_report.candidates_tried
	);
	for (uint8_t index = 0; index < result->neighbor_count; ++index) {
		const WorldGenNeighbor& neighbor = result->neighbors[index];
		std::println(
			"  邻族 {} @ ({}, {})",
			core::data::domain_def(neighbor.domain).name,
			neighbor.spawn.x,
			neighbor.spawn.y
		);
	}

	// Full-resolution biome map around the player spawn (spawn guarantee detail).
	std::println("");
	std::println("== 出生点周边 24x12（生物群系，'@'=出生点）==");
	draw_vertical_border();
	const int32_t half_width = 12;
	const int32_t half_height = 6;
	for (int32_t dy = -half_height; dy <= half_height; dy += 1) {
		if (dy % 2 != 0) {
			continue;
		}
		std::print("|");
		for (int32_t dx = -half_width; dx <= half_width; ++dx) {
			const int32_t x = result->player_spawn.x + dx;
			const int32_t y = result->player_spawn.y + dy;
			if (x < 0 || y < 0 || x >= static_cast<int32_t>(size) || y >= static_cast<int32_t>(size)) {
				std::print(" ");
				continue;
			}
			if (dx == 0 && dy == 0) {
				std::print("@");
				continue;
			}
			std::print("{}", biome_symbol(map.tile_at(x, y).biome));
		}
		std::print("|\n");
	}
	draw_vertical_border();
	std::println("[world_dump] OK");
	return 0;
}

} // namespace cli
