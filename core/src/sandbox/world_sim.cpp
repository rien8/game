#include "names_table.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"
#include "spatial_grid.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace core {

std::string_view to_string(Error error) noexcept {
	switch (error) {
		case Error::InvalidDimensions: return "InvalidDimensions";
		case Error::OutOfBounds: return "OutOfBounds";
		case Error::UnknownPower: return "UnknownPower";
		case Error::InsufficientEssence: return "InsufficientEssence";
		case Error::PowerOnCooldown: return "PowerOnCooldown";
		case Error::NoTargetTribe: return "NoTargetTribe";
		case Error::InvalidTargetTerrain: return "InvalidTargetTerrain";
	}
	return "Unknown";
}

void WorldSim::rebuild_spatial_grids() noexcept {
	detail::build_grid(m_width, m_height, m_human_grid_head, m_human_grid_next, m_humans);
	detail::build_grid(m_width, m_height, m_beast_grid_head, m_beast_grid_next, m_beasts);
}

void WorldSim::step(uint32_t steps) noexcept {
	if (m_width == 0 || m_height == 0) {
		return;
	}
	for (uint32_t s = 0; s < steps; ++s) {
		++m_tick_count;
		if (m_cd_gather_qi > 0) {
			--m_cd_gather_qi;
		}
		if (m_cd_thunder > 0) {
			--m_cd_thunder;
		}
		if (m_cd_enlighten > 0) {
			--m_cd_enlighten;
		}

		for (Human& hm : m_humans) {
			hm.prev_x = hm.x;
			hm.prev_y = hm.y;
		}
		for (Beast& b : m_beasts) {
			b.prev_x = b.x;
			b.prev_y = b.y;
		}

		rebuild_spatial_grids();
		step_environment();
		step_humans_and_tribes();
		step_beasts();
		step_activity_pressure();
		step_economy_and_checks();
	}
}

void WorldSim::step_activity_pressure() noexcept {
	if ((m_tick_count % 60u) != 0u || m_width == 0 || m_height == 0) {
		return;
	}
	const auto tiles = m_map.tiles();
	if (tiles.empty()) {
		return;
	}

	// 1. 部族聚落伐木开垦 / 灵泉滋养
	for (const Tribe& tr : m_tribes) {
		if (!tr.alive) {
			continue;
		}
		const int32_t cx = std::clamp(static_cast<int32_t>(tr.camp_x), 0, static_cast<int32_t>(m_width) - 1);
		const int32_t cy = std::clamp(static_cast<int32_t>(tr.camp_y), 0, static_cast<int32_t>(m_height) - 1);
		if (tr.member_count >= 25u || (tr.tech_mask & TechMask::FIRECRAFT) != 0u) {
			(void)m_map.apply_activity_pressure(core::map::ActivityKind::Deforest, cx, cy, 3.5f, 0.08f);
		}
		if (tr.totem == TotemType::SpiritSpring) {
			(void)m_map.apply_activity_pressure(core::map::ActivityKind::Fertilize, cx, cy, 3.5f, 0.07f);
		}
	}

	// 2. 高频采食过度放牧抽样（最多 4 处）
	uint32_t overgraze_cnt = 0;
	for (size_t i = 0; i < m_humans.size() && overgraze_cnt < 4u; i += 7u) {
		const Human& hm = m_humans[i];
		if (!hm.alive || hm.state != HumanState::Forage) {
			continue;
		}
		const int32_t tx = std::clamp(static_cast<int32_t>(hm.x), 0, static_cast<int32_t>(m_width) - 1);
		const int32_t ty = std::clamp(static_cast<int32_t>(hm.y), 0, static_cast<int32_t>(m_height) - 1);
		if (tiles[detail::tile_index(tx, ty, m_width)].herb_food < 20.0f) {
			(void)m_map.apply_activity_pressure(core::map::ActivityKind::Overgraze, tx, ty, 2.2f, 0.08f);
			++overgraze_cnt;
		}
	}

	// 3. 兽潮/老妖踩踏与高灵区食草灵兽瑞泽抽样
	uint32_t trample_cnt = 0;
	uint32_t fertilize_cnt = 0;
	for (const Beast& b : m_beasts) {
		if (!b.alive) {
			continue;
		}
		const int32_t tx = std::clamp(static_cast<int32_t>(b.x), 0, static_cast<int32_t>(m_width) - 1);
		const int32_t ty = std::clamp(static_cast<int32_t>(b.y), 0, static_cast<int32_t>(m_height) - 1);
		if (b.species == BeastSpecies::Predator && (b.raid_active || b.is_ancient_yao) && trample_cnt < 3u) {
			(void)m_map.apply_activity_pressure(core::map::ActivityKind::Trample, tx, ty, 2.0f, 0.12f);
			++trample_cnt;
		} else if (b.species == BeastSpecies::Herbivore && fertilize_cnt < 2u) {
			if (tiles[detail::tile_index(tx, ty, m_width)].qi >= 50.0f) {
				(void)m_map.apply_activity_pressure(core::map::ActivityKind::Fertilize, tx, ty, 2.5f, 0.06f);
				++fertilize_cnt;
			}
		}
		if (trample_cnt >= 3u && fertilize_cnt >= 2u) {
			break;
		}
	}
}

void WorldSim::step_economy_and_checks() noexcept {
	for (Tribe& tr : m_tribes) {
		if (!tr.alive) {
			continue;
		}
		if (tr.faith > 0.0f) {
			const float transfer = tr.faith * 0.10f;
			tr.faith -= transfer;
			m_heaven_essence = std::min(m_cfg.max_essence, m_heaven_essence + transfer);
		}
	}

	if ((m_tick_count % TICKS_PER_YEAR) == 0u) {
		compact_dead_entities();
	}

	if (m_humanity_ever_existed && !m_extinction_logged) {
		bool any_alive = false;
		for (const Human& hm : m_humans) {
			if (hm.alive) {
				any_alive = true;
				break;
			}
		}
		if (!any_alive) {
			m_extinction_logged = true;
			push_event(
				EventType::HumanityExtinct,
				0,
				0,
				0,
				0,
				static_cast<float>(m_width) * 0.5f,
				static_cast<float>(m_height) * 0.5f
			);
		}
	}
}

void WorldSim::compact_dead_entities() noexcept {
	std::erase_if(m_humans, [](const Human& hm) noexcept { return !hm.alive; });
	std::erase_if(m_beasts, [](const Beast& b) noexcept { return !b.alive; });
}

void WorldSim::release_human_reservation(Human& hm) noexcept {
	if (hm.intent.reserved_amount <= 0.0f || hm.intent.reserved_kind == 0u) {
		hm.intent.reserved_amount = 0.0f;
		hm.intent.reserved_kind = 0u;
		return;
	}
	if (hm.intent.target_tx >= 0 && hm.intent.target_ty >= 0
		&& hm.intent.target_tx < static_cast<int16_t>(m_width)
		&& hm.intent.target_ty < static_cast<int16_t>(m_height)) {
		const size_t idx = detail::tile_index(hm.intent.target_tx, hm.intent.target_ty, m_width);
		if (hm.intent.reserved_kind == 1u && idx < m_reserved_herb.size()) {
			m_reserved_herb[idx] = std::max(0.0f, m_reserved_herb[idx] - hm.intent.reserved_amount);
		} else if (hm.intent.reserved_kind == 2u && idx < m_reserved_meat.size()) {
			m_reserved_meat[idx] = std::max(0.0f, m_reserved_meat[idx] - hm.intent.reserved_amount);
		}
	}
	hm.intent.reserved_amount = 0.0f;
	hm.intent.reserved_kind = 0u;
}

void WorldSim::kill_human(Human& hm) noexcept {
	release_human_reservation(hm);
	hm.alive = false;
}

void WorldSim::push_event(
	EventType type,
	uint32_t subject_id,
	uint32_t secondary_id,
	uint32_t param_a,
	uint32_t param_b,
	float wx,
	float wy
) noexcept {
	if (m_event_logs.size() >= 2048u) {
		return;
	}
	const uint16_t tx = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(wx), 0, static_cast<int32_t>(m_width) - 1));
	const uint16_t ty = static_cast<uint16_t>(std::clamp(static_cast<int32_t>(wy), 0, static_cast<int32_t>(m_height) - 1));
	m_event_logs.push_back(EventLog{
		.tick = m_tick_count,
		.year = static_cast<uint32_t>(m_tick_count / TICKS_PER_YEAR) + 1u,
		.type = type,
		.subject_id = subject_id,
		.secondary_id = secondary_id,
		.param_a = param_a,
		.param_b = param_b,
		.tile_x = tx,
		.tile_y = ty,
	});
}

WorldStats WorldSim::stats() const noexcept {
	WorldStats s{
		.total_ticks = m_tick_count,
		.year = static_cast<uint32_t>(m_tick_count / TICKS_PER_YEAR) + 1u,
		.solar_term = static_cast<uint32_t>((m_tick_count % TICKS_PER_YEAR) / TICKS_PER_SOLAR_TERM),
		.total_tribes_founded = static_cast<uint32_t>(m_tribes.size()),
		.ancient_yao_slain_count = m_ancient_yao_slain_count,
		.heaven_essence = m_heaven_essence,
		.max_essence = m_cfg.max_essence,
		.power_cd_gather_qi = m_cd_gather_qi,
		.power_cd_thunder = m_cd_thunder,
		.power_cd_enlighten = m_cd_enlighten,
		.next_calamity_year = static_cast<uint32_t>(m_next_calamity_tick / TICKS_PER_YEAR) + 1u,
		.humanity_ever_existed = m_humanity_ever_existed,
		.extinction_triggered = m_extinction_logged,
	};

	for (const Human& hm : m_humans) {
		if (!hm.alive) {
			continue;
		}
		++s.alive_humans;
		if (hm.generation > s.max_generation) {
			s.max_generation = hm.generation;
		}
	}
	for (const Tribe& tr : m_tribes) {
		if (tr.alive) {
			++s.alive_tribes;
		}
	}
	for (const Beast& b : m_beasts) {
		if (!b.alive) {
			continue;
		}
		if (b.species == BeastSpecies::Herbivore) {
			++s.alive_herbivores;
		} else {
			++s.alive_predators;
			if (b.is_ancient_yao) {
				++s.alive_ancient_yao;
			}
		}
	}
	return s;
}

std::optional<Human> WorldSim::find_human(uint32_t id) const noexcept {
	auto it = std::lower_bound(m_humans.begin(), m_humans.end(), id, [](const Human& hm, uint32_t key) noexcept {
		return hm.id < key;
	});
	if (it != m_humans.end() && it->id == id) {
		return *it;
	}
	return std::nullopt;
}

std::optional<Beast> WorldSim::find_beast(uint32_t id) const noexcept {
	auto it = std::lower_bound(m_beasts.begin(), m_beasts.end(), id, [](const Beast& b, uint32_t key) noexcept {
		return b.id < key;
	});
	if (it != m_beasts.end() && it->id == id) {
		return *it;
	}
	return std::nullopt;
}

std::optional<Tribe> WorldSim::find_tribe(uint32_t id) const noexcept {
	if (id == 0u || id > m_tribes.size()) {
		return std::nullopt;
	}
	return m_tribes[id - 1u];
}

PickedTarget WorldSim::pick_nearest(float world_x, float world_y, float max_radius) const noexcept {
	PickedTarget best{};
	float best_d2 = max_radius * max_radius;

	// 优先拾取老妖/异兽与人族，其次图腾柱
	for (const Beast& b : m_beasts) {
		if (!b.alive) {
			continue;
		}
		const float d2 = detail::dist_sq(world_x, world_y, b.x, b.y);
		if (d2 <= best_d2) {
			best_d2 = d2;
			best.kind = EntityKind::Beast;
			best.id = b.id;
			best.distance = std::sqrt(d2);
		}
	}

	for (const Human& hm : m_humans) {
		if (!hm.alive) {
			continue;
		}
		const float d2 = detail::dist_sq(world_x, world_y, hm.x, hm.y);
		if (d2 <= best_d2) {
			best_d2 = d2;
			best.kind = EntityKind::Human;
			best.id = hm.id;
			best.distance = std::sqrt(d2);
		}
	}

	if (best.kind == EntityKind::None) {
		for (const Tribe& tr : m_tribes) {
			if (!tr.alive) {
				continue;
			}
			const float d2 = detail::dist_sq(world_x, world_y, tr.camp_x, tr.camp_y);
			if (d2 <= best_d2) {
				best_d2 = d2;
				best.kind = EntityKind::TribeTotem;
				best.id = tr.id;
				best.distance = std::sqrt(d2);
			}
		}
	}

	return best;
}

std::vector<EventLog> WorldSim::pop_event_logs() noexcept {
	std::vector<EventLog> out;
	out.swap(m_event_logs);
	return out;
}

std::string_view WorldSim::tribe_surname(uint16_t surname_id) noexcept {
	return detail::TRIBE_SURNAMES[surname_id % detail::TRIBE_SURNAMES.size()];
}

std::string_view WorldSim::human_given_name(Sex sex, uint16_t name_id) noexcept {
	if (sex == Sex::Male) {
		return detail::MALE_GIVEN_NAMES[name_id % detail::MALE_GIVEN_NAMES.size()];
	}
	return detail::FEMALE_GIVEN_NAMES[name_id % detail::FEMALE_GIVEN_NAMES.size()];
}

std::string_view WorldSim::yao_prefix(uint16_t prefix_id) noexcept {
	return detail::YAO_PREFIXES[prefix_id % detail::YAO_PREFIXES.size()];
}

std::string_view WorldSim::beast_species_name(BeastSpecies species, uint8_t name_id) noexcept {
	if (species == BeastSpecies::Herbivore) {
		return detail::HERBIVORE_NAMES[name_id % detail::HERBIVORE_NAMES.size()];
	}
	return detail::PREDATOR_NAMES[name_id % detail::PREDATOR_NAMES.size()];
}

std::string_view WorldSim::solar_term_name(uint32_t term_index) noexcept {
	return detail::SOLAR_TERM_NAMES[term_index % detail::SOLAR_TERM_NAMES.size()];
}

} // namespace core
