#include "world/world_map.h"
#include "map_internal.h"
#include "map_noise.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace core::world {

namespace {

[[nodiscard]] Biome pick_boundary_natural_target(
	std::span<const MapTile> tiles,
	uint32_t w,
	uint32_t h,
	uint32_t x,
	uint32_t y,
	const MapTile& self
) noexcept {
	static constexpr int32_t DX[4] = {1, -1, 0, 0};
	static constexpr int32_t DY[4] = {0, 0, 1, -1};

	bool borders_forest = false;
	bool borders_lush = false;
	bool borders_plains = false;
	bool borders_wasteland = false;

	for (int d = 0; d < 4; ++d) {
		const int32_t nx = static_cast<int32_t>(x) + DX[d];
		const int32_t ny = static_cast<int32_t>(y) + DY[d];
		if (!detail::in_bounds(nx, ny, w, h)) {
			continue;
		}
		const Biome nb = tiles[detail::tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), w)].biome;
		if (nb == Biome::Forest) {
			borders_forest = true;
		} else if (nb == Biome::LushGrassland) {
			borders_lush = true;
		} else if (nb == Biome::Plains) {
			borders_plains = true;
		} else if (nb == Biome::Wasteland) {
			borders_wasteland = true;
		}
	}

	// 高煞气优先促使植被退化为荒地
	if (self.blight >= 52.0f && self.biome != Biome::Water && self.biome != Biome::Mountain) {
		return Biome::Wasteland;
	}

	switch (self.biome) {
		case Biome::Wasteland:
			if ((borders_plains || borders_lush || borders_forest) && (self.moisture > 0.42f || self.qi > 42.0f)) {
				return Biome::Plains;
			}
			break;
		case Biome::Plains:
			if (borders_wasteland && self.moisture < 0.34f) {
				return Biome::Wasteland;
			}
			if ((borders_lush || borders_forest) && self.moisture > 0.56f && self.qi > 34.0f) {
				return Biome::LushGrassland;
			}
			break;
		case Biome::LushGrassland:
			if (borders_forest && self.moisture > 0.64f && self.qi > 40.0f) {
				return Biome::Forest;
			}
			if (borders_wasteland && self.moisture < 0.38f) {
				return Biome::Plains;
			}
			break;
		case Biome::Forest:
			if ((borders_wasteland || borders_plains) && self.moisture < 0.36f) {
				return Biome::Plains;
			}
			break;
		default:
			break;
	}
	return self.biome;
}

} // namespace

bool WorldMap::try_apply_biome_change(
	uint32_t tx,
	uint32_t ty,
	Biome new_biome,
	MapChangeReason reason
) noexcept {
	const size_t idx = detail::tile_idx(tx, ty, m_width);
	MapTile& t = m_tiles[idx];
	if (t.biome == new_biome) {
		return false;
	}
	const Biome old_b = t.biome;
	t.biome = new_biome;
	t.target_biome = new_biome;
	t.succession_progress = 0.0f;
	if ((old_b == Biome::Water) != (new_biome == Biome::Water)) {
		// 水陆分布变了，主陆掩码留到下次查询时按需重建
		m_land_mask_dirty = true;
	}

	const BiomeSpec& spec = biome_spec(new_biome);
	t.herb_food = std::clamp(t.herb_food, 0.0f, spec.max_herb);
	t.meat_food = std::clamp(t.meat_food, 0.0f, spec.max_meat);
	if (new_biome == Biome::Water || new_biome == Biome::Wasteland) {
		t.herb_food = 0.0f;
		t.meat_food = 0.0f;
	}

	const bool prop_affected = (old_b == Biome::Forest || old_b == Biome::Mountain
		|| new_biome == Biome::Forest || new_biome == Biome::Mountain);
	mark_tile_dirty(tx, ty, prop_affected);
	push_change(tx, ty, old_b, new_biome, t.settlement, t.settlement, reason);
	return true;
}

void WorldMap::step(uint32_t steps) noexcept {
	if (m_width == 0 || m_height == 0 || steps == 0) {
		return;
	}
	for (uint32_t s = 0; s < steps; ++s) {
		++m_tick_count;
		if ((m_tick_count % 10u) == 0u) {
			step_environment_and_succession();
		}
	}
}

void WorldMap::step_environment_and_succession() noexcept {
	const uint32_t w = m_width;
	const uint32_t h = m_height;
	const bool do_succession = (m_tick_count % 60u) == 0u;
	if (m_near_vein_mask.size() != m_tiles.size()) {
		rebuild_near_vein_mask();
	}

	for (size_t i = 0; i < m_tiles.size(); ++i) {
		m_blight_scratch[i] = m_tiles[i].blight;
	}

	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			const size_t idx = detail::tile_idx(x, y, w);
			MapTile& t = m_tiles[idx];

			if (t.rift_suppress_ticks > 0) {
				t.rift_suppress_ticks = static_cast<uint16_t>(std::max<int32_t>(0, static_cast<int32_t>(t.rift_suppress_ticks) - 10));
				if (t.rift_suppress_ticks == 0) {
					t.surface_flags &= static_cast<uint8_t>(~SurfaceFlag::RIFT_SUPPRESSED);
				}
			}

			if (t.biome == Biome::Water) {
				t.blight = std::max(0.0f, t.blight - m_cfg.blight_natural_decay * 15.0f);
				t.herb_food = 0.0f;
				t.meat_food = 0.0f;
				// 水淹后的破败聚落同样要风化归还自然，否则会永久卡在水面
				if (do_succession && detail::is_settlement_ruined(t.settlement)) {
					const float env_factor = (t.moisture > 0.58f) ? 1.35f : (t.moisture < 0.32f ? 0.78f : 1.0f);
					const float size_factor = (t.settlement == SettlementState::LargeRuined) ? 0.78f : 1.0f;
					t.settlement_decay += m_cfg.settlement_decay_rate_per_10t * 6.0f * env_factor * size_factor;
					if (t.settlement_decay >= 1.0f) {
						const SettlementState old_s = t.settlement;
						t.settlement = SettlementState::None;
						t.settlement_decay = 0.0f;
						t.owner_settlement_id = 0;
						mark_tile_dirty(x, y, true);
						push_change(x, y, t.biome, t.biome, old_s, SettlementState::None, MapChangeReason::SettlementAssimilated);
					}
				}
				continue;
			}

			const BiomeSpec& spec = biome_spec(t.biome);
			const bool near_vein = (m_near_vein_mask[idx] != 0u);

			// 1. 灵气回归与灵脉增幅
			const float target_qi = near_vein ? std::max(spec.base_qi, 84.0f) : spec.base_qi;
			const float qi_delta = 10.0f * (0.015f * (target_qi - t.qi) - 0.003f * std::max(0.0f, t.blight - 38.0f));
			t.qi = std::clamp(t.qi + qi_delta, 0.0f, 100.0f);

			// 2. 煞气渗出、扩散与焦土视觉标记
			float cur_b = m_blight_scratch[idx];
			if ((t.surface_flags & SurfaceFlag::BLIGHT_RIFT) != 0u && t.rift_suppress_ticks == 0) {
				cur_b = std::min(100.0f, cur_b + m_cfg.rift_blight_output * 10.0f);
			}
			float max_nbr = 0.0f;
			if (x > 0) {
				max_nbr = std::max(max_nbr, m_blight_scratch[idx - 1]);
			}
			if (x + 1 < w) {
				max_nbr = std::max(max_nbr, m_blight_scratch[idx + 1]);
			}
			if (y > 0) {
				max_nbr = std::max(max_nbr, m_blight_scratch[idx - w]);
			}
			if (y + 1 < h) {
				max_nbr = std::max(max_nbr, m_blight_scratch[idx + w]);
			}
			const float diff = std::max(0.0f, max_nbr - cur_b - 6.0f);
			const float damp = near_vein ? 0.25f : 1.0f;
			const float cleanse = near_vein ? 0.90f : 0.0f;
			t.blight = std::clamp(
				cur_b + (m_cfg.blight_diffusion_rate * 10.0f) * damp * diff
				- (m_cfg.blight_natural_decay * 10.0f) - cleanse,
				0.0f,
				100.0f
			);

			const bool was_scorched = (t.surface_flags & SurfaceFlag::BLIGHT_SCORCHED) != 0u;
			const bool now_scorched = (t.blight >= 52.0f);
			if (was_scorched != now_scorched) {
				if (now_scorched) {
					t.surface_flags |= SurfaceFlag::BLIGHT_SCORCHED;
				} else {
					t.surface_flags &= static_cast<uint8_t>(~SurfaceFlag::BLIGHT_SCORCHED);
				}
				mark_tile_dirty(x, y, false);
			}

			// 3. 草类与肉类双食物再生与枯萎（荒地严格保持 0）
			if (t.biome == Biome::Wasteland) {
				t.herb_food = 0.0f;
				t.meat_food = 0.0f;
			} else {
				float cap_mult = near_vein ? 1.35f : 1.0f;
				float regen_mult = near_vein ? 1.80f : 1.0f;
				if (detail::is_settlement_active(t.settlement)) {
					cap_mult *= 0.25f;
				} else if (detail::is_settlement_ruined(t.settlement)) {
					cap_mult *= 0.50f;
				}

				const float max_h = spec.max_herb * cap_mult;
				const float max_m = spec.max_meat * cap_mult;
				const float blight_suppress = std::clamp(1.0f - std::max(0.0f, t.blight - 15.0f) / 45.0f, 0.0f, 1.0f);
				const float blight_wither = 0.015f * std::max(0.0f, t.blight - 50.0f);
				const float qi_boost = 0.65f + 0.01f * t.qi;

				const float dh = 10.0f * (m_cfg.base_food_regen_per_tick * spec.herb_regen * regen_mult * qi_boost * blight_suppress * (1.0f - t.herb_food / std::max(1.0f, max_h)) - blight_wither);
				const float dm = 10.0f * (m_cfg.base_food_regen_per_tick * spec.meat_regen * regen_mult * qi_boost * blight_suppress * (1.0f - t.meat_food / std::max(1.0f, max_m)) - blight_wither);
				t.herb_food = std::clamp(t.herb_food + dh, 0.0f, max_h);
				t.meat_food = std::clamp(t.meat_food + dm, 0.0f, max_m);
			}

			if (!do_succession) {
				continue;
			}

			// 4. 破败聚落随时间风化，最终被周边主导自然地形同化替代（每 60 Tick 推进 6 倍步长）
			if (detail::is_settlement_ruined(t.settlement)) {
				const float env_factor = (t.moisture > 0.58f) ? 1.35f : (t.moisture < 0.32f ? 0.78f : 1.0f);
				const float size_factor = (t.settlement == SettlementState::LargeRuined) ? 0.78f : 1.0f;
				t.settlement_decay += m_cfg.settlement_decay_rate_per_10t * 6.0f * env_factor * size_factor;
				if (t.settlement_decay >= 1.0f) {
					const SettlementState old_s = t.settlement;
					const Biome old_b = t.biome;
					const Biome assimilated = detail::dominant_neighbor_natural_biome(m_tiles, w, h, x, y);
					t.settlement = SettlementState::None;
					t.settlement_decay = 0.0f;
					t.owner_settlement_id = 0;
					t.biome = assimilated;
					t.target_biome = assimilated;
					t.succession_progress = 0.0f;
					mark_tile_dirty(x, y, true);
					push_change(x, y, old_b, assimilated, old_s, SettlementState::None, MapChangeReason::SettlementAssimilated);
				}
				continue;
			}

			// 5. 缓慢自然边缘演替（仅在异生态交界处或高煞气区推进，避免中心碎斑）
			if (detail::is_settlement_active(t.settlement)) {
				continue;
			}
			const Biome cand = pick_boundary_natural_target(m_tiles, w, h, x, y, t);
			if (cand != t.biome) {
				t.target_biome = cand;
				const float blight_accel = (cand == Biome::Wasteland && t.blight >= 52.0f) ? 6.5f : 1.0f;
				const float qi_accel = (near_vein && cand != Biome::Wasteland) ? 4.0f : 1.0f;
				t.succession_progress += m_cfg.natural_succession_rate_per_10t * 6.0f * blight_accel * qi_accel;
				if (t.succession_progress >= 1.0f) {
					const MapChangeReason r = (t.blight >= 52.0f && cand == Biome::Wasteland)
						? MapChangeReason::BlightErosion
						: (near_vein ? MapChangeReason::SpiritVeinPulse : MapChangeReason::NaturalSuccession);
					try_apply_biome_change(x, y, cand, r);
				}
			} else {
				t.succession_progress = std::max(0.0f, t.succession_progress - m_cfg.natural_succession_rate_per_10t * 3.0f);
			}
		}
	}
}

std::expected<uint32_t, MapError> WorldMap::place_settlement(int32_t tx, int32_t ty, bool large) noexcept {
	if (!detail::in_bounds(tx, ty, m_width, m_height)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	const uint32_t ux = static_cast<uint32_t>(tx);
	const uint32_t uy = static_cast<uint32_t>(ty);
	MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
	if (t.biome == Biome::Water) {
		return std::unexpected(MapError::UnpassableTerrain);
	}
	const SettlementState old_s = t.settlement;
	const SettlementState next_s = large ? SettlementState::LargeActive : SettlementState::SmallActive;
	const uint32_t sid = (t.owner_settlement_id != 0) ? t.owner_settlement_id : m_next_settlement_id++;
	t.settlement = next_s;
	t.settlement_decay = 0.0f;
	t.owner_settlement_id = sid;
	mark_tile_dirty(ux, uy, true);
	push_change(ux, uy, t.biome, t.biome, old_s, next_s, MapChangeReason::SettlementFounded);
	return sid;
}

std::expected<void, MapError> WorldMap::upgrade_settlement(int32_t tx, int32_t ty) noexcept {
	if (!detail::in_bounds(tx, ty, m_width, m_height)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	const uint32_t ux = static_cast<uint32_t>(tx);
	const uint32_t uy = static_cast<uint32_t>(ty);
	MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
	if (t.settlement != SettlementState::SmallActive) {
		return std::unexpected(MapError::InvalidSettlementTransition);
	}
	t.settlement = SettlementState::LargeActive;
	t.settlement_decay = 0.0f;
	mark_tile_dirty(ux, uy, true);
	push_change(ux, uy, t.biome, t.biome, SettlementState::SmallActive, SettlementState::LargeActive, MapChangeReason::SettlementUpgraded);
	return {};
}

std::expected<void, MapError> WorldMap::downgrade_settlement(int32_t tx, int32_t ty) noexcept {
	if (!detail::in_bounds(tx, ty, m_width, m_height)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	const uint32_t ux = static_cast<uint32_t>(tx);
	const uint32_t uy = static_cast<uint32_t>(ty);
	MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
	if (t.settlement != SettlementState::LargeActive) {
		return std::unexpected(MapError::InvalidSettlementTransition);
	}
	t.settlement = SettlementState::SmallActive;
	t.settlement_decay = 0.0f;
	mark_tile_dirty(ux, uy, true);
	push_change(ux, uy, t.biome, t.biome, SettlementState::LargeActive, SettlementState::SmallActive, MapChangeReason::SettlementDowngraded);
	return {};
}

float WorldMap::consume_herb_food(int32_t tx, int32_t ty, float requested) noexcept {
	if (requested <= 0.0f || !detail::in_bounds(tx, ty, m_width, m_height)) {
		return 0.0f;
	}
	MapTile& t = m_tiles[detail::tile_idx(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty), m_width)];
	const float taken = std::min(requested, std::max(0.0f, t.herb_food));
	t.herb_food = std::max(0.0f, t.herb_food - taken);
	return taken;
}

float WorldMap::consume_meat_food(int32_t tx, int32_t ty, float requested) noexcept {
	if (requested <= 0.0f || !detail::in_bounds(tx, ty, m_width, m_height)) {
		return 0.0f;
	}
	MapTile& t = m_tiles[detail::tile_idx(static_cast<uint32_t>(tx), static_cast<uint32_t>(ty), m_width)];
	const float taken = std::min(requested, std::max(0.0f, t.meat_food));
	t.meat_food = std::max(0.0f, t.meat_food - taken);
	return taken;
}

std::expected<void, MapError> WorldMap::mark_settlement_extinct(int32_t tx, int32_t ty) noexcept {
	if (!detail::in_bounds(tx, ty, m_width, m_height)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	const uint32_t ux = static_cast<uint32_t>(tx);
	const uint32_t uy = static_cast<uint32_t>(ty);
	MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
	if (!detail::is_settlement_active(t.settlement)) {
		return std::unexpected(MapError::InvalidSettlementTransition);
	}
	const SettlementState old_s = t.settlement;
	const SettlementState ruined_s = (old_s == SettlementState::LargeActive)
		? SettlementState::LargeRuined
		: SettlementState::SmallRuined;
	t.settlement = ruined_s;
	t.settlement_decay = 0.0f;
	mark_tile_dirty(ux, uy, true);
	push_change(ux, uy, t.biome, t.biome, old_s, ruined_s, MapChangeReason::SettlementRuined);
	return {};
}

std::expected<void, MapError> WorldMap::apply_activity_pressure(
	ActivityKind kind,
	int32_t tx,
	int32_t ty,
	float radius,
	float intensity
) noexcept {
	if (!detail::in_bounds(tx, ty, m_width, m_height)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	if (!std::isfinite(radius) || !std::isfinite(intensity)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	// 统一夹紧半径，避免误传超大值把主线程拖进 O(r^2) 死循环
	const float safe_radius = std::clamp(radius, 0.5f, 24.0f);
	const int32_t r = std::max(1, static_cast<int32_t>(std::ceil(safe_radius)));
	const float r_sq = safe_radius * safe_radius;
	const float clamped_int = std::clamp(intensity, 0.05f, 2.0f);

	for (int32_t dy = -r; dy <= r; ++dy) {
		for (int32_t dx = -r; dx <= r; ++dx) {
			const float d2 = static_cast<float>(dx * dx + dy * dy);
			if (d2 > r_sq) {
				continue;
			}
			const int32_t nx = tx + dx;
			const int32_t ny = ty + dy;
			if (!detail::in_bounds(nx, ny, m_width, m_height)) {
				continue;
			}
			const uint32_t ux = static_cast<uint32_t>(nx);
			const uint32_t uy = static_cast<uint32_t>(ny);
			MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
			if (t.biome == Biome::Water || t.biome == Biome::Mountain) {
				continue;
			}
			const float falloff = 1.0f - std::sqrt(d2) / std::max(0.5f, safe_radius);
			const float step_push = 0.22f * clamped_int * falloff;

			if (kind == ActivityKind::Overgraze) {
				t.herb_food = std::max(0.0f, t.herb_food - 18.0f * clamped_int * falloff);
				t.moisture = std::max(0.0f, t.moisture - 0.04f * clamped_int * falloff);
				if (t.biome == Biome::LushGrassland || t.biome == Biome::Plains) {
					const Biome next_b = (t.biome == Biome::LushGrassland) ? Biome::Plains : Biome::Wasteland;
					t.succession_progress += step_push;
					if (t.succession_progress >= 1.0f) {
						try_apply_biome_change(ux, uy, next_b, MapChangeReason::ActivityPressure);
					}
				}
			} else if (kind == ActivityKind::Deforest) {
				if (t.biome == Biome::Forest) {
					t.meat_food = std::max(0.0f, t.meat_food - 22.0f * clamped_int * falloff);
					t.succession_progress += step_push * 1.35f;
					if (t.succession_progress >= 1.0f) {
						try_apply_biome_change(ux, uy, Biome::Plains, MapChangeReason::ActivityPressure);
					}
				}
			} else if (kind == ActivityKind::Trample) {
				t.herb_food = std::max(0.0f, t.herb_food - 12.0f * clamped_int * falloff);
				t.moisture = std::max(0.0f, t.moisture - 0.06f * clamped_int * falloff);
				if (t.biome != Biome::Wasteland) {
					const Biome next_b = (t.biome == Biome::Forest || t.biome == Biome::LushGrassland) ? Biome::Plains : Biome::Wasteland;
					t.succession_progress += step_push * 1.25f;
					if (t.succession_progress >= 1.0f) {
						try_apply_biome_change(ux, uy, next_b, MapChangeReason::ActivityPressure);
					}
				}
			} else if (kind == ActivityKind::Fertilize) {
				t.moisture = std::min(1.0f, t.moisture + 0.08f * clamped_int * falloff);
				t.qi = std::min(100.0f, t.qi + 6.0f * clamped_int * falloff);
				if (t.biome == Biome::Wasteland || t.biome == Biome::Plains || t.biome == Biome::LushGrassland) {
					const Biome next_b = (t.biome == Biome::Wasteland) ? Biome::Plains
						: ((t.biome == Biome::Plains) ? Biome::LushGrassland : Biome::Forest);
					t.succession_progress += step_push;
					if (t.succession_progress >= 1.0f) {
						try_apply_biome_change(ux, uy, next_b, MapChangeReason::ActivityPressure);
					}
				}
			}
		}
	}

	return {};
}

std::expected<void, MapError> WorldMap::apply_divine_intervention(
	DivineMapPower power,
	int32_t tx,
	int32_t ty
) noexcept {
	if (!detail::in_bounds(tx, ty, m_width, m_height)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	const uint32_t cx = static_cast<uint32_t>(tx);
	const uint32_t cy = static_cast<uint32_t>(ty);

	if (power == DivineMapPower::GatherQi) {
		constexpr int32_t R = 6;
		for (int32_t dy = -R; dy <= R; ++dy) {
			for (int32_t dx = -R; dx <= R; ++dx) {
				const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
				if (d > static_cast<float>(R)) {
					continue;
				}
				const int32_t nx = tx + dx;
				const int32_t ny = ty + dy;
				if (!detail::in_bounds(nx, ny, m_width, m_height)) {
					continue;
				}
				const uint32_t ux = static_cast<uint32_t>(nx);
				const uint32_t uy = static_cast<uint32_t>(ny);
				MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
				if (t.biome == Biome::Water) {
					continue;
				}
				const float falloff = 1.0f - d / static_cast<float>(R);
				t.qi = std::min(100.0f, t.qi + 60.0f * falloff);
				t.moisture = std::min(1.0f, t.moisture + 0.35f * falloff);
				t.blight = std::max(0.0f, t.blight - 30.0f * falloff);

				if (d <= 3.5f) {
					if (t.biome == Biome::Wasteland) {
						try_apply_biome_change(ux, uy, Biome::Plains, MapChangeReason::DivineIntervention);
					} else if (t.biome == Biome::Plains) {
						try_apply_biome_change(ux, uy, Biome::LushGrassland, MapChangeReason::DivineIntervention);
					} else if (t.biome == Biome::LushGrassland && d <= 2.2f) {
						try_apply_biome_change(ux, uy, Biome::Forest, MapChangeReason::DivineIntervention);
					}
				}
				const BiomeSpec& sp = biome_spec(t.biome);
				t.herb_food = std::min(sp.max_herb * 1.25f, t.herb_food + 30.0f * falloff);
				t.meat_food = std::min(sp.max_meat * 1.25f, t.meat_food + 25.0f * falloff);
			}
		}
		MapTile& center = m_tiles[detail::tile_idx(cx, cy, m_width)];
		const bool is_wild_land = center.biome == Biome::Wasteland
			|| center.biome == Biome::Forest
			|| center.biome == Biome::Mountain;
		if (is_wild_land && center.qi >= 92.0f && (center.surface_flags & SurfaceFlag::SPIRIT_VEIN) == 0u) {
			center.surface_flags |= SurfaceFlag::SPIRIT_VEIN;
			center.qi = 100.0f;
			rebuild_near_vein_mask();
			mark_tile_dirty(cx, cy, true);
			push_change(cx, cy, center.biome, center.biome, center.settlement, center.settlement, MapChangeReason::DivineIntervention);
		}
	} else {
		// 天雷：大范围清除煞气与封印裂隙，内圈林木焦毁
		constexpr int32_t R = 5;
		for (int32_t dy = -R; dy <= R; ++dy) {
			for (int32_t dx = -R; dx <= R; ++dx) {
				const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
				if (d > static_cast<float>(R)) {
					continue;
				}
				const int32_t nx = tx + dx;
				const int32_t ny = ty + dy;
				if (!detail::in_bounds(nx, ny, m_width, m_height)) {
					continue;
				}
				const uint32_t ux = static_cast<uint32_t>(nx);
				const uint32_t uy = static_cast<uint32_t>(ny);
				MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
				t.blight = std::max(0.0f, t.blight - 88.0f * (1.0f - d / (static_cast<float>(R) + 1.0f)));
				if (t.blight < 52.0f && (t.surface_flags & SurfaceFlag::BLIGHT_SCORCHED) != 0u) {
					t.surface_flags &= static_cast<uint8_t>(~SurfaceFlag::BLIGHT_SCORCHED);
					mark_tile_dirty(ux, uy, false);
				}
				if ((t.surface_flags & SurfaceFlag::BLIGHT_RIFT) != 0u && d <= 2.5f) {
					t.rift_suppress_ticks = static_cast<uint16_t>(20u * TICKS_PER_YEAR);
					t.surface_flags |= SurfaceFlag::RIFT_SUPPRESSED;
				}
				if (d <= 2.0f && t.biome == Biome::Forest) {
					try_apply_biome_change(ux, uy, Biome::Plains, MapChangeReason::DivineIntervention);
				}
			}
		}
	}

	return {};
}

std::expected<void, MapError> WorldMap::trigger_calamity(
	MapCalamityKind kind,
	int32_t tx,
	int32_t ty,
	float radius
) noexcept {
	if (!detail::in_bounds(tx, ty, m_width, m_height)) {
		return std::unexpected(MapError::OutOfBounds);
	}
	const float r_clamped = std::clamp(radius, 2.0f, 18.0f);
	const int32_t r = static_cast<int32_t>(std::ceil(r_clamped));
	const uint32_t cx = static_cast<uint32_t>(tx);
	const uint32_t cy = static_cast<uint32_t>(ty);

	for (int32_t dy = -r; dy <= r; ++dy) {
		for (int32_t dx = -r; dx <= r; ++dx) {
			const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy));
			if (d > r_clamped) {
				continue;
			}
			const int32_t nx = tx + dx;
			const int32_t ny = ty + dy;
			if (!detail::in_bounds(nx, ny, m_width, m_height)) {
				continue;
			}
			const uint32_t ux = static_cast<uint32_t>(nx);
			const uint32_t uy = static_cast<uint32_t>(ny);
			MapTile& t = m_tiles[detail::tile_idx(ux, uy, m_width)];
			const float falloff = 1.0f - d / r_clamped;

			switch (kind) {
				case MapCalamityKind::BlightEruption:
					if (t.biome != Biome::Water) {
						t.blight = std::min(100.0f, t.blight + 92.0f * falloff);
						if (t.blight >= 52.0f) {
							t.surface_flags |= SurfaceFlag::BLIGHT_SCORCHED;
							mark_tile_dirty(ux, uy, false);
						}
						if (d <= r_clamped * 0.48f && (t.biome == Biome::LushGrassland || t.biome == Biome::Forest)) {
							try_apply_biome_change(ux, uy, Biome::Wasteland, MapChangeReason::Calamity);
						}
					}
					break;

				case MapCalamityKind::GreatDrought:
					t.moisture = std::max(0.0f, t.moisture - 0.55f * falloff);
					if (t.biome == Biome::Water && d <= r_clamped * 0.55f) {
						try_apply_biome_change(ux, uy, Biome::Wasteland, MapChangeReason::Calamity);
					} else if ((t.biome == Biome::LushGrassland || t.biome == Biome::Plains || t.biome == Biome::Forest)
						&& d <= r_clamped * 0.72f) {
						const Biome dry_b = (t.biome == Biome::Forest) ? Biome::Plains : Biome::Wasteland;
						try_apply_biome_change(ux, uy, dry_b, MapChangeReason::Calamity);
					}
					break;

				case MapCalamityKind::Deluge:
					t.moisture = std::min(1.0f, t.moisture + 0.65f * falloff);
					// 任何聚落（含废墟）都不允许被淹成水域，避免废墟状态机永久卡死
					if (d <= r_clamped * 0.42f && t.elevation < 0.52f && t.settlement == SettlementState::None) {
						try_apply_biome_change(ux, uy, Biome::Water, MapChangeReason::Calamity);
					} else if (t.biome == Biome::Wasteland) {
						try_apply_biome_change(ux, uy, Biome::Plains, MapChangeReason::Calamity);
					} else if (t.biome == Biome::Plains && d <= r_clamped * 0.75f) {
						try_apply_biome_change(ux, uy, Biome::LushGrassland, MapChangeReason::Calamity);
					}
					break;

				case MapCalamityKind::MountainUpheaval:
					if (d <= r_clamped * 0.45f && t.biome != Biome::Water && !detail::is_settlement_active(t.settlement)) {
						t.elevation = std::min(1.0f, t.elevation + 0.35f * falloff);
						try_apply_biome_change(ux, uy, Biome::Mountain, MapChangeReason::Calamity);
					} else if (t.biome == Biome::Forest && d <= r_clamped * 0.75f) {
						try_apply_biome_change(ux, uy, Biome::Wasteland, MapChangeReason::Calamity);
					}
					break;
			}
		}
	}

	if (kind == MapCalamityKind::BlightEruption) {
		MapTile& center = m_tiles[detail::tile_idx(cx, cy, m_width)];
		if (center.biome != Biome::Water) {
			// 只在命中既有裂隙时刷新它；否则仅做一次性煞气爆发，
			// 避免每次煞潮都凭空新增一处永久裂隙（煞源只增不减）。
			center.surface_flags |= SurfaceFlag::BLIGHT_SCORCHED;
			center.blight = 95.0f;
			mark_tile_dirty(cx, cy, false);
		}
	}

	return {};
}

} // namespace core::world
