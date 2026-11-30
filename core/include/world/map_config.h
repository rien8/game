#pragma once

#include "world/map_types.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace core::world {

struct BiomeSpec {
	float max_herb = 0.0f;
	float herb_regen = 0.0f;
	float max_meat = 0.0f;
	float meat_regen = 0.0f;
	float base_qi = 20.0f;
	float speed_mult = 1.0f;
	bool passable = true;
};

consteval std::array<BiomeSpec, 6> make_biome_specs() noexcept {
	return {{
		// Water: 禁行，无陆生食物
		BiomeSpec{.max_herb = 0.0f,   .herb_regen = 0.00f, .max_meat = 0.0f,  .meat_regen = 0.00f, .base_qi = 22.0f, .speed_mult = 0.00f, .passable = false},
		// Wasteland: 荒地完全无食物产出
		BiomeSpec{.max_herb = 0.0f,   .herb_regen = 0.00f, .max_meat = 0.0f,  .meat_regen = 0.00f, .base_qi = 10.0f, .speed_mult = 1.05f, .passable = true},
		// Plains: 普通草原，草类较高、肉类较低
		BiomeSpec{.max_herb = 65.0f,  .herb_regen = 1.00f, .max_meat = 22.0f, .meat_regen = 0.55f, .base_qi = 28.0f, .speed_mult = 1.00f, .passable = true},
		// LushGrassland: 富饶草地，草类极高、肉类中等
		BiomeSpec{.max_herb = 100.0f, .herb_regen = 1.45f, .max_meat = 45.0f, .meat_regen = 0.85f, .base_qi = 46.0f, .speed_mult = 0.95f, .passable = true},
		// Forest: 森林，肉类最高、草类中等
		BiomeSpec{.max_herb = 42.0f,  .herb_regen = 0.80f, .max_meat = 95.0f, .meat_regen = 1.35f, .base_qi = 56.0f, .speed_mult = 0.78f, .passable = true},
		// Mountain: 山脉，肉类中低、草类极低
		BiomeSpec{.max_herb = 12.0f,  .herb_regen = 0.30f, .max_meat = 36.0f, .meat_regen = 0.65f, .base_qi = 48.0f, .speed_mult = 0.52f, .passable = true},
	}};
}

inline constexpr std::array<BiomeSpec, 6> BIOME_SPECS = make_biome_specs();

[[nodiscard]] constexpr const BiomeSpec& biome_spec(Biome b) noexcept {
	const size_t idx = static_cast<size_t>(b);
	return BIOME_SPECS[idx < BIOME_SPECS.size() ? idx : 0];
}

struct PcgMapConfig {
	// PCG 占比目标（占陆地或全图）
	float target_water_share = 0.11f;
	float target_mountain_share = 0.19f;
	float target_wasteland_share = 0.19f;
	float target_forest_share = 0.25f;
	float min_major_land_biome_share = 0.12f; // 4 大主陆生生态（山/林/荒/草）各自最低保底占比

	uint32_t min_biome_patch_tiles = 40;
	uint32_t min_water_patch_tiles = 18;
	uint32_t spirit_vein_count = 6;
	uint32_t blight_rift_count = 3;

	// 动态演化时间参数（360 ticks = 1 年）
	float base_food_regen_per_tick = 0.018f;
	float blight_diffusion_rate = 0.012f;
	float blight_natural_decay = 0.032f;
	float rift_blight_output = 0.60f;

	// 自然边缘演替每 10 tick 推进量（约 45~75 年完成一格边界推进）
	float natural_succession_rate_per_10t = 0.00048f;
	// 破败聚落风化速率基数（每 10 tick，约 15~28 年完成归还自然）
	float settlement_decay_rate_per_10t = 0.00125f;
};

} // namespace core::world
