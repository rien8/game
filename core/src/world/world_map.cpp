#include "world/world_map.h"
#include "map_internal.h"
#include "map_noise.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace core::world {

const MapTile& WorldMap::tile_at(int32_t tx, int32_t ty) const noexcept {
	static constexpr MapTile FALLBACK_TILE{};
	if (m_tiles.empty() || m_width == 0 || m_height == 0) {
		return FALLBACK_TILE;
	}
	const uint32_t cx = static_cast<uint32_t>(std::clamp(tx, 0, static_cast<int32_t>(m_width) - 1));
	const uint32_t cy = static_cast<uint32_t>(std::clamp(ty, 0, static_cast<int32_t>(m_height) - 1));
	return m_tiles[detail::tile_idx(cx, cy, m_width)];
}

std::span<const uint8_t> WorldMap::main_land_mask() const noexcept {
	if (m_land_mask_dirty && !m_tiles.empty() && m_width > 0 && m_height > 0) {
		uint32_t ignored_min = 0;
		(void)detail::compute_main_land_mask(m_tiles, m_width, m_height, m_land_mask, &ignored_min);
		m_land_mask_dirty = false;
	}
	return m_land_mask;
}

void WorldMap::rebuild_near_vein_mask() noexcept {
	m_near_vein_mask.assign(m_tiles.size(), 0u);
	if (m_width == 0 || m_height == 0) {
		return;
	}
	for (uint32_t y = 0; y < m_height; ++y) {
		for (uint32_t x = 0; x < m_width; ++x) {
			if ((m_tiles[detail::tile_idx(x, y, m_width)].surface_flags & SurfaceFlag::SPIRIT_VEIN) == 0u) {
				continue;
			}
			for (int32_t dy = -3; dy <= 3; ++dy) {
				for (int32_t dx = -3; dx <= 3; ++dx) {
					if (dx * dx + dy * dy > 9) {
						continue;
					}
					const int32_t nx = static_cast<int32_t>(x) + dx;
					const int32_t ny = static_cast<int32_t>(y) + dy;
					if (detail::in_bounds(nx, ny, m_width, m_height)) {
						m_near_vein_mask[detail::tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), m_width)] = 1u;
					}
				}
			}
		}
	}
}

void WorldMap::mark_tile_dirty(uint32_t tx, uint32_t ty, bool prop_changed) noexcept {
	++m_revisions.terrain_revision;
	const uint32_t chunks_x = std::max(1u, (m_width + CHUNK_SIZE - 1u) / CHUNK_SIZE);
	const uint32_t cx = tx / CHUNK_SIZE;
	const uint32_t cy = ty / CHUNK_SIZE;
	const uint32_t bit = cy * chunks_x + cx;
	if (bit < 64u) {
		m_revisions.dirty_chunk_mask |= (1ull << bit);
	} else {
		m_revisions.dirty_chunks_truncated = true;
	}
	if (prop_changed) {
		m_props_dirty = true;
		++m_revisions.prop_revision;
	}
}

void WorldMap::mark_all_dirty() noexcept {
	++m_revisions.terrain_revision;
	m_revisions.dirty_chunk_mask = ~0ull;
	m_revisions.dirty_chunks_truncated = false;
	m_props_dirty = true;
	++m_revisions.prop_revision;
}

void WorldMap::refresh_after_external_edit() noexcept {
	rebuild_near_vein_mask();
	m_land_mask_dirty = true;
	mark_all_dirty();
}

void WorldMap::push_change(
	uint32_t tx,
	uint32_t ty,
	Biome old_b,
	Biome new_b,
	SettlementState old_s,
	SettlementState new_s,
	MapChangeReason reason
) noexcept {
	if (m_change_logs.size() >= 512u) {
		return;
	}
	m_change_logs.push_back(MapChangeRecord{
		.tick = m_tick_count,
		.year = year(),
		.x = static_cast<uint16_t>(tx),
		.y = static_cast<uint16_t>(ty),
		.old_biome = old_b,
		.new_biome = new_b,
		.old_settlement = old_s,
		.new_settlement = new_s,
		.reason = reason,
	});
}

uint64_t WorldMap::consume_dirty_chunks() noexcept {
	const uint64_t mask = m_revisions.dirty_chunk_mask;
	m_revisions.dirty_chunk_mask = 0;
	m_revisions.dirty_chunks_truncated = false;
	return mask;
}

std::vector<MapChangeRecord> WorldMap::pop_change_logs() noexcept {
	std::vector<MapChangeRecord> out;
	out.swap(m_change_logs);
	return out;
}

void WorldMap::rebuild_props() const noexcept {
	m_props.clear();
	m_props_dirty = false;
	if (m_width == 0 || m_height == 0) {
		return;
	}

	// 1. 聚落 / 废墟与灵脉奇观（逐格精确锚点）
	for (uint32_t y = 0; y < m_height; ++y) {
		for (uint32_t x = 0; x < m_width; ++x) {
			const MapTile& t = m_tiles[detail::tile_idx(x, y, m_width)];
			if (t.settlement != SettlementState::None) {
				PropKind skind = PropKind::SettlementSmall;
				float scale = 2.6f;
				switch (t.settlement) {
					case SettlementState::SmallActive:
						skind = PropKind::SettlementSmall;
						scale = 2.5f;
						break;
					case SettlementState::LargeActive:
						skind = PropKind::SettlementLarge;
						scale = 3.2f;
						break;
					case SettlementState::SmallRuined:
						skind = PropKind::SettlementRuinedS;
						scale = 2.5f;
						break;
					case SettlementState::LargeRuined:
						skind = PropKind::SettlementRuinedL;
						scale = 3.2f;
						break;
					default:
						break;
				}
				m_props.push_back(MapPropInstance{
					.kind = skind,
					.world_x = static_cast<float>(x) + 0.5f,
					.world_y = static_cast<float>(y) + 0.75f,
					.scale = scale,
					.flip_x = ((x + y) & 1u) != 0u,
					.anchor_tx = static_cast<uint16_t>(x),
					.anchor_ty = static_cast<uint16_t>(y),
				});
			}

			if ((t.surface_flags & SurfaceFlag::SPIRIT_VEIN) != 0u) {
				m_props.push_back(MapPropInstance{
					.kind = PropKind::SpiritCrystal,
					.world_x = static_cast<float>(x) + 0.5f,
					.world_y = static_cast<float>(y) + 0.7f,
					.scale = 2.5f,
					.flip_x = (x & 1u) != 0u,
					.anchor_tx = static_cast<uint16_t>(x),
					.anchor_ty = static_cast<uint16_t>(y),
				});
			}
		}
	}

	// 2. 抖动网格采样山脉与森林立面簇（消除机械方格感，并避开活跃/破败聚落中心）
	for (uint32_t gy = 0; gy < m_height; gy += 2u) {
		for (uint32_t gx = 0; gx < m_width; gx += 2u) {
			const uint64_t h = detail::hash_2d(static_cast<int32_t>(gx), static_cast<int32_t>(gy), m_seed + 6131ull);
			const uint32_t ox = static_cast<uint32_t>(h & 1ull);
			const uint32_t oy = static_cast<uint32_t>((h >> 1) & 1ull);
			const uint32_t tx = std::min(m_width - 1u, gx + ox);
			const uint32_t ty = std::min(m_height - 1u, gy + oy);
			const MapTile& t = m_tiles[detail::tile_idx(tx, ty, m_width)];

			if (t.settlement != SettlementState::None || (t.surface_flags & SurfaceFlag::SPIRIT_VEIN) != 0u) {
				continue;
			}
			if (t.biome != Biome::Mountain && t.biome != Biome::Forest) {
				continue;
			}

			const float jx = (static_cast<float>((h >> 4) & 0xFFull) / 255.0f - 0.5f) * 0.55f;
			const float jy = (static_cast<float>((h >> 12) & 0xFFull) / 255.0f - 0.5f) * 0.55f;
			const float size_jit = 0.88f + (static_cast<float>((h >> 20) & 0xFFull) / 255.0f) * 0.30f;
			const bool flip = ((h >> 28) & 1ull) != 0ull;

			// 统计 5x5 邻域同生态密度，使山脉腹地与密林中心形成宏大连绵的叠嶂效果
			uint32_t same_neighbors = 0u;
			for (int32_t dy = -2; dy <= 2; ++dy) {
				for (int32_t dx = -2; dx <= 2; ++dx) {
					if (dx == 0 && dy == 0) {
						continue;
					}
					const int32_t nx = static_cast<int32_t>(tx) + dx;
					const int32_t ny = static_cast<int32_t>(ty) + dy;
					if (detail::in_bounds(nx, ny, m_width, m_height)) {
						if (m_tiles[detail::tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), m_width)].biome == t.biome) {
							++same_neighbors;
						}
					}
				}
			}
			const float core_ratio = static_cast<float>(same_neighbors) / 24.0f;

			PropKind pk = PropKind::ForestEvergreen;
			float base_scale = 2.4f;
			if (t.biome == Biome::Mountain) {
				pk = (t.elevation > 0.72f || ((h >> 29) & 1ull) == 0ull)
					? PropKind::MountainInk
					: PropKind::MountainCluster;
				const float elev_boost = std::clamp((t.elevation - 0.45f) * 2.2f, 0.0f, 1.1f);
				base_scale = 3.3f + core_ratio * 2.4f + elev_boost;
			} else {
				pk = (t.moisture > 0.62f || ((h >> 30) & 1ull) == 0ull)
					? PropKind::ForestEvergreen
					: PropKind::ForestAutumnPine;
				base_scale = 2.2f + core_ratio * 1.4f;
			}

			m_props.push_back(MapPropInstance{
				.kind = pk,
				.world_x = static_cast<float>(tx) + 0.5f + jx,
				.world_y = static_cast<float>(ty) + 0.65f + jy,
				.scale = base_scale * size_jit,
				.flip_x = flip,
				.anchor_tx = static_cast<uint16_t>(tx),
				.anchor_ty = static_cast<uint16_t>(ty),
			});
		}
	}

	// 按 world_y 升序排列，保证南侧地物自然遮挡北侧地物脚部
	std::sort(m_props.begin(), m_props.end(), [](const MapPropInstance& a, const MapPropInstance& b) noexcept {
		if (a.world_y != b.world_y) {
			return a.world_y < b.world_y;
		}
		return a.world_x < b.world_x;
	});
}

MapSummaryStats WorldMap::summary_stats() const noexcept {
	MapSummaryStats st{
		.width = m_width,
		.height = m_height,
	};
	for (const MapTile& t : m_tiles) {
		switch (t.biome) {
			case Biome::Water: ++st.water_tiles; break;
			case Biome::Wasteland: ++st.wasteland_tiles; break;
			case Biome::Plains: ++st.plains_tiles; break;
			case Biome::LushGrassland: ++st.lush_tiles; break;
			case Biome::Forest: ++st.forest_tiles; break;
			case Biome::Mountain: ++st.mountain_tiles; break;
		}
		if (detail::is_settlement_active(t.settlement)) {
			++st.active_settlements;
		} else if (detail::is_settlement_ruined(t.settlement)) {
			++st.ruined_settlements;
		}
		if ((t.surface_flags & SurfaceFlag::SPIRIT_VEIN) != 0u) {
			++st.spirit_veins;
		}
		if ((t.surface_flags & SurfaceFlag::BLIGHT_RIFT) != 0u) {
			++st.blight_rifts;
		}
		st.total_herb_food += static_cast<double>(t.herb_food);
		st.total_meat_food += static_cast<double>(t.meat_food);
	}

	if (!m_tiles.empty()) {
		std::vector<uint8_t> tmp_mask;
		uint32_t min_patch = 0;
		st.main_land_ratio = detail::compute_main_land_mask(m_tiles, m_width, m_height, tmp_mask, &min_patch);
		st.min_land_patch_tiles = min_patch;
	}
	return st;
}

std::string_view WorldMap::biome_name(Biome b) noexcept {
	switch (b) {
		case Biome::Water: return "水域";
		case Biome::Wasteland: return "荒地";
		case Biome::Plains: return "草原";
		case Biome::LushGrassland: return "富饶草地";
		case Biome::Forest: return "森林";
		case Biome::Mountain: return "山脉";
	}
	return "未知";
}

std::string_view WorldMap::settlement_name(SettlementState s) noexcept {
	switch (s) {
		case SettlementState::None: return "无";
		case SettlementState::SmallActive: return "初建聚落";
		case SettlementState::LargeActive: return "大聚落";
		case SettlementState::SmallRuined: return "破败聚落(小)";
		case SettlementState::LargeRuined: return "破败聚落(大)";
	}
	return "无";
}

std::string_view WorldMap::change_reason_name(MapChangeReason r) noexcept {
	switch (r) {
		case MapChangeReason::NaturalSuccession: return "自然演替";
		case MapChangeReason::ActivityPressure: return "人兽活动";
		case MapChangeReason::SettlementFounded: return "聚落兴起";
		case MapChangeReason::SettlementUpgraded: return "聚落扩建";
		case MapChangeReason::SettlementDowngraded: return "聚落缩减";
		case MapChangeReason::SettlementRuined: return "部落灭绝破败";
		case MapChangeReason::SettlementAssimilated: return "废墟风化归还自然";
		case MapChangeReason::DivineIntervention: return "天道干预";
		case MapChangeReason::SpiritVeinPulse: return "灵脉滋养";
		case MapChangeReason::BlightErosion: return "煞气侵蚀";
		case MapChangeReason::Calamity: return "天地灾异";
	}
	return "地形变化";
}

} // namespace core::world
