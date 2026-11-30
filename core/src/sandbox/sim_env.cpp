#include "rng.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace core {

void WorldSim::evacuate_water_entities() noexcept {
	const uint32_t w = m_width;
	const uint32_t h = m_height;
	const auto tiles = m_map.tiles();
	if (tiles.empty() || w == 0 || h == 0) {
		return;
	}

	const auto find_nearest_land = [&](int32_t sx, int32_t sy, int32_t& out_x, int32_t& out_y) noexcept -> bool {
		for (int32_t r = 1; r <= 20; ++r) {
			for (int32_t dy = -r; dy <= r; ++dy) {
				for (int32_t dx = -r; dx <= r; ++dx) {
					if (std::abs(dx) != r && std::abs(dy) != r) {
						continue;
					}
					const int32_t nx = sx + dx;
					const int32_t ny = sy + dy;
					if (!detail::in_bounds(nx, ny, w, h)) {
						continue;
					}
					if (tiles[detail::tile_index(nx, ny, w)].biome != core::map::Biome::Water) {
						out_x = nx;
						out_y = ny;
						return true;
					}
				}
			}
		}
		return false;
	};

	for (Human& hm : m_humans) {
		if (!hm.alive) {
			continue;
		}
		const int32_t tx = std::clamp(static_cast<int32_t>(hm.x), 0, static_cast<int32_t>(w) - 1);
		const int32_t ty = std::clamp(static_cast<int32_t>(hm.y), 0, static_cast<int32_t>(h) - 1);
		if (tiles[detail::tile_index(tx, ty, w)].biome == core::map::Biome::Water) {
			int32_t lx = tx;
			int32_t ly = ty;
			if (find_nearest_land(tx, ty, lx, ly)) {
				release_human_reservation(hm);
				hm.x = static_cast<float>(lx) + 0.5f;
				hm.y = static_cast<float>(ly) + 0.5f;
				hm.prev_x = hm.x;
				hm.prev_y = hm.y;
				hm.target_x = hm.x;
				hm.target_y = hm.y;
				hm.intent.type = ActionType::Wander;
				hm.intent.target_tx = static_cast<int16_t>(lx);
				hm.intent.target_ty = static_cast<int16_t>(ly);
				hm.intent.commit_ticks = 4;
				hm.intent.timeout_ticks = 20;
				hm.state = HumanState::Wander;
			}
		}
	}

	for (Beast& b : m_beasts) {
		if (!b.alive) {
			continue;
		}
		const int32_t tx = std::clamp(static_cast<int32_t>(b.x), 0, static_cast<int32_t>(w) - 1);
		const int32_t ty = std::clamp(static_cast<int32_t>(b.y), 0, static_cast<int32_t>(h) - 1);
		if (tiles[detail::tile_index(tx, ty, w)].biome == core::map::Biome::Water) {
			int32_t lx = tx;
			int32_t ly = ty;
			if (find_nearest_land(tx, ty, lx, ly)) {
				b.x = static_cast<float>(lx) + 0.5f;
				b.y = static_cast<float>(ly) + 0.5f;
				b.prev_x = b.x;
				b.prev_y = b.y;
				b.target_x = b.x;
				b.target_y = b.y;
				b.state = BeastState::Flee;
			}
		}
	}
}

std::expected<void, Error> WorldSim::trigger_calamity_at(
	core::map::MapCalamityKind kind,
	int32_t tx,
	int32_t ty,
	float radius
) noexcept {
	const auto res = m_map.trigger_calamity(kind, tx, ty, radius);
	if (!res) {
		return std::unexpected(Error::OutOfBounds);
	}

	const uint32_t w = m_width;
	const uint32_t h = m_height;
	const float fx = static_cast<float>(tx) + 0.5f;
	const float fy = static_cast<float>(ty) + 0.5f;

	if (kind == core::map::MapCalamityKind::BlightEruption) {
		detail::Rng rng{.state = m_rng_state};
		const auto main_land = m_map.main_land_mask();

		uint32_t alive_pred = 0;
		for (const Beast& b : m_beasts) {
			if (b.alive && b.species == BeastSpecies::Predator) {
				++alive_pred;
			}
		}

		float spawn_x = fx;
		float spawn_y = fy;
		const uint32_t to_spawn = std::min(2u + m_calamity_count / 3u, 5u);
		for (uint32_t i = 0; i < to_spawn && alive_pred < m_cfg.max_predators; ++i) {
			for (uint32_t attempt = 0; attempt < 120; ++attempt) {
				const uint32_t rx = rng.range_u32(4, w - 5);
				const uint32_t ry = rng.range_u32(4, h - 5);
				const size_t idx = static_cast<size_t>(ry) * w + rx;
				if (main_land[idx] == 0) {
					continue;
				}
				spawn_x = static_cast<float>(rx) + 0.5f;
				spawn_y = static_cast<float>(ry) + 0.5f;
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
					.age = rng.range_u32(30, 85) * TICKS_PER_YEAR,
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

		// 将震中 30 格内的 3 头凶兽驱向最近存活部族（只惊动“附近”的兽，不能隔半张图拉仇恨）
		uint32_t rallied = 0;
		for (Beast& b : m_beasts) {
			if (!b.alive || b.species != BeastSpecies::Predator || rallied >= 3) {
				continue;
			}
			if (detail::dist_sq(b.x, b.y, fx, fy) > 30.0f * 30.0f) {
				continue;
			}
			float best_d2 = 1e12f;
			float target_tx = b.x;
			float target_ty = b.y;
			for (const Tribe& tr : m_tribes) {
				if (!tr.alive) {
					continue;
				}
				const float d2 = detail::dist_sq(b.x, b.y, tr.camp_x, tr.camp_y);
				if (d2 < best_d2) {
					best_d2 = d2;
					target_tx = tr.camp_x;
					target_ty = tr.camp_y;
				}
			}
			b.raid_active = true;
			b.target_x = target_tx;
			b.target_y = target_ty;
			++rallied;
		}
	} else if (kind == core::map::MapCalamityKind::Deluge) {
		evacuate_water_entities();
	} else if (kind == core::map::MapCalamityKind::MountainUpheaval) {
		const float r2 = (radius * 0.6f) * (radius * 0.6f);
		for (Human& hm : m_humans) {
			if (!hm.alive) {
				continue;
			}
			if (detail::dist_sq(hm.x, hm.y, fx, fy) <= r2) {
				hm.hp = std::max(10.0f, hm.hp - 15.0f);
				hm.state = HumanState::Flee;
			}
		}
		for (Beast& b : m_beasts) {
			if (!b.alive) {
				continue;
			}
			if (detail::dist_sq(b.x, b.y, fx, fy) <= r2) {
				b.hp = std::max(15.0f, b.hp - 25.0f);
				b.state = BeastState::Flee;
			}
		}
		evacuate_water_entities();
	}

	push_event(EventType::Calamity, 0, 0, static_cast<uint32_t>(kind), 0, fx, fy);
	return {};
}

void WorldSim::step_environment() noexcept {
	m_map.step(1);

	const uint32_t w = m_width;
	const uint32_t h = m_height;

	// 周期大劫（35~45 年触发一次，轮换/随机四类天地灾异）
	if (m_tick_count >= m_next_calamity_tick) {
		detail::Rng rng{.state = m_rng_state};
		++m_calamity_count;
		m_next_calamity_tick = m_tick_count + static_cast<uint64_t>(rng.range_u32(m_cfg.calamity_min_years, m_cfg.calamity_max_years)) * TICKS_PER_YEAR;

		const auto tiles = m_map.tiles();
		const auto main_land = m_map.main_land_mask();

		const auto kind = static_cast<core::map::MapCalamityKind>(rng.range_u32(0, 3));
		int32_t epic_x = static_cast<int32_t>(w / 2);
		int32_t epic_y = static_cast<int32_t>(h / 2);

		if (kind == core::map::MapCalamityKind::BlightEruption) {
			std::vector<size_t> rift_indices;
			for (size_t i = 0; i < tiles.size(); ++i) {
				if ((tiles[i].surface_flags & core::map::SurfaceFlag::BLIGHT_RIFT) != 0u
					&& (tiles[i].surface_flags & core::map::SurfaceFlag::RIFT_SUPPRESSED) == 0u) {
					rift_indices.push_back(i);
				}
			}
			if (!rift_indices.empty()) {
				const size_t chosen = rift_indices[rng.next_u32() % rift_indices.size()];
				epic_x = static_cast<int32_t>(chosen % w);
				epic_y = static_cast<int32_t>(chosen / w);
			}
		} else {
			for (uint32_t k = 0; k < 80; ++k) {
				const uint32_t rx = rng.range_u32(8, w - 9);
				const uint32_t ry = rng.range_u32(8, h - 9);
				const size_t ridx = static_cast<size_t>(ry) * w + rx;
				if (main_land[ridx] == 0) {
					continue;
				}
				if (kind == core::map::MapCalamityKind::Deluge && tiles[ridx].elevation > 0.56f && k < 50) {
					continue;
				}
				epic_x = static_cast<int32_t>(rx);
				epic_y = static_cast<int32_t>(ry);
				break;
			}
		}

		(void)trigger_calamity_at(kind, epic_x, epic_y, 9.0f);
	}
}

} // namespace core
