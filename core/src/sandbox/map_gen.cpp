#include "names_table.h"
#include "rng.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace core {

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
	const auto map_res = m_map.generate(width, height, m_seed);
	if (!map_res) {
		return std::unexpected(Error::InvalidDimensions);
	}

	m_reserved_herb.assign(total_tiles, 0.0f);
	m_reserved_meat.assign(total_tiles, 0.0f);
	m_humans.clear();
	m_beasts.clear();
	m_tribes.clear();
	m_event_logs.clear();
	m_event_logs.reserve(2048);

	const auto tiles = m_map.tiles();
	const auto main_land = m_map.main_land_mask();

	struct Pos {
		uint32_t x = 0;
		uint32_t y = 0;
	};
	std::vector<Pos> rifts;
	for (uint32_t y = 0; y < height; ++y) {
		for (uint32_t x = 0; x < width; ++x) {
			const size_t idx = static_cast<size_t>(y) * width + x;
			if ((tiles[idx].surface_flags & core::map::SurfaceFlag::BLIGHT_RIFT) != 0u) {
				rifts.push_back(Pos{.x = x, .y = y});
			}
		}
	}

	// 1. 投放初始部族与男女始祖（同步建立地图聚落）
	std::vector<Pos> camps;
	for (uint32_t attempt = 0; attempt < 2000 && camps.size() < m_cfg.initial_tribes; ++attempt) {
		const uint32_t tx = rng.range_u32(8, width - 9);
		const uint32_t ty = rng.range_u32(8, height - 9);
		const size_t idx = static_cast<size_t>(ty) * width + tx;
		if (main_land[idx] == 0) {
			continue;
		}
		const core::map::MapTile& center_tile = tiles[idx];
		if (center_tile.biome == core::map::Biome::Water || center_tile.blight > 25.0f) {
			continue;
		}
		if (attempt < 1000 && center_tile.biome != core::map::Biome::LushGrassland
			&& center_tile.biome != core::map::Biome::Plains
			&& center_tile.biome != core::map::Biome::Forest) {
			continue;
		}

		// 检查周围 5x5 陆地占比与食物均值
		uint32_t land_cnt = 0;
		float food_sum = 0.0f;
		for (int32_t dy = -2; dy <= 2; ++dy) {
			for (int32_t dx = -2; dx <= 2; ++dx) {
				const size_t nidx = detail::tile_index(static_cast<int32_t>(tx) + dx, static_cast<int32_t>(ty) + dy, width);
				if (tiles[nidx].biome != core::map::Biome::Water) {
					++land_cnt;
					food_sum += tiles[nidx].herb_food + tiles[nidx].meat_food;
				}
			}
		}
		const float min_avg_food = (attempt < 1200) ? 28.0f : 12.0f;
		if (land_cnt < 18 || (food_sum / static_cast<float>(land_cnt)) < min_avg_food) {
			continue;
		}

		bool bad_dist = false;
		const float min_rift_d2 = (attempt < 1200) ? (24.0f * 24.0f) : (14.0f * 14.0f);
		for (const Pos& r : rifts) {
			if (detail::dist_sq(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(r.x), static_cast<float>(r.y)) < min_rift_d2) {
				bad_dist = true;
				break;
			}
		}
		for (const Pos& c : camps) {
			if (detail::dist_sq(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(c.x), static_cast<float>(c.y)) < 24.0f * 24.0f) {
				bad_dist = true;
				break;
			}
		}
		if (bad_dist) {
			continue;
		}

		camps.push_back(Pos{.x = tx, .y = ty});
		(void)m_map.place_settlement(static_cast<int32_t>(tx), static_cast<int32_t>(ty), false);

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
			if (tiles[detail::tile_index(htx, hty, width)].biome == core::map::Biome::Water) {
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

	// 2. 投放初始食草异兽（偏好草地/草原）
	for (uint32_t i = 0; i < m_cfg.initial_herbivores; ++i) {
		for (uint32_t attempt = 0; attempt < 140; ++attempt) {
			const uint32_t tx = rng.range_u32(2, width - 3);
			const uint32_t ty = rng.range_u32(2, height - 3);
			const size_t idx = static_cast<size_t>(ty) * width + tx;
			if (main_land[idx] == 0) {
				continue;
			}
			const auto b = tiles[idx].biome;
			if (attempt < 80 && b != core::map::Biome::LushGrassland && b != core::map::Biome::Plains) {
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

	// 3. 投放初始掠食凶兽（偏好森林/山地，远离部族中心）
	for (uint32_t i = 0; i < m_cfg.initial_predators; ++i) {
		for (uint32_t attempt = 0; attempt < 220; ++attempt) {
			const uint32_t tx = rng.range_u32(4, width - 5);
			const uint32_t ty = rng.range_u32(4, height - 5);
			const size_t idx = static_cast<size_t>(ty) * width + tx;
			if (main_land[idx] == 0) {
				continue;
			}
			const auto b = tiles[idx].biome;
			if (attempt < 120 && b != core::map::Biome::Forest && b != core::map::Biome::Mountain) {
				continue;
			}
			const float bx = static_cast<float>(tx) + 0.5f;
			const float by = static_cast<float>(ty) + 0.5f;
			bool near_camp = false;
			for (const Tribe& tr : m_tribes) {
				if (detail::dist_sq(bx, by, tr.camp_x, tr.camp_y) < 20.0f * 20.0f) {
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
