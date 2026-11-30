#pragma once

#include "world/map_config.h"
#include "world/map_types.h"

#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace core::world {

class WorldMap {
public:
	WorldMap() noexcept = default;

	[[nodiscard]] std::expected<void, MapError> generate(
		uint32_t width,
		uint32_t height,
		uint64_t seed,
		const PcgMapConfig& cfg = PcgMapConfig{}
	) noexcept;

	void step(uint32_t steps = 1) noexcept;

	// 聚落生命周期接口
	[[nodiscard]] std::expected<uint32_t, MapError> place_settlement(
		int32_t tx,
		int32_t ty,
		bool large = false
	) noexcept;
	[[nodiscard]] std::expected<void, MapError> upgrade_settlement(int32_t tx, int32_t ty) noexcept;
	[[nodiscard]] std::expected<void, MapError> downgrade_settlement(int32_t tx, int32_t ty) noexcept;
	[[nodiscard]] std::expected<void, MapError> mark_settlement_extinct(int32_t tx, int32_t ty) noexcept;

	// 人兽觅食消耗接口（返回实际消耗量）
	[[nodiscard]] float consume_herb_food(int32_t tx, int32_t ty, float requested) noexcept;
	[[nodiscard]] float consume_meat_food(int32_t tx, int32_t ty, float requested) noexcept;

	// 人兽活动、天道干预与灾异接口
	[[nodiscard]] std::expected<void, MapError> apply_activity_pressure(
		ActivityKind kind,
		int32_t tx,
		int32_t ty,
		float radius,
		float intensity
	) noexcept;
	[[nodiscard]] std::expected<void, MapError> apply_divine_intervention(
		DivineMapPower power,
		int32_t tx,
		int32_t ty
	) noexcept;
	[[nodiscard]] std::expected<void, MapError> trigger_calamity(
		MapCalamityKind kind,
		int32_t tx,
		int32_t ty,
		float radius
	) noexcept;

	[[nodiscard]] uint32_t width() const noexcept { return m_width; }
	[[nodiscard]] uint32_t height() const noexcept { return m_height; }
	[[nodiscard]] uint64_t seed() const noexcept { return m_seed; }
	[[nodiscard]] uint64_t tick_count() const noexcept { return m_tick_count; }
	[[nodiscard]] uint32_t year() const noexcept {
		return static_cast<uint32_t>(m_tick_count / TICKS_PER_YEAR) + 1u;
	}

	[[nodiscard]] std::span<const MapTile> tiles() const noexcept { return m_tiles; }

	// Mutable access for generators/carvers that rewrite terrain in bulk
	// (P1.2 domain bias + spawn-guarantee carving). ALWAYS follow a batch of
	// edits with refresh_after_external_edit().
	[[nodiscard]] std::span<MapTile> tiles_mutable() noexcept { return m_tiles; }
	void refresh_after_external_edit() noexcept;
	// 主陆掩码按需重建：水陆分布变化后不会立刻全图 BFS，而是下次查询时刷新。
	// 返回的 span 在下一次水陆变化 + 查询之前有效。
	[[nodiscard]] std::span<const uint8_t> main_land_mask() const noexcept;
	[[nodiscard]] const MapTile& tile_at(int32_t tx, int32_t ty) const noexcept;
	[[nodiscard]] std::span<const MapPropInstance> props() const noexcept {
		if (m_props_dirty) {
			rebuild_props();
		}
		return m_props;
	}
	[[nodiscard]] MapRevisions revisions() const noexcept { return m_revisions; }
	[[nodiscard]] uint64_t consume_dirty_chunks() noexcept;
	[[nodiscard]] std::vector<MapChangeRecord> pop_change_logs() noexcept;
	[[nodiscard]] MapSummaryStats summary_stats() const noexcept;

	[[nodiscard]] static std::string_view biome_name(Biome b) noexcept;
	[[nodiscard]] static std::string_view settlement_name(SettlementState s) noexcept;
	[[nodiscard]] static std::string_view change_reason_name(MapChangeReason r) noexcept;

private:
	void rebuild_props() const noexcept;
	void rebuild_near_vein_mask() noexcept;
	void mark_tile_dirty(uint32_t tx, uint32_t ty, bool prop_changed) noexcept;
	void mark_all_dirty() noexcept;
	void push_change(
		uint32_t tx,
		uint32_t ty,
		Biome old_b,
		Biome new_b,
		SettlementState old_s,
		SettlementState new_s,
		MapChangeReason reason
	) noexcept;
	void step_environment_and_succession() noexcept;
	bool try_apply_biome_change(
		uint32_t tx,
		uint32_t ty,
		Biome new_biome,
		MapChangeReason reason
	) noexcept;

	uint32_t m_width = 0;
	uint32_t m_height = 0;
	uint64_t m_seed = 0;
	uint64_t m_rng_state[4]{};
	uint64_t m_tick_count = 0;
	uint32_t m_next_settlement_id = 1;
	PcgMapConfig m_cfg{};

	MapRevisions m_revisions{};
	mutable bool m_props_dirty = false;

	std::vector<MapTile> m_tiles;
	mutable std::vector<MapPropInstance> m_props;
	std::vector<MapChangeRecord> m_change_logs;
	std::vector<float> m_blight_scratch;
	mutable std::vector<uint8_t> m_land_mask;
	mutable bool m_land_mask_dirty = false;
	std::vector<uint8_t> m_near_vein_mask;
};

} // namespace core::world
