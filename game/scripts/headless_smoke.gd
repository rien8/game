extends SceneTree

func _init() -> void:
	var bridge := WorldBridge.new()
	if bridge == null:
		push_error("Failed to instantiate WorldBridge")
		quit(1)
		return

	var ok: bool = bridge.init_world(128, 128, 42)
	if not ok:
		push_error("init_world failed")
		quit(2)
		return

	bridge.tick(360)

	var terrain_bytes: PackedByteArray = bridge.get_map_terrain_bytes()
	var overlay_bytes: PackedByteArray = bridge.get_map_overlay_bytes(0)
	var entity_data: PackedFloat32Array = bridge.get_entity_render_data(0.5)
	var tribe_data: PackedFloat32Array = bridge.get_tribe_render_data()
	var cast_ok: bool = bridge.cast_power(0, 64, 64)
	var stats: Dictionary = bridge.get_world_stats()
	var logs: Array = bridge.pop_event_logs()

	# PCG Map 新接口验证
	var pcg_ctrl: PackedByteArray = bridge.get_pcg_control_bytes()
	var pcg_ov_herb: PackedByteArray = bridge.get_pcg_overlay_bytes(3)
	var pcg_ov_meat: PackedByteArray = bridge.get_pcg_overlay_bytes(4)
	var pcg_props: PackedFloat32Array = bridge.get_pcg_prop_instances()
	var pcg_revs: Dictionary = bridge.get_pcg_map_revisions()
	var pcg_sum: Dictionary = bridge.get_pcg_summary()
	var tile_info: Dictionary = bridge.get_pcg_tile_info(64, 64)

	# 寻一处非水域格子验证聚落建立与灭绝破败
	var settled := false
	for ty in range(20, 108):
		for tx in range(20, 108):
			var info: Dictionary = bridge.get_pcg_tile_info(tx, ty)
			if int(info.get("biome", 0)) != 0:
				settled = bridge.pcg_place_settlement(tx, ty, false)
				if settled:
					var ruined := bridge.pcg_ruin_settlement(tx, ty)
					if not ruined:
						push_error("pcg_ruin_settlement failed")
						quit(10)
						return
					break
		if settled:
			break

	var cal_ok: bool = bridge.pcg_trigger_calamity(1, 64, 64, 6.0)
	var pcg_logs: Array = bridge.pop_pcg_change_logs()

	print("[SmokeTest] terrain_bytes=", terrain_bytes.size(),
		" pcg_ctrl=", pcg_ctrl.size(),
		" pcg_props=", pcg_props.size() / 6,
		" settled=", settled,
		" cal_ok=", cal_ok,
		" pcg_logs=", pcg_logs.size(),
		" revs=", pcg_revs.get("terrain_revision", -1))

	if terrain_bytes.size() != 16384 or pcg_ctrl.size() != 65536:
		push_error("Unexpected byte buffer sizes")
		quit(3)
		return
	if overlay_bytes.size() != 65536 or pcg_ov_herb.size() != 65536 or pcg_ov_meat.size() != 65536:
		push_error("Unexpected overlay buffer sizes")
		quit(4)
		return
	if entity_data.size() % 10 != 0 or entity_data.is_empty():
		push_error("Unexpected entity_data size: " + str(entity_data.size()))
		quit(5)
		return
	if pcg_props.is_empty() or pcg_props.size() % 6 != 0:
		push_error("Unexpected pcg_props size: " + str(pcg_props.size()))
		quit(6)
		return
	if not cast_ok or not settled or not cal_ok or not tile_info.get("valid", false) or pcg_sum.is_empty():
		push_error("PCG map interaction smoke check failed")
		quit(7)
		return

	print("[PASS] GDExtension & PCG Map headless smoke test succeeded!")
	bridge.free()
	quit(0)
