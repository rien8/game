#include "rng.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"
#include "spatial_grid.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace core {

std::expected<CastOutcome, Error> WorldSim::cast_power(
	PowerId power,
	int32_t tile_x,
	int32_t tile_y
) noexcept {
	if (!detail::in_bounds(tile_x, tile_y, m_width, m_height)) {
		return std::unexpected(Error::OutOfBounds);
	}

	detail::Rng rng{.state = m_rng_state};
	const float fx = static_cast<float>(tile_x) + 0.5f;
	const float fy = static_cast<float>(tile_y) + 0.5f;

	switch (power) {
		case PowerId::GatherQi: {
			if (m_cd_gather_qi > 0) {
				return std::unexpected(Error::PowerOnCooldown);
			}
			if (m_heaven_essence < m_cfg.power_gather_qi_cost) {
				return std::unexpected(Error::InsufficientEssence);
			}
			m_heaven_essence -= m_cfg.power_gather_qi_cost;
			m_cd_gather_qi = m_cfg.power_gather_qi_cd_ticks;

			CastOutcome out{
				.power = PowerId::GatherQi,
				.essence_spent = m_cfg.power_gather_qi_cost,
			};

			const auto tiles = m_map.tiles();
			const bool had_vein = (tiles[detail::tile_index(tile_x, tile_y, m_width)].surface_flags & core::map::SurfaceFlag::SPIRIT_VEIN) != 0u;
			(void)m_map.apply_divine_intervention(core::map::DivineMapPower::GatherQi, tile_x, tile_y);
			const bool has_vein = (m_map.tiles()[detail::tile_index(tile_x, tile_y, m_width)].surface_flags & core::map::SurfaceFlag::SPIRIT_VEIN) != 0u;
			out.spirit_vein_created = (!had_vein && has_vein);

			for (Human& hm : m_humans) {
				if (!hm.alive) {
					continue;
				}
				if (detail::dist_sq(hm.x, hm.y, fx, fy) <= m_cfg.power_gather_qi_radius * m_cfg.power_gather_qi_radius) {
					++out.affected_humans;
					hm.miracle_witness_ticks = 180;
					Tribe& tr = m_tribes[hm.tribe_id - 1u];
					tr.faith += 1.2f;
					if (rng.chance(0.30f)) {
						tr.totem = TotemType::SpiritSpring;
					}
				}
			}

			push_event(EventType::DivineMiracle, 0, 0, static_cast<uint32_t>(PowerId::GatherQi), 0, fx, fy);
			return out;
		}

		case PowerId::HeavenThunder: {
			if (m_cd_thunder > 0) {
				return std::unexpected(Error::PowerOnCooldown);
			}
			if (m_heaven_essence < m_cfg.power_thunder_cost) {
				return std::unexpected(Error::InsufficientEssence);
			}
			m_heaven_essence -= m_cfg.power_thunder_cost;
			m_cd_thunder = m_cfg.power_thunder_cd_ticks;

			CastOutcome out{
				.power = PowerId::HeavenThunder,
				.essence_spent = m_cfg.power_thunder_cost,
			};

			(void)m_map.apply_divine_intervention(core::map::DivineMapPower::HeavenThunder, tile_x, tile_y);

			const float inner_r2 = m_cfg.power_thunder_inner_radius * m_cfg.power_thunder_inner_radius;
			const float outer_r2 = m_cfg.power_thunder_outer_radius * m_cfg.power_thunder_outer_radius;

			for (Beast& b : m_beasts) {
				if (!b.alive) {
					continue;
				}
				const float d2 = detail::dist_sq(b.x, b.y, fx, fy);
				if (d2 <= inner_r2) {
					b.hp -= 190.0f;
					++out.affected_beasts;
					if (b.hp <= 0.0f) {
						b.alive = false;
						if (b.is_ancient_yao) {
							++m_ancient_yao_slain_count;
							push_event(EventType::AncientYaoSlain, 0, b.id, b.yao_prefix_id, b.species_name_id, b.x, b.y);
						}
					}
				} else if (d2 <= outer_r2) {
					b.hp -= 65.0f;
					++out.affected_beasts;
					if (b.hp <= 0.0f) {
						b.alive = false;
						// 外圈补刀同样算“天雷诛妖”，必须计入统计并写入史诗事件，
						// 否则与内圈击杀口径不一致（《大荒纪事》会漏记）。
						if (b.is_ancient_yao) {
							++m_ancient_yao_slain_count;
							push_event(EventType::AncientYaoSlain, 0, b.id, b.yao_prefix_id, b.species_name_id, b.x, b.y);
						}
					} else if (!b.is_ancient_yao) {
						b.state = BeastState::Flee;
					}
				}
			}

			for (Human& hm : m_humans) {
				if (!hm.alive) {
					continue;
				}
				const float d2 = detail::dist_sq(hm.x, hm.y, fx, fy);
				if (d2 <= inner_r2) {
					// 内圈天威无差别毁伤
					hm.hp -= 85.0f;
					++out.affected_humans;
					if (hm.hp <= 0.0f) {
						kill_human(hm);
					}
				} else if (d2 <= outer_r2) {
					++out.affected_humans;
					hm.miracle_witness_ticks = 180;
					Tribe& tr = m_tribes[hm.tribe_id - 1u];
					tr.faith += 4.5f;
					tr.totem = TotemType::Thunder;
					if ((tr.tech_mask & TechMask::FIRECRAFT) == 0u && rng.chance(0.35f)) {
						tr.tech_mask |= TechMask::FIRECRAFT;
						push_event(EventType::TechAwakened, tr.id, 0, TechMask::FIRECRAFT, 0, hm.x, hm.y);
					} else if ((tr.tech_mask & TechMask::FIRECRAFT) != 0u && tr.blessed_births_left < 10u) {
						tr.blessed_births_left = static_cast<uint16_t>(tr.blessed_births_left + 1u);
					}
				}
			}

			push_event(EventType::DivineMiracle, 0, 0, static_cast<uint32_t>(PowerId::HeavenThunder), 0, fx, fy);
			return out;
		}

		case PowerId::Enlighten: {
			if (m_cd_enlighten > 0) {
				return std::unexpected(Error::PowerOnCooldown);
			}
			if (m_heaven_essence < m_cfg.power_enlighten_cost) {
				return std::unexpected(Error::InsufficientEssence);
			}

			// 寻找半径 8 格内最近的存活部族
			const float r2 = m_cfg.power_enlighten_radius * m_cfg.power_enlighten_radius;
			uint32_t target_tribe_id = 0;
			float best_d2 = r2;

			for (const Tribe& tr : m_tribes) {
				if (!tr.alive) {
					continue;
				}
				const float d2 = detail::dist_sq(tr.camp_x, tr.camp_y, fx, fy);
				if (d2 <= best_d2) {
					best_d2 = d2;
					target_tribe_id = tr.id;
				}
			}
			if (target_tribe_id == 0u) {
				for (const Human& hm : m_humans) {
					if (!hm.alive) {
						continue;
					}
					const float d2 = detail::dist_sq(hm.x, hm.y, fx, fy);
					if (d2 <= best_d2) {
						best_d2 = d2;
						target_tribe_id = hm.tribe_id;
					}
				}
			}

			if (target_tribe_id == 0u) {
				return std::unexpected(Error::NoTargetTribe);
			}

			m_heaven_essence -= m_cfg.power_enlighten_cost;
			m_cd_enlighten = m_cfg.power_enlighten_cd_ticks;

			Tribe& tr = m_tribes[target_tribe_id - 1u];
			CastOutcome out{
				.power = PowerId::Enlighten,
				.essence_spent = m_cfg.power_enlighten_cost,
				.target_tribe_id = target_tribe_id,
			};

			uint32_t missing[3]{};
			uint32_t missing_cnt = 0;
			if ((tr.tech_mask & TechMask::FIRECRAFT) == 0u) {
				missing[missing_cnt++] = TechMask::FIRECRAFT;
			}
			if ((tr.tech_mask & TechMask::HUNTING) == 0u) {
				missing[missing_cnt++] = TechMask::HUNTING;
			}
			if ((tr.tech_mask & TechMask::HERBOLOGY) == 0u) {
				missing[missing_cnt++] = TechMask::HERBOLOGY;
			}

			if (missing_cnt > 0u) {
				const uint32_t chosen = missing[rng.next_u32() % missing_cnt];
				tr.tech_mask |= chosen;
				out.unlocked_tech = chosen;
				push_event(EventType::TechAwakened, tr.id, 0, chosen, 0, tr.camp_x, tr.camp_y);
			} else {
				tr.blessed_births_left = static_cast<uint16_t>(tr.blessed_births_left + 10u);
			}

			for (Human& hm : m_humans) {
				if (hm.alive && hm.tribe_id == target_tribe_id) {
					hm.hp = hm.max_hp;
					hm.hunger = std::min(100.0f, hm.hunger + 35.0f);
					hm.miracle_witness_ticks = 180;
					++out.affected_humans;
				}
			}

			const int32_t camp_tx = std::clamp(static_cast<int32_t>(tr.camp_x), 0, static_cast<int32_t>(m_width) - 1);
			const int32_t camp_ty = std::clamp(static_cast<int32_t>(tr.camp_y), 0, static_cast<int32_t>(m_height) - 1);
			(void)m_map.apply_activity_pressure(core::map::ActivityKind::Fertilize, camp_tx, camp_ty, 4.0f, 0.35f);

			push_event(EventType::DivineMiracle, tr.id, 0, static_cast<uint32_t>(PowerId::Enlighten), out.unlocked_tech, tr.camp_x, tr.camp_y);
			return out;
		}
	}

	return std::unexpected(Error::UnknownPower);
}

} // namespace core
