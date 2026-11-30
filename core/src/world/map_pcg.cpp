#include "world/world_map.h"
#include "map_internal.h"
#include "map_noise.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace core::world {

namespace {

void carve_meandering_river(
	std::vector<float>& water_mask_score,
	std::vector<uint8_t>& is_river,
	const std::vector<float>& elev,
	uint32_t w,
	uint32_t h,
	uint32_t start_x,
	uint32_t start_y,
	uint32_t target_x,
	uint32_t target_y,
	uint64_t seed
) noexcept {
	float fx = static_cast<float>(start_x) + 0.5f;
	float fy = static_cast<float>(start_y) + 0.5f;
	const float tx = static_cast<float>(target_x) + 0.5f;
	const float ty = static_cast<float>(target_y) + 0.5f;

	const uint32_t max_steps = (w + h) * 2u;
	for (uint32_t step = 0; step < max_steps; ++step) {
		const int32_t cx = static_cast<int32_t>(fx);
		const int32_t cy = static_cast<int32_t>(fy);
		if (!detail::in_bounds(cx, cy, w, h)) {
			break;
		}

		// 河道宽度随流程略微变宽 (1~2 格半宽)
		const float progress = static_cast<float>(step) / static_cast<float>(std::max(1u, max_steps / 3u));
		const int32_t half_w = (progress > 0.45f) ? 1 : 0;
		for (int32_t dy = -half_w; dy <= half_w; ++dy) {
			for (int32_t dx = -half_w; dx <= half_w; ++dx) {
				if (half_w == 1 && std::abs(dx) + std::abs(dy) > 1) {
					continue;
				}
				const int32_t nx = cx + dx;
				const int32_t ny = cy + dy;
				if (detail::in_bounds(nx, ny, w, h)) {
					const size_t idx = detail::tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), w);
					is_river[idx] = 1;
					water_mask_score[idx] = 1.0f;
				}
			}
		}

		const float to_tx = tx - fx;
		const float to_ty = ty - fy;
		const float dist = std::sqrt(to_tx * to_tx + to_ty * to_ty);
		if (dist < 2.5f) {
			break;
		}

		// 结合下坡梯度、目标方向与法向正弦蜿蜒扰动
		const float dir_x = to_tx / dist;
		const float dir_y = to_ty / dist;
		const float perp_x = -dir_y;
		const float perp_y = dir_x;
		const float meander = (detail::value_noise_2d(fx * 0.08f, fy * 0.08f, seed + 7717ull) - 0.5f) * 1.65f;

		float grad_x = 0.0f;
		float grad_y = 0.0f;
		if (cx > 1 && cx + 1 < static_cast<int32_t>(w) && cy > 1 && cy + 1 < static_cast<int32_t>(h)) {
			const float ex1 = elev[detail::tile_idx(static_cast<uint32_t>(cx + 1), static_cast<uint32_t>(cy), w)];
			const float ex0 = elev[detail::tile_idx(static_cast<uint32_t>(cx - 1), static_cast<uint32_t>(cy), w)];
			const float ey1 = elev[detail::tile_idx(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy + 1), w)];
			const float ey0 = elev[detail::tile_idx(static_cast<uint32_t>(cx), static_cast<uint32_t>(cy - 1), w)];
			grad_x = -(ex1 - ex0) * 1.4f;
			grad_y = -(ey1 - ey0) * 1.4f;
		}

		float step_x = dir_x * 0.72f + grad_x * 0.35f + perp_x * meander;
		float step_y = dir_y * 0.72f + grad_y * 0.35f + perp_y * meander;
		const float len = std::sqrt(step_x * step_x + step_y * step_y);
		if (len > 1e-4f) {
			step_x /= len;
			step_y /= len;
		}
		fx += step_x * 0.85f;
		fy += step_y * 0.85f;
	}
}

void smooth_biomes_majority(
	std::vector<MapTile>& tiles,
	std::span<const uint8_t> is_river,
	uint32_t w,
	uint32_t h,
	int rounds
) noexcept {
	std::vector<Biome> next_biomes(tiles.size(), Biome::Plains);
	for (int r = 0; r < rounds; ++r) {
		for (uint32_t y = 0; y < h; ++y) {
			for (uint32_t x = 0; x < w; ++x) {
				const size_t idx = detail::tile_idx(x, y, w);
				if (is_river[idx] != 0) {
					next_biomes[idx] = Biome::Water;
					continue;
				}
				std::array<uint32_t, 6> counts{};
				for (int32_t dy = -1; dy <= 1; ++dy) {
					for (int32_t dx = -1; dx <= 1; ++dx) {
						const int32_t nx = static_cast<int32_t>(x) + dx;
						const int32_t ny = static_cast<int32_t>(y) + dy;
						if (!detail::in_bounds(nx, ny, w, h)) {
							continue;
						}
						const Biome nb = tiles[detail::tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), w)].biome;
						const uint32_t weight = (dx == 0 && dy == 0) ? 2u : 1u;
						counts[static_cast<size_t>(nb)] += weight;
					}
				}
				Biome best = tiles[idx].biome;
				uint32_t best_c = 0;
				for (uint8_t b = 0; b < 6; ++b) {
					if (counts[b] > best_c) {
						best_c = counts[b];
						best = static_cast<Biome>(b);
					}
				}
				next_biomes[idx] = best;
			}
		}
		for (size_t i = 0; i < tiles.size(); ++i) {
			tiles[i].biome = next_biomes[i];
		}
	}
}

} // namespace

std::expected<void, MapError> WorldMap::generate(
	uint32_t width,
	uint32_t height,
	uint64_t seed,
	const PcgMapConfig& cfg
) noexcept {
	if (width < 32 || height < 32 || width > 512 || height > 512) {
		return std::unexpected(MapError::InvalidDimensions);
	}

	m_width = width;
	m_height = height;
	m_seed = seed == 0 ? 0x243F6A8885A308D3ull : seed;
	m_cfg = cfg;
	detail::Rng::seed_state(m_seed, m_rng_state);
	detail::Rng rng{.state = m_rng_state};

	m_tick_count = 0;
	m_next_settlement_id = 1;
	m_change_logs.clear();

	const size_t total = static_cast<size_t>(width) * height;
	m_tiles.assign(total, MapTile{});
	m_blight_scratch.assign(total, 0.0f);
	m_land_mask.assign(total, 0);

	std::vector<float> elev(total, 0.0f);
	std::vector<float> moist(total, 0.0f);
	std::vector<float> basin(total, 0.0f);
	std::vector<uint8_t> is_river(total, 0);

	const float half_w = static_cast<float>(width) * 0.5f;
	const float half_h = static_cast<float>(height) * 0.5f;
	const float wind_angle = rng.range_f32(0.0f, 6.2831853f);
	const float wind_dx = std::cos(wind_angle);
	const float wind_dy = std::sin(wind_angle);

	// ------------------------------------------------------------------------
	// Step 1: 物理地理场（脊状山脉 + 盆地水系 + 盛行风雨影湿度）
	// ------------------------------------------------------------------------
	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			const size_t idx = detail::tile_idx(x, y, width);
			const float fx = static_cast<float>(x);
			const float fy = static_cast<float>(y);

			const float nx = (fx - half_w) / half_w;
			const float ny = (fy - half_h) / half_h;
			const float edge = std::max(std::abs(nx), std::abs(ny));
			const float edge_drop = edge > 0.86f ? (edge - 0.86f) * 1.15f : 0.0f;

			// 域扭曲脊线噪声塑造连绵山脉骨架
			const float ridge = detail::domain_warped_ridged(fx, fy, 1.0f / 40.0f, 14.0f, m_seed + 111ull);
			const float base_h = detail::fbm(fx, fy, 1.0f / 38.0f, 4, m_seed + 333ull);
			elev[idx] = std::clamp(ridge * 0.58f + base_h * 0.42f - edge_drop, 0.0f, 1.0f);

			// 低频湖泊盆地场
			const float lake_n = detail::fbm(fx, fy, 1.0f / 32.0f, 3, m_seed + 555ull);
			basin[idx] = (1.0f - lake_n) * 0.7f + (1.0f - elev[idx]) * 0.3f;
		}
	}

	// 在最高山脊附近寻找水源并雕刻 1~2 条蜿蜒大河
	uint32_t src_x = width / 4u;
	uint32_t src_y = height / 4u;
	float best_src_e = -1.0f;
	for (uint32_t y = 10; y + 10 < height; ++y) {
		for (uint32_t x = 10; x + 10 < width; ++x) {
			const float e = elev[detail::tile_idx(x, y, width)];
			if (e > best_src_e) {
				best_src_e = e;
				src_x = x;
				src_y = y;
			}
		}
	}

	uint32_t dst_x = width * 3u / 4u;
	uint32_t dst_y = height * 3u / 4u;
	float best_dst_b = -1.0f;
	for (uint32_t y = 8; y + 8 < height; ++y) {
		for (uint32_t x = 8; x + 8 < width; ++x) {
			const float d2 = static_cast<float>((x > src_x ? x - src_x : src_x - x) * (x > src_x ? x - src_x : src_x - x)
				+ (y > src_y ? y - src_y : src_y - y) * (y > src_y ? y - src_y : src_y - y));
			if (d2 < static_cast<float>(width * width) * 0.14f) {
				continue;
			}
			const float b = basin[detail::tile_idx(x, y, width)];
			if (b > best_dst_b) {
				best_dst_b = b;
				dst_x = x;
				dst_y = y;
			}
		}
	}

	carve_meandering_river(basin, is_river, elev, width, height, src_x, src_y, dst_x, dst_y, m_seed);

	// 盛行风雨影湿度场 + 水系近岸湿润度
	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			const size_t idx = detail::tile_idx(x, y, width);
			const float fx = static_cast<float>(x);
			const float fy = static_cast<float>(y);

			// 沿盛行风上游 8 格采样海拔，模拟山脉背风雨影干旱区
			float upwind_elev = 0.0f;
			for (int step = 2; step <= 8; step += 2) {
				const int32_t ux = std::clamp(static_cast<int32_t>(fx - wind_dx * static_cast<float>(step)), 0, static_cast<int32_t>(width) - 1);
				const int32_t uy = std::clamp(static_cast<int32_t>(fy - wind_dy * static_cast<float>(step)), 0, static_cast<int32_t>(height) - 1);
				upwind_elev = std::max(upwind_elev, elev[detail::tile_idx(static_cast<uint32_t>(ux), static_cast<uint32_t>(uy), width)]);
			}
			const float rain_shadow = std::max(0.0f, upwind_elev - elev[idx] - 0.12f) * 0.75f;
			const float base_m = detail::fbm(fx + 23.0f, fy - 17.0f, 1.0f / 42.0f, 4, m_seed + 999ull);
			moist[idx] = std::clamp(base_m - rain_shadow + (is_river[idx] ? 0.35f : 0.0f), 0.0f, 1.0f);
		}
	}

	// ------------------------------------------------------------------------
	// Step 2: 分位数自适应切分（严格保证山/林/荒/草均成片且占地均衡）
	// ------------------------------------------------------------------------
	std::vector<float> scratch;
	scratch.reserve(total);

	for (size_t i = 0; i < total; ++i) {
		if (is_river[i] == 0) {
			scratch.push_back(basin[i]);
		}
	}
	const float lake_thresh = detail::quantile_value(scratch, 1.0f - std::clamp(m_cfg.target_water_share * 0.78f, 0.04f, 0.16f));

	std::vector<uint8_t> is_water(total, 0);
	scratch.clear();
	for (size_t i = 0; i < total; ++i) {
		if (is_river[i] != 0 || basin[i] >= lake_thresh) {
			is_water[i] = 1;
		} else {
			scratch.push_back(elev[i]);
		}
	}

	const float mountain_thresh = detail::quantile_value(scratch, 1.0f - m_cfg.target_mountain_share);

	// 对非山非水陆地按湿度分位切分 荒地 / 草原 / 森林
	scratch.clear();
	for (size_t i = 0; i < total; ++i) {
		if (is_water[i] == 0 && elev[i] < mountain_thresh) {
			scratch.push_back(moist[i]);
		}
	}
	const float waste_q = std::clamp(m_cfg.target_wasteland_share / (1.0f - m_cfg.target_mountain_share), 0.15f, 0.35f);
	const float forest_q = 1.0f - std::clamp(m_cfg.target_forest_share / (1.0f - m_cfg.target_mountain_share), 0.20f, 0.42f);
	const float waste_thresh = detail::quantile_value(scratch, waste_q);
	const float forest_thresh = detail::quantile_value(scratch, forest_q);

	for (size_t i = 0; i < total; ++i) {
		MapTile& t = m_tiles[i];
		t.elevation = elev[i];
		t.moisture = moist[i];

		if (is_water[i] != 0) {
			t.biome = Biome::Water;
		} else if (elev[i] >= mountain_thresh) {
			t.biome = Biome::Mountain;
		} else if (moist[i] <= waste_thresh) {
			t.biome = Biome::Wasteland;
		} else if (moist[i] >= forest_thresh) {
			t.biome = Biome::Forest;
		} else {
			// 草原中水汽丰沛的上层划为富饶草地
			const float lush_split = waste_thresh + (forest_thresh - waste_thresh) * 0.62f;
			t.biome = (moist[i] >= lush_split) ? Biome::LushGrassland : Biome::Plains;
		}
	}

	// ------------------------------------------------------------------------
	// Step 3: 河谷膏腴带升格 + 平滑边缘 + 连通域吞并（消除 <40 格碎斑）+ 主大陆校验
	// ------------------------------------------------------------------------
	for (uint32_t y = 1; y + 1 < height; ++y) {
		for (uint32_t x = 1; x + 1 < width; ++x) {
			const size_t idx = detail::tile_idx(x, y, width);
			if (m_tiles[idx].biome != Biome::Plains) {
				continue;
			}
			bool near_water = false;
			for (int32_t dy = -2; dy <= 2 && !near_water; ++dy) {
				for (int32_t dx = -2; dx <= 2; ++dx) {
					const int32_t nx = static_cast<int32_t>(x) + dx;
					const int32_t ny = static_cast<int32_t>(y) + dy;
					if (detail::in_bounds(nx, ny, width, height)) {
						if (m_tiles[detail::tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), width)].biome == Biome::Water) {
							near_water = true;
							break;
						}
					}
				}
			}
			if (near_water) {
				m_tiles[idx].biome = Biome::LushGrassland;
				m_tiles[idx].moisture = std::min(1.0f, m_tiles[idx].moisture + 0.18f);
			}
		}
	}

	smooth_biomes_majority(m_tiles, is_river, width, height, 2);
	(void)detail::merge_small_biome_patches(
		m_tiles,
		width,
		height,
		m_cfg.min_biome_patch_tiles,
		m_cfg.min_water_patch_tiles
	);

	// 初始化各格基础灵气与草/肉初始储量
	for (MapTile& t : m_tiles) {
		const BiomeSpec& spec = biome_spec(t.biome);
		t.target_biome = t.biome;
		t.qi = spec.base_qi + rng.range_f32(-3.0f, 4.0f);
		t.qi = std::clamp(t.qi, 0.0f, 100.0f);
		t.herb_food = spec.max_herb * 0.85f;
		t.meat_food = spec.max_meat * 0.85f;
	}

	(void)detail::compute_main_land_mask(m_tiles, width, height, m_land_mask);
	m_land_mask_dirty = false;

	// ------------------------------------------------------------------------
	// Step 4: 布置灵脉节点与荒地瘴气裂隙
	// ------------------------------------------------------------------------
	struct Pos {
		uint32_t x = 0;
		uint32_t y = 0;
	};
	std::vector<Pos> veins;
	for (uint32_t attempt = 0; attempt < 900 && veins.size() < m_cfg.spirit_vein_count; ++attempt) {
		const uint32_t tx = rng.range_u32(6, width - 7);
		const uint32_t ty = rng.range_u32(6, height - 7);
		const size_t idx = detail::tile_idx(tx, ty, width);
		if (m_land_mask[idx] == 0) {
			continue;
		}
		const Biome b = m_tiles[idx].biome;
		if (b != Biome::Forest && b != Biome::Mountain && b != Biome::LushGrassland) {
			continue;
		}
		bool too_close = false;
		for (const Pos& p : veins) {
			const int32_t dx = static_cast<int32_t>(tx) - static_cast<int32_t>(p.x);
			const int32_t dy = static_cast<int32_t>(ty) - static_cast<int32_t>(p.y);
			if (dx * dx + dy * dy < 22 * 22) {
				too_close = true;
				break;
			}
		}
		if (too_close) {
			continue;
		}
		m_tiles[idx].surface_flags |= SurfaceFlag::SPIRIT_VEIN;
		m_tiles[idx].qi = 95.0f;
		veins.push_back(Pos{.x = tx, .y = ty});
	}

	std::vector<Pos> rifts;
	for (uint32_t attempt = 0; attempt < 900 && rifts.size() < m_cfg.blight_rift_count; ++attempt) {
		const uint32_t tx = rng.range_u32(5, width - 6);
		const uint32_t ty = rng.range_u32(5, height - 6);
		const size_t idx = detail::tile_idx(tx, ty, width);
		if (m_land_mask[idx] == 0 || (m_tiles[idx].surface_flags & SurfaceFlag::SPIRIT_VEIN) != 0u) {
			continue;
		}
		if (m_tiles[idx].biome != Biome::Wasteland && attempt < 600) {
			continue;
		}
		bool too_close = false;
		for (const Pos& p : rifts) {
			const int32_t dx = static_cast<int32_t>(tx) - static_cast<int32_t>(p.x);
			const int32_t dy = static_cast<int32_t>(ty) - static_cast<int32_t>(p.y);
			if (dx * dx + dy * dy < 26 * 26) {
				too_close = true;
				break;
			}
		}
		if (too_close) {
			continue;
		}
		m_tiles[idx].surface_flags |= SurfaceFlag::BLIGHT_RIFT | SurfaceFlag::BLIGHT_SCORCHED;
		m_tiles[idx].blight = 82.0f;
		rifts.push_back(Pos{.x = tx, .y = ty});
	}

	// ------------------------------------------------------------------------
	// Step 5: 生成 Y 排序 2.5D 立面地物簇并初始化脏修订号
	// ------------------------------------------------------------------------
	rebuild_near_vein_mask();
	mark_all_dirty();
	return {};
}

} // namespace core::world
