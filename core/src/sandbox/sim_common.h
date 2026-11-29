#pragma once

#include "sandbox/sandbox.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace core::detail {

struct TerrainSpec {
	float base_qi = 18.0f;
	float max_food = 32.0f;
	float speed_mult = 1.0f;
	bool passable = true;
};

consteval std::array<TerrainSpec, 4> make_terrain_specs() noexcept {
	return {{
		TerrainSpec{.base_qi = 18.0f, .max_food = 32.0f, .speed_mult = 1.00f, .passable = true},  // Wasteland
		TerrainSpec{.base_qi = 55.0f, .max_food = 82.0f, .speed_mult = 0.80f, .passable = true},  // Forest
		TerrainSpec{.base_qi = 15.0f, .max_food = 0.0f,  .speed_mult = 0.00f, .passable = false}, // Water
		TerrainSpec{.base_qi = 90.0f, .max_food = 100.0f,.speed_mult = 1.00f, .passable = true},  // SpiritVein
	}};
}

inline constexpr std::array<TerrainSpec, 4> TERRAIN_SPECS = make_terrain_specs();

[[nodiscard]] inline const TerrainSpec& terrain_spec(Terrain t) noexcept {
	const size_t idx = static_cast<size_t>(t);
	return TERRAIN_SPECS[idx < TERRAIN_SPECS.size() ? idx : 0];
}

[[nodiscard]] inline bool in_bounds(int32_t x, int32_t y, uint32_t width, uint32_t height) noexcept {
	return x >= 0 && y >= 0 && x < static_cast<int32_t>(width) && y < static_cast<int32_t>(height);
}

[[nodiscard]] inline size_t tile_index(int32_t x, int32_t y, uint32_t width) noexcept {
	return static_cast<size_t>(y) * width + static_cast<size_t>(x);
}

[[nodiscard]] inline float dist_sq(float x1, float y1, float x2, float y2) noexcept {
	const float dx = x2 - x1;
	const float dy = y2 - y1;
	return dx * dx + dy * dy;
}

[[nodiscard]] inline Facing facing_from_delta(float dx, float dy, Facing fallback) noexcept {
	if (std::abs(dx) < 1e-4f && std::abs(dy) < 1e-4f) {
		return fallback;
	}
	if (std::abs(dx) >= std::abs(dy)) {
		return dx >= 0.0f ? Facing::Right : Facing::Left;
	}
	return dy >= 0.0f ? Facing::Down : Facing::Up;
}

inline void move_with_sliding(
	float& x,
	float& y,
	Facing& facing,
	float dir_x,
	float dir_y,
	float base_speed,
	uint32_t width,
	uint32_t height,
	std::span<const Tile> tiles
) noexcept {
	const float len_sq = dir_x * dir_x + dir_y * dir_y;
	if (len_sq < 1e-6f) {
		return;
	}
	const float inv_len = 1.0f / std::sqrt(len_sq);
	const int32_t cur_tx = std::clamp(static_cast<int32_t>(x), 0, static_cast<int32_t>(width) - 1);
	const int32_t cur_ty = std::clamp(static_cast<int32_t>(y), 0, static_cast<int32_t>(height) - 1);
	const float mult = terrain_spec(tiles[tile_index(cur_tx, cur_ty, width)].terrain).speed_mult;
	const float step_dist = base_speed * (mult > 0.0f ? mult : 0.6f);

	const float dx = dir_x * inv_len * step_dist;
	const float dy = dir_y * inv_len * step_dist;

	const float max_x = static_cast<float>(width) - 0.01f;
	const float max_y = static_cast<float>(height) - 0.01f;
	const float nx = std::clamp(x + dx, 0.01f, max_x);
	const float ny = std::clamp(y + dy, 0.01f, max_y);

	const auto is_passable = [&](float px, float py) noexcept {
		const int32_t tx = static_cast<int32_t>(px);
		const int32_t ty = static_cast<int32_t>(py);
		if (!in_bounds(tx, ty, width, height)) {
			return false;
		}
		return terrain_spec(tiles[tile_index(tx, ty, width)].terrain).passable;
	};

	const float old_x = x;
	const float old_y = y;

	if (is_passable(nx, ny)) {
		x = nx;
		y = ny;
	} else if (is_passable(nx, y)) {
		x = nx;
	} else if (is_passable(x, ny)) {
		y = ny;
	}

	facing = facing_from_delta(x - old_x, y - old_y, facing);
}

[[nodiscard]] inline uint16_t pick_yao_prefix(const Tile& tile, float x, float y, uint32_t width, uint32_t height, uint32_t seed_salt) noexcept {
	if (tile.blight > 35.0f) {
		return static_cast<uint16_t>(9 + (seed_salt % 5));
	}
	if (tile.terrain == Terrain::Forest) {
		return static_cast<uint16_t>(1 + (seed_salt % 6));
	}
	if (y < static_cast<float>(height) * 0.35f) {
		return static_cast<uint16_t>(3 + (seed_salt % 4));
	}
	if (x > static_cast<float>(width) * 0.65f) {
		return static_cast<uint16_t>(14 + (seed_salt % 6));
	}
	return static_cast<uint16_t>(seed_salt % 24);
}

} // namespace core::detail
