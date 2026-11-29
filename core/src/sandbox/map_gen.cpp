#include "names_table.h"
#include "rng.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace core {

namespace {

[[nodiscard]] float hash_noise_2d(int32_t ix, int32_t iy, uint64_t seed) noexcept {
	uint64_t h = static_cast<uint64_t>(ix) * 374761393ull + static_cast<uint64_t>(iy) * 668265263ull + seed * 1442695041ull;
	h = (h ^ (h >> 13)) * 1274126177ull;
	return static_cast<float>((h ^ (h >> 16)) & 0xFFFFull) / 65535.0f;
}

[[nodiscard]] float value_noise_2d(float x, float y, uint64_t seed) noexcept {
	const int32_t ix = static_cast<int32_t>(std::floor(x));
	const int32_t iy = static_cast<int32_t>(std::floor(y));
	const float fx = x - static_cast<float>(ix);
	const float fy = y - static_cast<float>(iy);
	const float ux = fx * fx * (3.0f - 2.0f * fx);
	const float uy = fy * fy * (3.0f - 2.0f * fy);

	const float v00 = hash_noise_2d(ix, iy, seed);
	const float v10 = hash_noise_2d(ix + 1, iy, seed);
	const float v01 = hash_noise_2d(ix, iy + 1, seed);
	const float v11 = hash_noise_2d(ix + 1, iy + 1, seed);

	const float a = v00 + (v10 - v00) * ux;
	const float b = v01 + (v11 - v01) * ux;
	return a + (b - a) * uy;
}

[[nodiscard]] float fbm3(float x, float y, float base_freq, uint64_t seed) noexcept {
	const float n1 = value_noise_2d(x * base_freq, y * base_freq, seed);
	const float n2 = value_noise_2d(x * base_freq * 2.0f, y * base_freq * 2.0f, seed + 101ull);
	const float n3 = value_noise_2d(x * base_freq * 4.0f, y * base_freq * 4.0f, seed + 202ull);
	return n1 * 0.58f + n2 * 0.28f + n3 * 0.14f;
}

uint32_t compute_main_land(uint32_t width, uint32_t height, std::span<const Tile> tiles, std::vector<uint8_t>& out_mask) noexcept {
	const size_t total = static_cast<size_t>(width) * height;
	out_mask.assign(total, 0);

	std::vector<int32_t> visited(total, 0);
	std::vector<int32_t> queue;
	queue.reserve(total / 2);

	int32_t best_comp = 0;
	uint32_t best_size = 0;
	int32_t comp_id = 0;

	static constexpr int32_t DX[4] = {1, -1, 0, 0};
	static constexpr int32_t DY[4] = {0, 0, 1, -1};

	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			const size_t start = static_cast<size_t>(y) * width + x;
			if (visited[start] != 0 || tiles[start].terrain == Terrain::Water) {
				continue;
			}
			++comp_id;
			visited[start] = comp_id;
			queue.clear();
			queue.push_back(static_cast<int32_t>(start));
			size_t head = 0;
			while (head < queue.size()) {
				const size_t cur = static_cast<size_t>(queue[head++]);
				const int32_t cx = static_cast<int32_t>(cur % width);
				const int32_t cy = static_cast<int32_t>(cur / width);
				for (int32_t d = 0; d < 4; ++d) {
					const int32_t nx = cx + DX[d];
					const int32_t ny = cy + DY[d];
					if (!detail::in_bounds(nx, ny, width, height)) {
						continue;
					}
					const size_t nidx = detail::tile_index(nx, ny, width);
					if (visited[nidx] == 0 && tiles[nidx].terrain != Terrain::Water) {
						visited[nidx] = comp_id;
						queue.push_back(static_cast<int32_t>(nidx));
					}
				}
			}
			if (queue.size() > best_size) {
				best_size = static_cast<uint32_t>(queue.size());
				best_comp = comp_id;
			}
		}
	}

	if (best_comp > 0) {
		for (size_t i = 0; i < total; ++i) {
			if (visited[i] == best_comp) {
				out_mask[i] = 1;
			}
		}
	}
	return best_size;
}

} // namespace

std::expected<void, Error> WorldSim::init_world(
	uint32_t width,
	uint32_t height,
	uint64_t seed,
	const SimConfig& config
) noexcept {
	if (width < 32 || height < 32 || width > 512 || height > 512) {
		return std::unexpected(Error::InvalidDimensions);
	}

	m_width = width;
	m_height = height;
	m_seed = seed == 0 ? 0x243F6A8885A308D3ull : seed;
	m_cfg = config;
	detail::Rng::seed_state(m_seed, m_rng_state);
	detail::Rng rng{.state = m_rng_state};

	m_tick_count = 0;
	m_heaven_essence = m_cfg.initial_essence;
	m_cd_gather_qi = 0;
	m_cd_thunder = 0;
	m_cd_enlighten = 0;
	m_calamity_count = 0;
	m_next_calamity_tick = static_cast<uint64_t>(rng.range_u32(m_cfg.calamity_min_years, m_cfg.calamity_max_years)) * TICKS_PER_YEAR;
	m_next_human_id = 1;
	m_next_beast_id = 1;
	m_next_tribe_id = 1;
	m_ancient_yao_slain_count = 0;
	m_humanity_ever_existed = false;
	m_extinction_logged = false;

	const size_t total_tiles = static_cast<size_t>(width) * height;
	m_tiles.assign(total_tiles, Tile{});
	m_humans.clear();
	m_beasts.clear();
	m_tribes.clear();
	m_event_logs.clear();
	m_blight_scratch.assign(total_tiles, 0.0f);

	// 1. 生成双层分形噪声地形
	TileGrid map = grid();
	float water_threshold = 0.28f;
	uint32_t spirit_count = 0;
	const float half_w = static_cast<float>(width) * 0.5f;
	const float half_h = static_cast<float>(height) * 0.5f;

	const auto generate_terrain = [&](float w_thresh) noexcept {
		spirit_count = 0;
		for (uint32_t y = 0; y < height; ++y) {
			for (uint32_t x = 0; x < width; ++x) {
				const float nx = (static_cast<float>(x) - half_w) / half_w;
				const float ny = (static_cast<float>(y) - half_h) / half_h;
				const float edge_dist = std::max(std::abs(nx), std::abs(ny));
				const float edge_falloff = edge_dist > 0.88f ? (edge_dist - 0.88f) * 1.4f : 0.0f;

				const float elev = fbm3(static_cast<float>(x), static_cast<float>(y), 1.0f / 26.0f, m_seed) - edge_falloff;
				const float aura = fbm3(static_cast<float>(x), static_cast<float>(y), 1.0f / 18.0f, m_seed + 9973ull);

				Tile& t = map[static_cast<size_t>(y), static_cast<size_t>(x)];
				t = Tile{};
				if (elev < w_thresh) {
					t.terrain = Terrain::Water;
					t.qi = 15.0f;
					t.food = 0.0f;
				} else if (aura > 0.78f && elev > 0.42f) {
					t.terrain = Terrain::SpiritVein;
					t.qi = 92.0f;
					t.food = 90.0f;
					++spirit_count;
				} else if (elev > 0.54f || aura > 0.56f) {
					t.terrain = Terrain::Forest;
					t.qi = 55.0f;
					t.food = 65.0f;
				} else {
					t.terrain = Terrain::Wasteland;
					t.qi = 20.0f;
					t.food = 24.0f;
				}
			}
		}
	};

	generate_terrain(water_threshold);
	uint32_t main_land_size = compute_main_land(width, height, m_tiles, m_main_land_mask);
	if (main_land_size < static_cast<uint32_t>(static_cast<float>(total_tiles) * 0.60f)) {
		generate_terrain(0.20f);
		main_land_size = compute_main_land(width, height, m_tiles, m_main_land_mask);
	}

	// 补足至少 5 处灵脉在主大陆上
	if (spirit_count < 5 && main_land_size > 0) {
		for (uint32_t attempt = 0; attempt < 400 && spirit_count < 5; ++attempt) {
			const uint32_t tx = rng.range_u32(6, width - 7);
			const uint32_t ty = rng.range_u32(6, height - 7);
			const size_t idx = static_cast<size_t>(ty) * width + tx;
			if (m_main_land_mask[idx] != 0 && m_tiles[idx].terrain != Terrain::SpiritVein) {
				m_tiles[idx].terrain = Terrain::SpiritVein;
				m_tiles[idx].qi = 92.0f;
				m_tiles[idx].food = 90.0f;
				++spirit_count;
			}
		}
	}

	// 2. 布置边缘瘴气裂隙
	struct Pos {
		uint32_t x = 0;
		uint32_t y = 0;
	};
	std::vector<Pos> rifts;
	for (uint32_t attempt = 0; attempt < 800 && rifts.size() < m_cfg.initial_blight_rifts; ++attempt) {
		const uint32_t tx = rng.range_u32(4, width - 5);
		const uint32_t ty = rng.range_u32(4, height - 5);
		const size_t idx = static_cast<size_t>(ty) * width + tx;
		if (m_main_land_mask[idx] == 0 || m_tiles[idx].terrain == Terrain::SpiritVein) {
			continue;
		}
		const float center_dist = std::sqrt(detail::dist_sq(static_cast<float>(tx), static_cast<float>(ty), half_w, half_h));
		if (center_dist < static_cast<float>(std::min(width, height)) * 0.28f) {
			continue;
		}
		bool too_close = false;
		for (const Pos& r : rifts) {
			if (detail::dist_sq(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(r.x), static_cast<float>(r.y)) < 32.0f * 32.0f) {
				too_close = true;
				break;
			}
		}
		if (too_close) {
			continue;
		}
		m_tiles[idx].is_blight_rift = true;
		m_tiles[idx].blight = 75.0f;
		rifts.push_back(Pos{.x = tx, .y = ty});
	}

	// 3. 投放初始部族与男女始祖
	std::vector<Pos> camps;
	for (uint32_t attempt = 0; attempt < 1500 && camps.size() < m_cfg.initial_tribes; ++attempt) {
		const uint32_t tx = rng.range_u32(10, width - 11);
		const uint32_t ty = rng.range_u32(10, height - 11);
		const size_t idx = static_cast<size_t>(ty) * width + tx;
		if (m_main_land_mask[idx] == 0) {
			continue;
		}

		// 检查周围 5x5 陆地占比与食物均值
		uint32_t land_cnt = 0;
		float food_sum = 0.0f;
		for (int32_t dy = -2; dy <= 2; ++dy) {
			for (int32_t dx = -2; dx <= 2; ++dx) {
				const size_t nidx = detail::tile_index(static_cast<int32_t>(tx) + dx, static_cast<int32_t>(ty) + dy, width);
				if (m_tiles[nidx].terrain != Terrain::Water) {
					++land_cnt;
					food_sum += m_tiles[nidx].food;
				}
			}
		}
		if (land_cnt < 20 || (food_sum / static_cast<float>(land_cnt)) < 36.0f) {
			continue;
		}

		bool bad_dist = false;
		for (const Pos& r : rifts) {
			if (detail::dist_sq(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(r.x), static_cast<float>(r.y)) < 28.0f * 28.0f) {
				bad_dist = true;
				break;
			}
		}
		for (const Pos& c : camps) {
			if (detail::dist_sq(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(c.x), static_cast<float>(c.y)) < 28.0f * 28.0f) {
				bad_dist = true;
				break;
			}
		}
		if (bad_dist) {
			continue;
		}

		camps.push_back(Pos{.x = tx, .y = ty});
		const uint32_t tribe_id = m_next_tribe_id++;
		const uint16_t surname = static_cast<uint16_t>((tribe_id - 1u + static_cast<uint32_t>(m_seed % 32)) % detail::TRIBE_SURNAMES.size());

		Tribe tribe{
			.id = tribe_id,
			.surname_id = surname,
			.color_id = static_cast<uint16_t>((tribe_id - 1u) % 16u),
			.camp_x = static_cast<float>(tx) + 0.5f,
			.camp_y = static_cast<float>(ty) + 0.5f,
			.tech_mask = TechMask::NONE,
			.totem = TotemType::Ancestor,
			.faith = 0.0f,
			.highest_gen_logged = 1,
			.alive = true,
		};
		m_tribes.push_back(tribe);
		push_event(EventType::TribeFounded, tribe_id, 0, 0, 0, tribe.camp_x, tribe.camp_y);

		for (uint32_t h = 0; h < m_cfg.initial_humans_per_tribe; ++h) {
			const Sex sex = (h % 2 == 0) ? Sex::Male : Sex::Female;
			float hx = tribe.camp_x + rng.range_f32(-2.0f, 2.0f);
			float hy = tribe.camp_y + rng.range_f32(-2.0f, 2.0f);
			const int32_t htx = std::clamp(static_cast<int32_t>(hx), 0, static_cast<int32_t>(width) - 1);
			const int32_t hty = std::clamp(static_cast<int32_t>(hy), 0, static_cast<int32_t>(height) - 1);
			if (m_tiles[detail::tile_index(htx, hty, width)].terrain == Terrain::Water) {
				hx = tribe.camp_x;
				hy = tribe.camp_y;
			}
			const uint32_t age_years = rng.range_u32(16, 26);
			const uint32_t max_years = rng.range_u32(m_cfg.human_min_lifespan_years, m_cfg.human_max_lifespan_years);

			Human human{
				.id = m_next_human_id++,
				.tribe_id = tribe_id,
				.x = hx,
				.y = hy,
				.prev_x = hx,
				.prev_y = hy,
				.target_x = hx,
				.target_y = hy,
				.hp = 100.0f,
				.max_hp = 100.0f,
				.hunger = rng.range_f32(75.0f, 95.0f),
				.age = age_years * TICKS_PER_YEAR,
				.max_age = max_years * TICKS_PER_YEAR,
				.repro_cooldown = static_cast<uint16_t>(rng.range_u32(0, 180)),
				.generation = 1,
				.given_name_id = static_cast<uint16_t>(rng.next_u32() % 32u),
				.traits = TraitMask::NONE,
				.sex = sex,
				.state = HumanState::Wander,
				.facing = Facing::Down,
				.alive = true,
			};
			m_humans.push_back(human);
			m_humanity_ever_existed = true;
		}
	}

	// 4. 投放初始异兽
	for (uint32_t i = 0; i < m_cfg.initial_herbivores; ++i) {
		for (uint32_t attempt = 0; attempt < 100; ++attempt) {
			const uint32_t tx = rng.range_u32(2, width - 3);
			const uint32_t ty = rng.range_u32(2, height - 3);
			const size_t idx = static_cast<size_t>(ty) * width + tx;
			if (m_main_land_mask[idx] == 0) {
				continue;
			}
			const float bx = static_cast<float>(tx) + 0.5f;
			const float by = static_cast<float>(ty) + 0.5f;
			m_beasts.push_back(Beast{
				.id = m_next_beast_id++,
				.x = bx,
				.y = by,
				.prev_x = bx,
				.prev_y = by,
				.home_x = bx,
				.home_y = by,
				.target_x = bx,
				.target_y = by,
				.hp = 70.0f,
				.max_hp = 70.0f,
				.hunger = rng.range_f32(65.0f, 95.0f),
				.age = rng.range_u32(10, 80) * TICKS_PER_YEAR,
				.max_age = rng.range_u32(200, 300) * TICKS_PER_YEAR,
				.species_name_id = static_cast<uint8_t>(rng.next_u32() % detail::HERBIVORE_NAMES.size()),
				.species = BeastSpecies::Herbivore,
				.state = BeastState::Patrol,
				.alive = true,
			});
			break;
		}
	}

	for (uint32_t i = 0; i < m_cfg.initial_predators; ++i) {
		for (uint32_t attempt = 0; attempt < 200; ++attempt) {
			const uint32_t tx = rng.range_u32(4, width - 5);
			const uint32_t ty = rng.range_u32(4, height - 5);
			const size_t idx = static_cast<size_t>(ty) * width + tx;
			if (m_main_land_mask[idx] == 0) {
				continue;
			}
			const float bx = static_cast<float>(tx) + 0.5f;
			const float by = static_cast<float>(ty) + 0.5f;
			bool near_camp = false;
			for (const Tribe& tr : m_tribes) {
				if (detail::dist_sq(bx, by, tr.camp_x, tr.camp_y) < 22.0f * 22.0f) {
					near_camp = true;
					break;
				}
			}
			if (near_camp) {
				continue;
			}
			m_beasts.push_back(Beast{
				.id = m_next_beast_id++,
				.x = bx,
				.y = by,
				.prev_x = bx,
				.prev_y = by,
				.home_x = bx,
				.home_y = by,
				.target_x = bx,
				.target_y = by,
				.hp = 240.0f,
				.max_hp = 240.0f,
				.hunger = rng.range_f32(65.0f, 95.0f),
				.age = rng.range_u32(45, 92) * TICKS_PER_YEAR,
				.max_age = rng.range_u32(500, 900) * TICKS_PER_YEAR,
				.species_name_id = static_cast<uint8_t>(rng.next_u32() % detail::PREDATOR_NAMES.size()),
				.species = BeastSpecies::Predator,
				.state = BeastState::Patrol,
				.alive = true,
			});
			break;
		}
	}

	rebuild_spatial_grids();
	return {};
}

} // namespace core
