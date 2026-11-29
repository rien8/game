#include "rng.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace core {

void WorldSim::step_environment() noexcept {
	const uint32_t w = m_width;
	const uint32_t h = m_height;
	const bool do_env_tick = (m_tick_count % 10u) == 0u;
	TileGrid map = grid();
	GridSpan2D<float> scratch{m_blight_scratch.data(), static_cast<size_t>(h), static_cast<size_t>(w)};

	if (do_env_tick) {
		for (size_t y = 0; y < h; ++y) {
			for (size_t x = 0; x < w; ++x) {
				scratch[y, x] = map[y, x].blight;
			}
		}

		for (size_t y = 0; y < h; ++y) {
			for (size_t x = 0; x < w; ++x) {
				Tile& t = map[y, x];

				if (t.rift_suppressed_ticks > 0) {
					t.rift_suppressed_ticks = static_cast<uint16_t>(std::max<int32_t>(0, static_cast<int32_t>(t.rift_suppressed_ticks) - 10));
				}

				if (t.terrain == Terrain::Water) {
					t.blight = std::max(0.0f, t.blight - m_cfg.blight_natural_decay * 16.0f);
					continue;
				}

				const detail::TerrainSpec& spec = detail::terrain_spec(t.terrain);

				// 1. 灵气回归与煞气压制（10 Tick 步长等价）
				const float qi_delta = 10.0f * (0.02f * (spec.base_qi - t.qi) - 0.004f * std::max(0.0f, t.blight - 40.0f));
				t.qi = std::clamp(t.qi + qi_delta, 0.0f, 100.0f);

				// 2. 瘴气裂隙渗出、扩散与衰减
				float cur_b = scratch[y, x];
				if (t.is_blight_rift && t.rift_suppressed_ticks == 0) {
					cur_b = std::min(100.0f, cur_b + m_cfg.rift_blight_output * 10.0f);
				}
				float max_nbr = 0.0f;
				if (x > 0) {
					max_nbr = std::max(max_nbr, scratch[y, x - 1]);
				}
				if (x + 1 < w) {
					max_nbr = std::max(max_nbr, scratch[y, x + 1]);
				}
				if (y > 0) {
					max_nbr = std::max(max_nbr, scratch[y - 1, x]);
				}
				if (y + 1 < h) {
					max_nbr = std::max(max_nbr, scratch[y + 1, x]);
				}
				const float diff = std::max(0.0f, max_nbr - cur_b - 6.0f);
				const float terrain_damp = (t.terrain == Terrain::SpiritVein) ? 0.25f : 1.0f;
				const float vein_cleanse = (t.terrain == Terrain::SpiritVein) ? 0.80f : 0.0f;
				t.blight = std::clamp(
					cur_b + (m_cfg.blight_diffusion_rate * 10.0f) * terrain_damp * diff
					- (m_cfg.blight_natural_decay * 10.0f) - vein_cleanse,
					0.0f,
					100.0f
				);

				// 3. 食物再生与枯萎
				const float food_grow = 10.0f * m_cfg.food_growth_per_qi * t.qi * (1.0f - t.food / spec.max_food);
				const float food_decay = 10.0f * m_cfg.food_blight_penalty * std::max(0.0f, t.blight - 20.0f);
				t.food = std::clamp(t.food + food_grow - food_decay, 0.0f, spec.max_food);
			}
		}
	}

	// 5. 周期大劫（35~45 年触发一次）
	if (m_tick_count >= m_next_calamity_tick) {
		detail::Rng rng{.state = m_rng_state};
		++m_calamity_count;
		m_next_calamity_tick = m_tick_count + static_cast<uint64_t>(rng.range_u32(m_cfg.calamity_min_years, m_cfg.calamity_max_years)) * TICKS_PER_YEAR;

		if (rng.chance(0.5f)) {
			// 灾异 A：煞潮喷发
			int32_t epic_x = static_cast<int32_t>(w / 2);
			int32_t epic_y = static_cast<int32_t>(h / 2);
			std::vector<size_t> rift_indices;
			for (size_t i = 0; i < m_tiles.size(); ++i) {
				if (m_tiles[i].is_blight_rift && m_tiles[i].rift_suppressed_ticks == 0) {
					rift_indices.push_back(i);
				}
			}
			if (!rift_indices.empty()) {
				const size_t chosen = rift_indices[rng.next_u32() % rift_indices.size()];
				epic_x = static_cast<int32_t>(chosen % w);
				epic_y = static_cast<int32_t>(chosen / w);
			} else {
				for (uint32_t k = 0; k < 50; ++k) {
					const uint32_t rx = rng.range_u32(8, w - 9);
					const uint32_t ry = rng.range_u32(8, h - 9);
					const size_t ridx = static_cast<size_t>(ry) * w + rx;
					if (m_main_land_mask[ridx] != 0) {
						epic_x = static_cast<int32_t>(rx);
						epic_y = static_cast<int32_t>(ry);
						break;
					}
				}
			}

			constexpr int32_t R = 9;
			for (int32_t dy = -R; dy <= R; ++dy) {
				for (int32_t dx = -R; dx <= R; ++dx) {
					const int32_t nx = epic_x + dx;
					const int32_t ny = epic_y + dy;
					if (!detail::in_bounds(nx, ny, w, h)) {
						continue;
					}
					const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
					if (d > static_cast<float>(R)) {
						continue;
					}
					Tile& nt = map[static_cast<size_t>(ny), static_cast<size_t>(nx)];
					if (nt.terrain != Terrain::Water) {
						nt.blight = std::min(100.0f, nt.blight + 90.0f * (1.0f - d / static_cast<float>(R)));
					}
				}
			}
			push_event(EventType::Calamity, 0, 0, 0, 0, static_cast<float>(epic_x), static_cast<float>(epic_y));
		} else {
			// 灾异 B：凶兽狂潮
			uint32_t alive_pred = 0;
			for (const Beast& b : m_beasts) {
				if (b.alive && b.species == BeastSpecies::Predator) {
					++alive_pred;
				}
			}

			float spawn_x = static_cast<float>(w / 2);
			float spawn_y = static_cast<float>(h / 2);
			const uint32_t to_spawn = std::min(2u + m_calamity_count / 3u, 5u);
			for (uint32_t i = 0; i < to_spawn && alive_pred < m_cfg.max_predators; ++i) {
				for (uint32_t attempt = 0; attempt < 120; ++attempt) {
					const uint32_t tx = rng.range_u32(4, w - 5);
					const uint32_t ty = rng.range_u32(4, h - 5);
					const size_t idx = static_cast<size_t>(ty) * w + tx;
					if (m_main_land_mask[idx] == 0) {
						continue;
					}
					spawn_x = static_cast<float>(tx) + 0.5f;
					spawn_y = static_cast<float>(ty) + 0.5f;
					m_beasts.push_back(Beast{
						.id = m_next_beast_id++,
						.x = spawn_x,
						.y = spawn_y,
						.prev_x = spawn_x,
						.prev_y = spawn_y,
						.home_x = spawn_x,
						.home_y = spawn_y,
						.target_x = spawn_x,
						.target_y = spawn_y,
						.hp = 320.0f,
						.max_hp = 320.0f,
						.hunger = 55.0f,
						.age = ((i == 0 && m_calamity_count >= 1) ? 99u : rng.range_u32(30, 85)) * TICKS_PER_YEAR,
						.max_age = rng.range_u32(500, 900) * TICKS_PER_YEAR,
						.species_name_id = static_cast<uint8_t>(rng.next_u32() % 4u),
						.species = BeastSpecies::Predator,
						.state = BeastState::Patrol,
						.raid_active = (i > 0),
						.alive = true,
					});
					++alive_pred;
					break;
				}
			}

			// 将附近 3 头凶兽驱向最近存活部族
			uint32_t rallied = 0;
			for (Beast& b : m_beasts) {
				if (!b.alive || b.species != BeastSpecies::Predator || rallied >= 3) {
					continue;
				}
				float best_d2 = 1e12f;
				float tx = b.x;
				float ty = b.y;
				for (const Tribe& tr : m_tribes) {
					if (!tr.alive) {
						continue;
					}
					const float d2 = detail::dist_sq(b.x, b.y, tr.camp_x, tr.camp_y);
					if (d2 < best_d2) {
						best_d2 = d2;
						tx = tr.camp_x;
						ty = tr.camp_y;
					}
				}
				b.raid_active = true;
				b.target_x = tx;
				b.target_y = ty;
				++rallied;
			}
			push_event(EventType::Calamity, 0, 0, 1, 0, spawn_x, spawn_y);
		}
	}
}

} // namespace core
