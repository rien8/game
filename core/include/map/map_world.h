#pragma once

#include "map/map_config.h"
#include "map/map_types.h"

#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace core::map {

class MapWorld {
public:
	MapWorld() noexcept = default;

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
	[[nodiscard]] std::expected<void, MapError> mark_settlement_extinct(int32_t tx, int32_t ty) noexcept;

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
	[[nodiscard]] std::span<const MapPropInstance> props() const noexcept { return m_props; }
	[[nodiscard]] MapRevisions revisions() const noexcept { return m_revisions; }
	[[nodiscard]] uint64_t consume_dirty_chunks() noexcept;
	[[nodiscard]] std::vector<MapChangeRecord> pop_change_logs() noexcept;
	[[nodiscard]] MapSummaryStats summary_stats() const noexcept;

	[[nodiscard]] static std::string_view biome_name(Biome b) noexcept;
	[[nodiscard]] static std::string_view settlement_name(SettlementState s) noexcept;
	[[nodiscard]] static std::string_view change_reason_name(MapChangeReason r) noexcept;

private:
	void rebuild_props() noexcept;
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
	bool m_props_dirty = false;

	std::vector<MapTile> m_tiles;
	std::vector<MapPropInstance> m_props;
	std::vector<MapChangeRecord> m_change_logs;
	std::vector<float> m_blight_scratch;
	std::vector<uint8_t> m_land_mask;
};

} // namespace core::map
