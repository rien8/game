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

	print("[SmokeTest] terrain_bytes=", terrain_bytes.size(),
		" overlay_bytes=", overlay_bytes.size(),
		" entity_floats=", entity_data.size(),
		" tribe_floats=", tribe_data.size(),
		" cast_ok=", cast_ok,
		" year=", stats.get("year", -1),
		" humans=", stats.get("alive_humans", -1),
		" logs=", logs.size())

	if terrain_bytes.size() != 16384:
		push_error("Unexpected terrain_bytes size: " + str(terrain_bytes.size()))
		quit(3)
		return
	if overlay_bytes.size() != 65536:
		push_error("Unexpected overlay_bytes size: " + str(overlay_bytes.size()))
		quit(4)
		return
	if entity_data.size() % 10 != 0 or entity_data.is_empty():
		push_error("Unexpected entity_data size: " + str(entity_data.size()))
		quit(5)
		return
	if not cast_ok:
		push_error("cast_power(0, 64, 64) failed: " + bridge.get_last_cast_error())
		quit(6)
		return

	print("[PASS] Phase 2 GDExtension headless smoke test succeeded!")
	bridge.free()
	quit(0)
