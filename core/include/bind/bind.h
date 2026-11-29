#pragma once

#include "map/map_world.h"
#include "sandbox/sandbox.h"

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/string.hpp>

namespace godot {

class WorldBridge : public Node {
	GDCLASS(WorldBridge, Node)

protected:
	static void _bind_methods();

public:
	WorldBridge() = default;
	~WorldBridge() override = default;

	[[nodiscard]] bool init_world(int p_width, int p_height, int64_t p_seed);
	void tick(int p_steps);
	[[nodiscard]] bool cast_power(int p_power_id, int p_tile_x, int p_tile_y);
	[[nodiscard]] String get_last_cast_error() const;

	[[nodiscard]] PackedByteArray get_map_terrain_bytes();
	[[nodiscard]] PackedByteArray get_map_overlay_bytes(int p_mode = 0);
	[[nodiscard]] PackedFloat32Array get_entity_render_data(double p_alpha = 1.0);
	[[nodiscard]] PackedFloat32Array get_tribe_render_data();

	[[nodiscard]] Array pop_event_logs();
	[[nodiscard]] Dictionary get_world_stats() const;
	[[nodiscard]] Dictionary pick_entity_at(double p_world_x, double p_world_y, double p_radius = 1.5) const;
	[[nodiscard]] Dictionary get_entity_detail(int p_kind, int64_t p_id) const;

	// PCG 地图与动态演化接口
	[[nodiscard]] bool init_pcg_map(int p_width, int p_height, int64_t p_seed);
	void tick_pcg_map(int p_steps);
	[[nodiscard]] Dictionary get_pcg_map_revisions() const;
	[[nodiscard]] PackedByteArray get_pcg_control_bytes();
	[[nodiscard]] PackedByteArray get_pcg_overlay_bytes(int p_mode = 0);
	[[nodiscard]] PackedFloat32Array get_pcg_prop_instances();
	[[nodiscard]] Dictionary get_pcg_tile_info(int p_tx, int p_ty) const;
	[[nodiscard]] Dictionary get_pcg_summary() const;
	[[nodiscard]] Array pop_pcg_change_logs();
	[[nodiscard]] bool pcg_place_settlement(int p_tx, int p_ty, bool p_large);
	[[nodiscard]] bool pcg_ruin_settlement(int p_tx, int p_ty);
	[[nodiscard]] bool pcg_apply_activity(int p_kind, int p_tx, int p_ty, double p_radius, double p_intensity);
	[[nodiscard]] bool pcg_cast_divine(int p_power_id, int p_tx, int p_ty);
	[[nodiscard]] bool pcg_trigger_calamity(int p_calamity_kind, int p_tx, int p_ty, double p_radius);

private:
	[[nodiscard]] String format_event_text(const core::EventLog& p_ev) const;
	[[nodiscard]] String format_tribe_name(uint32_t p_tribe_id) const;
	[[nodiscard]] String format_yao_name(uint16_t p_prefix_id, uint8_t p_species_id) const;

	core::WorldSim m_sim{};
	core::map::MapWorld m_map{};
	String m_last_error{};
	PackedByteArray m_terrain_buf{};
	PackedByteArray m_overlay_buf{};
	PackedByteArray m_pcg_control_buf{};
	PackedByteArray m_pcg_overlay_buf{};
	PackedFloat32Array m_pcg_prop_buf{};
	PackedFloat32Array m_entity_buf{};
	PackedFloat32Array m_tribe_buf{};
};

} // namespace godot
