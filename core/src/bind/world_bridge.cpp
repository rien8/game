#include "bind/bind.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/error_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>

namespace godot {

namespace {

struct Rgb {
	float r = 1.0f;
	float g = 1.0f;
	float b = 1.0f;
};

constexpr Rgb TRIBE_PALETTE[16] = {
	{0.28f, 0.78f, 0.92f}, {0.95f, 0.72f, 0.25f}, {0.55f, 0.88f, 0.42f}, {0.92f, 0.48f, 0.65f},
	{0.68f, 0.58f, 0.96f}, {0.98f, 0.55f, 0.30f}, {0.32f, 0.90f, 0.72f}, {0.96f, 0.90f, 0.38f},
	{0.42f, 0.62f, 0.98f}, {0.86f, 0.44f, 0.92f}, {0.72f, 0.92f, 0.28f}, {0.96f, 0.68f, 0.68f},
	{0.38f, 0.82f, 0.56f}, {0.88f, 0.76f, 0.52f}, {0.60f, 0.80f, 0.98f}, {0.98f, 0.82f, 0.52f},
};

[[nodiscard]] String sv_to_utf8(std::string_view sv) {
	if (sv.empty()) {
		return String();
	}
	// 直接传 data+len，避免每次构造临时 std::string
	return String::utf8(sv.data(), static_cast<int64_t>(sv.size()));
}

[[nodiscard]] String map_error_text(core::map::MapError err) {
	switch (err) {
		case core::map::MapError::InvalidDimensions: return String::utf8("地图尺寸非法（32–512）");
		case core::map::MapError::OutOfBounds: return String::utf8("目标超出大荒疆域");
		case core::map::MapError::UnpassableTerrain: return String::utf8("该地块为水域，无法建立聚落");
		case core::map::MapError::InvalidSettlementTransition: return String::utf8("聚落当前状态不允许该操作");
		case core::map::MapError::GenerationFailed: return String::utf8("地形生成失败，请更换种子");
	}
	return String::utf8("地图操作失败");
}

[[nodiscard]] String sim_error_text(core::Error err) {
	switch (err) {
		case core::Error::InvalidDimensions: return String::utf8("地图尺寸非法（32–512）");
		case core::Error::OutOfBounds: return String::utf8("目标超出大荒疆域");
		case core::Error::UnknownPower: return String::utf8("未知的天道权柄");
		case core::Error::InsufficientEssence: return String::utf8("天道本源不足");
		case core::Error::PowerOnCooldown: return String::utf8("权柄余韵未歇，尚在冷却中");
		case core::Error::NoTargetTribe: return String::utf8("方圆八格内无存活部族可启迪");
		case core::Error::InvalidTargetTerrain: return String::utf8("该地形不支持此权柄");
	}
	return String::utf8("操作失败");
}

[[nodiscard]] int64_t event_level(core::EventType type) noexcept {
	switch (type) {
		case core::EventType::HumanityExtinct:
		case core::EventType::AncientYaoSlain:
			return 2;
		case core::EventType::Calamity:
		case core::EventType::AncientYaoBorn:
		case core::EventType::AncientYaoKill:
		case core::EventType::TribeExtinct:
		case core::EventType::TribeMerged:
		case core::EventType::DivineMiracle:
			return 1;
		default:
			return 0;
	}
}

// 地图演化记录映射到《大荒纪事》的事件着色分类（0..10，与 chronicle_panel.gd 对齐）
[[nodiscard]] int64_t change_log_type(core::map::MapChangeReason reason) noexcept {
	using core::map::MapChangeReason;
	switch (reason) {
		case MapChangeReason::SettlementFounded: return 0;
		case MapChangeReason::SettlementUpgraded: return 1;
		case MapChangeReason::SettlementDowngraded: return 8;
		case MapChangeReason::SettlementRuined:
		case MapChangeReason::SettlementAssimilated: return 9;
		case MapChangeReason::DivineIntervention:
		case MapChangeReason::SpiritVeinPulse: return 3;
		case MapChangeReason::Calamity:
		case MapChangeReason::BlightErosion: return 4;
		default: return 2;
	}
}

[[nodiscard]] bool change_log_is_major(core::map::MapChangeReason reason) noexcept {
	using core::map::MapChangeReason;
	switch (reason) {
		case MapChangeReason::SettlementFounded:
		case MapChangeReason::SettlementRuined:
		case MapChangeReason::DivineIntervention:
		case MapChangeReason::SpiritVeinPulse:
		case MapChangeReason::Calamity:
		case MapChangeReason::BlightErosion:
			return true;
		default:
			return false;
	}
}

[[nodiscard]] String tech_mask_name(uint32_t mask) {
	if (mask == core::TechMask::FIRECRAFT) {
		return String::utf8("钻木取火");
	}
	if (mask == core::TechMask::HUNTING) {
		return String::utf8("结阵狩猎");
	}
	if (mask == core::TechMask::HERBOLOGY) {
		return String::utf8("抗瘴草药");
	}
	return String::utf8("未知技艺");
}

[[nodiscard]] String totem_name(core::TotemType totem) {
	switch (totem) {
		case core::TotemType::Ancestor: return String::utf8("祖灵图腾");
		case core::TotemType::Thunder: return String::utf8("雷霆图腾");
		case core::TotemType::SpiritSpring: return String::utf8("灵泉图腾");
		case core::TotemType::BeastSlayer: return String::utf8("戮妖图腾");
	}
	return String::utf8("祖灵图腾");
}

[[nodiscard]] String human_state_name(core::HumanState st) {
	switch (st) {
		case core::HumanState::Wander: return String::utf8("游荡寻偶");
		case core::HumanState::Forage: return String::utf8("觅食采集");
		case core::HumanState::Flee: return String::utf8("遇险奔逃");
		case core::HumanState::Worship: return String::utf8("图腾祭祀");
		case core::HumanState::Combat: return String::utf8("结阵围猎");
		case core::HumanState::Reproduce: return String::utf8("求偶繁衍");
	}
	return String::utf8("游荡");
}

[[nodiscard]] String beast_state_name(core::BeastState st) {
	switch (st) {
		case core::BeastState::Patrol: return String::utf8("巡游领地");
		case core::BeastState::Graze: return String::utf8("食草觅食");
		case core::BeastState::Hunt: return String::utf8("猎食追击");
		case core::BeastState::Flee: return String::utf8("重伤逃遁");
	}
	return String::utf8("巡游");
}

} // namespace

void WorldBridge::_bind_methods() {
	ClassDB::bind_method(D_METHOD("init_world", "width", "height", "seed"), &WorldBridge::init_world);
	ClassDB::bind_method(D_METHOD("tick", "steps"), &WorldBridge::tick);
	ClassDB::bind_method(D_METHOD("cast_power", "power_id", "tile_x", "tile_y"), &WorldBridge::cast_power);
	ClassDB::bind_method(D_METHOD("get_last_cast_error"), &WorldBridge::get_last_cast_error);

	ClassDB::bind_method(D_METHOD("get_map_terrain_bytes"), &WorldBridge::get_map_terrain_bytes);
	ClassDB::bind_method(D_METHOD("get_map_overlay_bytes", "mode"), &WorldBridge::get_map_overlay_bytes, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("get_entity_render_data", "alpha"), &WorldBridge::get_entity_render_data, DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("get_tribe_render_data"), &WorldBridge::get_tribe_render_data);

	ClassDB::bind_method(D_METHOD("pop_event_logs"), &WorldBridge::pop_event_logs);
	ClassDB::bind_method(D_METHOD("get_world_stats"), &WorldBridge::get_world_stats);
	ClassDB::bind_method(D_METHOD("pick_entity_at", "world_x", "world_y", "radius"), &WorldBridge::pick_entity_at, DEFVAL(1.5));
	ClassDB::bind_method(D_METHOD("get_entity_detail", "kind", "id"), &WorldBridge::get_entity_detail);

	ClassDB::bind_method(D_METHOD("init_pcg_map", "width", "height", "seed"), &WorldBridge::init_pcg_map);
	ClassDB::bind_method(D_METHOD("tick_pcg_map", "steps"), &WorldBridge::tick_pcg_map);
	ClassDB::bind_method(D_METHOD("get_pcg_map_revisions"), &WorldBridge::get_pcg_map_revisions);
	ClassDB::bind_method(D_METHOD("get_pcg_control_bytes"), &WorldBridge::get_pcg_control_bytes);
	ClassDB::bind_method(D_METHOD("get_pcg_overlay_bytes", "mode"), &WorldBridge::get_pcg_overlay_bytes, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("get_pcg_prop_instances"), &WorldBridge::get_pcg_prop_instances);
	ClassDB::bind_method(D_METHOD("get_pcg_tile_info", "tx", "ty"), &WorldBridge::get_pcg_tile_info);
	ClassDB::bind_method(D_METHOD("get_pcg_summary"), &WorldBridge::get_pcg_summary);
	ClassDB::bind_method(D_METHOD("pop_pcg_change_logs"), &WorldBridge::pop_pcg_change_logs);
	ClassDB::bind_method(D_METHOD("pcg_place_settlement", "tx", "ty", "large"), &WorldBridge::pcg_place_settlement, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("pcg_ruin_settlement", "tx", "ty"), &WorldBridge::pcg_ruin_settlement);
	ClassDB::bind_method(D_METHOD("pcg_apply_activity", "kind", "tx", "ty", "radius", "intensity"), &WorldBridge::pcg_apply_activity, DEFVAL(4.0), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("pcg_cast_divine", "power_id", "tx", "ty"), &WorldBridge::pcg_cast_divine);
	ClassDB::bind_method(D_METHOD("pcg_trigger_calamity", "calamity_kind", "tx", "ty", "radius"), &WorldBridge::pcg_trigger_calamity, DEFVAL(8.0));
}

bool WorldBridge::init_world(int p_width, int p_height, int64_t p_seed) {
	if (p_width < 32 || p_height < 32 || p_width > 512 || p_height > 512) {
		m_last_error = String::utf8("地图尺寸非法（32–512）");
		ERR_FAIL_V_MSG(false, "Invalid map dimensions.");
	}

	uint64_t final_seed = static_cast<uint64_t>(p_seed);
	if (p_seed <= 0) {
		const auto now = std::chrono::high_resolution_clock::now().time_since_epoch().count();
		final_seed = static_cast<uint64_t>(now) ^ 0x9E3779B97F4A7C15ull;
		if (final_seed == 0) {
			final_seed = 42ull;
		}
	}

	const auto res = m_sim.init_world(static_cast<uint32_t>(p_width), static_cast<uint32_t>(p_height), final_seed);
	if (!res) {
		m_last_error = sim_error_text(res.error());
		return false;
	}

	const int64_t tile_cnt = static_cast<int64_t>(p_width) * static_cast<int64_t>(p_height);
	m_terrain_buf.resize(tile_cnt);
	m_overlay_buf.resize(tile_cnt * 4);
	m_pcg_control_buf.resize(tile_cnt * 4);
	m_pcg_overlay_buf.resize(tile_cnt * 4);
	m_last_error = String();
	return true;
}

void WorldBridge::tick(int p_steps) {
	if (p_steps <= 0) {
		return;
	}
	// 防止 GDScript 误传超大步数造成主线程长时间阻塞（正常单帧 <= 60）
	ERR_FAIL_COND_MSG(p_steps > 4096, "tick steps too large.");
	m_sim.step(static_cast<uint32_t>(p_steps));
}

bool WorldBridge::cast_power(int p_power_id, int p_tile_x, int p_tile_y) {
	if (p_power_id < 0 || p_power_id > 2) {
		m_last_error = String::utf8("未知的天道权柄");
		return false;
	}

	const auto res = m_sim.cast_power(static_cast<core::PowerId>(p_power_id), p_tile_x, p_tile_y);
	if (!res) {
		switch (res.error()) {
			case core::Error::OutOfBounds:
				m_last_error = String::utf8("目标超出大荒疆域");
				break;
			case core::Error::InsufficientEssence:
				if (p_power_id == 0) {
					m_last_error = String::utf8("天道本源不足（聚灵需 30 点）");
				} else if (p_power_id == 1) {
					m_last_error = String::utf8("天道本源不足（天雷需 45 点）");
				} else {
					m_last_error = String::utf8("天道本源不足（启迪需 60 点）");
				}
				break;
			case core::Error::PowerOnCooldown:
				m_last_error = String::utf8("权柄余韵未歇，尚在冷却中");
				break;
			case core::Error::NoTargetTribe:
				m_last_error = String::utf8("方圆八格内无存活部族可启迪");
				break;
			default:
				m_last_error = sim_error_text(res.error());
				break;
		}
		return false;
	}

	m_last_error = String();
	return true;
}

String WorldBridge::get_last_cast_error() const {
	return m_last_error;
}

PackedByteArray WorldBridge::get_map_terrain_bytes() {
	const auto tiles = m_sim.map().tiles();
	if (m_terrain_buf.size() != static_cast<int64_t>(tiles.size())) {
		m_terrain_buf.resize(static_cast<int64_t>(tiles.size()));
	}
	uint8_t* dst = m_terrain_buf.ptrw();
	for (size_t i = 0; i < tiles.size(); ++i) {
		uint8_t legacy_t = 0u;
		if (tiles[i].biome == core::map::Biome::Water) {
			legacy_t = 2u;
		} else if ((tiles[i].surface_flags & core::map::SurfaceFlag::SPIRIT_VEIN) != 0u) {
			legacy_t = 3u;
		} else if (tiles[i].biome == core::map::Biome::Forest) {
			legacy_t = 1u;
		}
		const uint8_t rift_bit = ((tiles[i].surface_flags & core::map::SurfaceFlag::BLIGHT_RIFT) != 0u) ? 0x80u : 0x00u;
		dst[i] = legacy_t | rift_bit;
	}
	return m_terrain_buf;
}

PackedByteArray WorldBridge::get_map_overlay_bytes(int p_mode) {
	if (p_mode < 0 || p_mode > 3) {
		ERR_FAIL_V_MSG(PackedByteArray{}, "overlay mode out of range.");
	}
	const auto tiles = m_sim.map().tiles();
	const int64_t needed = static_cast<int64_t>(tiles.size()) * 4;
	if (m_overlay_buf.size() != needed) {
		m_overlay_buf.resize(needed);
	}
	uint8_t* dst = m_overlay_buf.ptrw();

	const auto to_u8 = [](float v) noexcept {
		return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f));
	};

	for (size_t i = 0; i < tiles.size(); ++i) {
		const core::map::MapTile& t = tiles[i];
		uint8_t r = 0;
		uint8_t g = 0;
		uint8_t b = 0;
		uint8_t a = 0;

		if (t.biome != core::map::Biome::Water) {
			const float total_food = t.herb_food + t.meat_food;
			if (p_mode == 1) {
				// 纯灵气
				r = 30;
				g = 220;
				b = 200;
				a = to_u8(t.qi * 2.1f);
			} else if (p_mode == 2) {
				// 纯煞气
				r = 210;
				g = 35;
				b = 160;
				a = to_u8(t.blight * 2.3f);
			} else if (p_mode == 3) {
				// 纯食物
				r = 150;
				g = 225;
				b = 50;
				a = to_u8(total_food * 1.6f);
			} else {
				// 综合视图
				r = to_u8(t.blight * 2.2f);
				g = to_u8(t.qi * 1.8f + total_food * 0.5f);
				b = to_u8(t.qi * 1.5f + t.blight * 1.8f);
				a = to_u8(std::min(175.0f, std::max(t.blight * 1.7f, std::max(t.qi - 35.0f, 0.0f) * 1.3f)));
			}
		}

		const size_t base = i * 4;
		dst[base + 0] = r;
		dst[base + 1] = g;
		dst[base + 2] = b;
		dst[base + 3] = a;
	}
	return m_overlay_buf;
}

PackedFloat32Array WorldBridge::get_entity_render_data(double p_alpha) {
	const float alpha = std::clamp(static_cast<float>(p_alpha), 0.0f, 1.0f);
	const auto humans = m_sim.humans();
	const auto beasts = m_sim.beasts();
	const auto tribes = m_sim.tribes();
	const uint32_t adult_age = 16u * core::TICKS_PER_YEAR;

	size_t alive_count = 0;
	for (const core::Human& hm : humans) {
		if (hm.alive) {
			++alive_count;
		}
	}
	for (const core::Beast& b : beasts) {
		if (b.alive) {
			++alive_count;
		}
	}

	m_entity_buf.resize(static_cast<int64_t>(alive_count) * 10);
	float* dst = m_entity_buf.ptrw();
	size_t out_idx = 0;

	for (const core::Human& hm : humans) {
		if (!hm.alive) {
			continue;
		}
		const float ix = hm.prev_x + (hm.x - hm.prev_x) * alpha;
		const float iy = hm.prev_y + (hm.y - hm.prev_y) * alpha;

		float scale = (hm.age < adult_age) ? 0.72f : 1.0f;
		if ((hm.traits & core::TraitMask::DIVINE_MIGHT) != 0u && hm.age >= adult_age) {
			scale = 1.18f;
		}

		const uint16_t color_id = (hm.tribe_id > 0u && hm.tribe_id <= tribes.size()) ? tribes[hm.tribe_id - 1u].color_id : 0u;
		const Rgb& col = TRIBE_PALETTE[color_id % 16u];

		const float action_val = static_cast<float>(hm.intent.type);

		uint32_t flags = 0u;
		if ((hm.traits & core::TraitMask::FIRE_MASTERY) != 0u) {
			flags |= 1u;
		}
		if ((hm.traits & core::TraitMask::BLIGHT_RESIST) != 0u) {
			flags |= 2u;
		}
		if ((hm.traits & (core::TraitMask::DIVINE_MIGHT | core::TraitMask::LONGEVITY)) != 0u) {
			flags |= 4u;
		}
		if (hm.miracle_witness_ticks > 0u) {
			flags |= 8u;
		}
		const uint32_t phase_bucket = (hm.id * 37u) & 0xFFu;
		const uint32_t packed_meta = (phase_bucket << 4u) | flags;

		const size_t base = out_idx * 10;
		dst[base + 0] = ix;
		dst[base + 1] = iy;
		dst[base + 2] = scale;
		dst[base + 3] = (hm.sex == core::Sex::Male) ? 0.0f : 1.0f;
		dst[base + 4] = col.r;
		dst[base + 5] = col.g;
		dst[base + 6] = col.b;
		dst[base + 7] = static_cast<float>(hm.facing);
		dst[base + 8] = action_val;
		dst[base + 9] = static_cast<float>(packed_meta);
		++out_idx;
	}

	for (const core::Beast& b : beasts) {
		if (!b.alive) {
			continue;
		}
		const float ix = b.prev_x + (b.x - b.prev_x) * alpha;
		const float iy = b.prev_y + (b.y - b.prev_y) * alpha;

		float scale = 1.15f;
		float type_val = 2.0f;
		Rgb col{0.82f, 0.72f, 0.50f};
		uint32_t flags = 0u;

		if (b.species == core::BeastSpecies::Predator) {
			if (b.is_ancient_yao) {
				scale = 2.0f;
				type_val = 4.0f;
				col = Rgb{0.46f, 0.12f, 0.56f};
				flags |= 4u;
			} else {
				scale = 1.35f;
				type_val = 3.0f;
				col = Rgb{0.92f, 0.25f, 0.22f};
			}
		}

		const float state_val = static_cast<float>(b.state);
		const uint32_t phase_bucket = (b.id * 53u) & 0xFFu;
		const uint32_t packed_meta = (phase_bucket << 4u) | flags;

		const size_t base = out_idx * 10;
		dst[base + 0] = ix;
		dst[base + 1] = iy;
		dst[base + 2] = scale;
		dst[base + 3] = type_val;
		dst[base + 4] = col.r;
		dst[base + 5] = col.g;
		dst[base + 6] = col.b;
		dst[base + 7] = static_cast<float>(b.facing);
		dst[base + 8] = state_val;
		dst[base + 9] = static_cast<float>(packed_meta);
		++out_idx;
	}

	return m_entity_buf;
}

PackedFloat32Array WorldBridge::get_tribe_render_data() {
	const auto tribes = m_sim.tribes();
	size_t alive_cnt = 0;
	for (const core::Tribe& tr : tribes) {
		if (tr.alive) {
			++alive_cnt;
		}
	}
	m_tribe_buf.resize(static_cast<int64_t>(alive_cnt) * 6);
	float* dst = m_tribe_buf.ptrw();
	size_t out_idx = 0;
	for (const core::Tribe& tr : tribes) {
		if (!tr.alive) {
			continue;
		}
		const size_t base = out_idx * 6;
		dst[base + 0] = tr.camp_x;
		dst[base + 1] = tr.camp_y;
		dst[base + 2] = static_cast<float>(tr.color_id);
		dst[base + 3] = static_cast<float>(tr.totem);
		dst[base + 4] = static_cast<float>(tr.member_count);
		dst[base + 5] = tr.faith;
		++out_idx;
	}
	return m_tribe_buf;
}

String WorldBridge::format_tribe_name(uint32_t p_tribe_id) const {
	const auto tr = m_sim.find_tribe(p_tribe_id);
	if (!tr) {
		return String::utf8("无名氏");
	}
	return sv_to_utf8(core::WorldSim::tribe_surname(tr->surname_id)) + String::utf8("氏");
}

String WorldBridge::format_yao_name(uint16_t p_prefix_id, uint8_t p_species_id) const {
	return sv_to_utf8(core::WorldSim::yao_prefix(p_prefix_id))
		+ sv_to_utf8(core::WorldSim::beast_species_name(core::BeastSpecies::Predator, p_species_id));
}

String WorldBridge::format_event_text(const core::EventLog& p_ev) const {
	const String yr = String::num_int64(p_ev.year);
	const String pos = String("(") + String::num_int64(p_ev.tile_x) + String(",") + String::num_int64(p_ev.tile_y) + String(")");

	switch (p_ev.type) {
		case core::EventType::TribeFounded:
			if (p_ev.param_a == 1u) {
				return String::utf8("【大荒 ") + yr + String::utf8(" 年】")
					+ format_tribe_name(p_ev.subject_id) + String::utf8("自")
					+ format_tribe_name(p_ev.secondary_id) + String::utf8("分脉而出，立图腾于 ") + pos + String::utf8("。");
			}
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】")
				+ format_tribe_name(p_ev.subject_id) + String::utf8("立图腾于 ") + pos + String::utf8("，聚族而居，薪火初燃。");

		case core::EventType::TechAwakened:
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】")
				+ format_tribe_name(p_ev.subject_id) + String::utf8("先民观天地万物，顿悟技艺【")
				+ tech_mask_name(p_ev.param_a) + String::utf8("】，生机大振！");

		case core::EventType::GenMilestone:
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】")
				+ format_tribe_name(p_ev.subject_id) + String::utf8("生生不息，血脉已传至第 ")
				+ String::num_int64(p_ev.param_a) + String::utf8(" 代。");

		case core::EventType::DivineMiracle: {
			String pname = String::utf8("聚灵");
			if (p_ev.param_a == 1u) {
				pname = String::utf8("天雷");
			} else if (p_ev.param_a == 2u) {
				pname = String::utf8("启迪");
			}
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】天道垂怜，降【")
				+ pname + String::utf8("】于 ") + pos + String::utf8("，万灵震怖稽首。");
		}

		case core::EventType::Calamity:
			if (p_ev.param_a == 0u) {
				return String::utf8("【大荒 ") + yr + String::utf8(" 年】天地失序，") + pos + String::utf8(" 忽发【煞潮喷发】并伴随【凶兽狂潮】，瘴雾四溢！");
			}
			if (p_ev.param_a == 1u) {
				return String::utf8("【大荒 ") + yr + String::utf8(" 年】天地失序，") + pos + String::utf8(" 降临【赤地大旱】，水泽枯竭、草木凋零！");
			}
			if (p_ev.param_a == 2u) {
				return String::utf8("【大荒 ") + yr + String::utf8(" 年】天地失序，") + pos + String::utf8(" 爆发【洪泽漫溢】，低洼化泽、生灵迁避！");
			}
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】天地失序，") + pos + String::utf8(" 忽起【山崩地裂】，山岳隆起、震慑八荒！");

		case core::EventType::AncientYaoBorn:
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】凶兽沐血百年，于 ") + pos
				+ String::utf8(" 蜕变为大妖【") + format_yao_name(static_cast<uint16_t>(p_ev.param_a), static_cast<uint8_t>(p_ev.param_b))
				+ String::utf8("】，凶威盖世！");

		case core::EventType::AncientYaoKill: {
			const uint16_t prefix_id = static_cast<uint16_t>(p_ev.param_b >> 8u);
			const uint8_t species_id = static_cast<uint8_t>(p_ev.param_b & 0xFFu);
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】大妖【")
				+ format_yao_name(prefix_id, species_id)
				+ String::utf8("】肆虐山泽，累计已吞噬人族 ") + String::num_int64(p_ev.param_a) + String::utf8(" 口！");
		}

		case core::EventType::AncientYaoSlain:
			if (p_ev.subject_id > 0u) {
				return String::utf8("【大荒 ") + yr + String::utf8(" 年】壮哉！")
					+ format_tribe_name(p_ev.subject_id) + String::utf8("勇士浴血合围，终诛灭大妖【")
					+ format_yao_name(static_cast<uint16_t>(p_ev.param_a), static_cast<uint8_t>(p_ev.param_b))
					+ String::utf8("】，立戮妖图腾！");
			}
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】天雷破空，大妖【")
				+ format_yao_name(static_cast<uint16_t>(p_ev.param_a), static_cast<uint8_t>(p_ev.param_b))
				+ String::utf8("】伏诛于 ") + pos + String::utf8("！");

		case core::EventType::TribeMerged:
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】")
				+ format_tribe_name(p_ev.subject_id) + String::utf8("丁口凋零，举族汇入邻近之")
				+ format_tribe_name(p_ev.secondary_id) + String::utf8("，共御荒古。");

		case core::EventType::TribeExtinct:
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】")
				+ format_tribe_name(p_ev.subject_id) + String::utf8("最后一人殒命，图腾倾颓，氏族绝迹于大荒。");

		case core::EventType::HumanityExtinct:
			return String::utf8("【大荒 ") + yr + String::utf8(" 年】人族薪火尽灭，唯余山海万兽与漫漫岁月空自流转……");
	}
	return String::utf8("【大荒纪事】");
}

Array WorldBridge::pop_event_logs() {
	const auto logs = m_sim.pop_event_logs();
	Array arr;
	for (const core::EventLog& ev : logs) {
		Dictionary d;
		d["year"] = static_cast<int64_t>(ev.year);
		d["type"] = static_cast<int64_t>(ev.type);
		d["level"] = event_level(ev.type);
		d["tile_x"] = static_cast<int64_t>(ev.tile_x);
		d["tile_y"] = static_cast<int64_t>(ev.tile_y);
		d["text"] = format_event_text(ev);
		arr.append(d);
	}
	return arr;
}

Dictionary WorldBridge::get_world_stats() const {
	const core::WorldStats st = m_sim.stats();
	Dictionary d;
	d["total_ticks"] = static_cast<int64_t>(st.total_ticks);
	d["year"] = static_cast<int64_t>(st.year);
	d["solar_term"] = static_cast<int64_t>(st.solar_term);
	d["solar_term_name"] = sv_to_utf8(core::WorldSim::solar_term_name(st.solar_term));
	d["alive_humans"] = static_cast<int64_t>(st.alive_humans);
	d["alive_tribes"] = static_cast<int64_t>(st.alive_tribes);
	d["max_generation"] = static_cast<int64_t>(st.max_generation);
	d["alive_herbivores"] = static_cast<int64_t>(st.alive_herbivores);
	d["alive_predators"] = static_cast<int64_t>(st.alive_predators);
	d["alive_ancient_yao"] = static_cast<int64_t>(st.alive_ancient_yao);
	d["total_tribes_founded"] = static_cast<int64_t>(st.total_tribes_founded);
	d["ancient_yao_slain_count"] = static_cast<int64_t>(st.ancient_yao_slain_count);
	d["heaven_essence"] = static_cast<double>(st.heaven_essence);
	d["max_essence"] = static_cast<double>(st.max_essence);
	d["cd_gather_qi"] = static_cast<int64_t>(st.power_cd_gather_qi);
	d["cd_thunder"] = static_cast<int64_t>(st.power_cd_thunder);
	d["cd_enlighten"] = static_cast<int64_t>(st.power_cd_enlighten);
	d["next_calamity_year"] = static_cast<int64_t>(st.next_calamity_year);
	d["extinction_triggered"] = st.extinction_triggered;
	return d;
}

Dictionary WorldBridge::pick_entity_at(double p_world_x, double p_world_y, double p_radius) const {
	const core::PickedTarget target = m_sim.pick_nearest(
		static_cast<float>(p_world_x),
		static_cast<float>(p_world_y),
		static_cast<float>(p_radius)
	);
	Dictionary d;
	d["kind"] = static_cast<int64_t>(target.kind);
	d["id"] = static_cast<int64_t>(target.id);
	return d;
}

Dictionary WorldBridge::get_entity_detail(int p_kind, int64_t p_id) const {
	Dictionary d;
	d["kind"] = p_kind;
	d["id"] = p_id;
	d["alive"] = false;

	if (p_id <= 0) {
		return d;
	}

	const auto kind = static_cast<core::EntityKind>(p_kind);
	if (kind == core::EntityKind::Human) {
		const auto hm_opt = m_sim.find_human(static_cast<uint32_t>(p_id));
		if (!hm_opt || !hm_opt->alive) {
			return d;
		}
		const core::Human& hm = *hm_opt;
		const auto tr_opt = m_sim.find_tribe(hm.tribe_id);
		const String clan = tr_opt ? sv_to_utf8(core::WorldSim::tribe_surname(tr_opt->surname_id)) : String::utf8("无名");
		const String given = sv_to_utf8(core::WorldSim::human_given_name(hm.sex, hm.given_name_id));

		String traits_str;
		if ((hm.traits & core::TraitMask::BLIGHT_RESIST) != 0u) {
			traits_str += String::utf8("[耐瘴] ");
		}
		if ((hm.traits & core::TraitMask::DIVINE_MIGHT) != 0u) {
			traits_str += String::utf8("[神力] ");
		}
		if ((hm.traits & core::TraitMask::LONGEVITY) != 0u) {
			traits_str += String::utf8("[长寿] ");
		}
		if ((hm.traits & core::TraitMask::FIRE_MASTERY) != 0u) {
			traits_str += String::utf8("[御火] ");
		}
		if (traits_str.is_empty()) {
			traits_str = String::utf8("凡胎（无特殊血脉）");
		}

		d["alive"] = true;
		d["name"] = clan + String::utf8("·") + given;
		d["sex"] = (hm.sex == core::Sex::Male) ? String::utf8("男") : String::utf8("女");
		d["tribe_name"] = clan + String::utf8("氏");
		d["totem_name"] = tr_opt ? totem_name(tr_opt->totem) : String::utf8("祖灵图腾");
		d["generation"] = static_cast<int64_t>(hm.generation);
		d["age_years"] = static_cast<int64_t>(hm.age / core::TICKS_PER_YEAR);
		d["max_age_years"] = static_cast<int64_t>(hm.max_age / core::TICKS_PER_YEAR);
		d["hp"] = static_cast<double>(hm.hp);
		d["max_hp"] = static_cast<double>(hm.max_hp);
		d["hunger"] = static_cast<double>(hm.hunger);
		d["state_name"] = human_state_name(hm.state);
		d["traits_text"] = traits_str;
		d["x"] = static_cast<double>(hm.x);
		d["y"] = static_cast<double>(hm.y);
		d["prev_x"] = static_cast<double>(hm.prev_x);
		d["prev_y"] = static_cast<double>(hm.prev_y);
		return d;
	}

	if (kind == core::EntityKind::Beast) {
		const auto b_opt = m_sim.find_beast(static_cast<uint32_t>(p_id));
		if (!b_opt || !b_opt->alive) {
			return d;
		}
		const core::Beast& b = *b_opt;
		const String sp_name = sv_to_utf8(core::WorldSim::beast_species_name(b.species, b.species_name_id));
		const String full_name = b.is_ancient_yao
			? (String::utf8("【大妖】") + format_yao_name(b.yao_prefix_id, b.species_name_id))
			: sp_name;

		d["alive"] = true;
		d["name"] = full_name;
		d["species_type"] = b.is_ancient_yao
			? String::utf8("传世千年老妖")
			: ((b.species == core::BeastSpecies::Herbivore) ? String::utf8("食草异兽") : String::utf8("掠食凶兽"));
		d["is_ancient_yao"] = b.is_ancient_yao;
		d["age_years"] = static_cast<int64_t>(b.age / core::TICKS_PER_YEAR);
		d["max_age_years"] = static_cast<int64_t>(b.max_age / core::TICKS_PER_YEAR);
		d["hp"] = static_cast<double>(b.hp);
		d["max_hp"] = static_cast<double>(b.max_hp);
		d["hunger"] = static_cast<double>(b.hunger);
		d["kills"] = static_cast<int64_t>(b.kills);
		d["state_name"] = beast_state_name(b.state);
		d["x"] = static_cast<double>(b.x);
		d["y"] = static_cast<double>(b.y);
		d["prev_x"] = static_cast<double>(b.prev_x);
		d["prev_y"] = static_cast<double>(b.prev_y);
		return d;
	}

	if (kind == core::EntityKind::TribeTotem) {
		const auto tr_opt = m_sim.find_tribe(static_cast<uint32_t>(p_id));
		if (!tr_opt || !tr_opt->alive) {
			return d;
		}
		const core::Tribe& tr = *tr_opt;
		String tech_str;
		if ((tr.tech_mask & core::TechMask::FIRECRAFT) != 0u) {
			tech_str += String::utf8("[钻木取火] ");
		}
		if ((tr.tech_mask & core::TechMask::HUNTING) != 0u) {
			tech_str += String::utf8("[结阵狩猎] ");
		}
		if ((tr.tech_mask & core::TechMask::HERBOLOGY) != 0u) {
			tech_str += String::utf8("[抗瘴草药] ");
		}
		if (tech_str.is_empty()) {
			tech_str = String::utf8("尚无传承技艺");
		}

		d["alive"] = true;
		d["name"] = sv_to_utf8(core::WorldSim::tribe_surname(tr.surname_id)) + String::utf8("氏");
		d["totem_name"] = totem_name(tr.totem);
		d["member_count"] = static_cast<int64_t>(tr.member_count);
		d["male_count"] = static_cast<int64_t>(tr.male_count);
		d["female_count"] = static_cast<int64_t>(tr.female_count);
		d["tech_text"] = tech_str;
		d["blessed_births_left"] = static_cast<int64_t>(tr.blessed_births_left);
		d["x"] = static_cast<double>(tr.camp_x);
		d["y"] = static_cast<double>(tr.camp_y);
		d["prev_x"] = static_cast<double>(tr.camp_x);
		d["prev_y"] = static_cast<double>(tr.camp_y);
		return d;
	}

	return d;
}

bool WorldBridge::init_pcg_map(int p_width, int p_height, int64_t p_seed) {
	return init_world(p_width, p_height, p_seed);
}

void WorldBridge::tick_pcg_map(int p_steps) {
	tick(p_steps);
}

Dictionary WorldBridge::get_pcg_map_revisions() const {
	const auto& pcg_map = m_sim.map();
	const auto rev = pcg_map.revisions();
	Dictionary d;
	d["terrain_revision"] = static_cast<int64_t>(rev.terrain_revision);
	d["prop_revision"] = static_cast<int64_t>(rev.prop_revision);
	d["dirty_chunk_mask"] = static_cast<int64_t>(rev.dirty_chunk_mask);
	d["dirty_chunks_truncated"] = rev.dirty_chunks_truncated;
	d["year"] = static_cast<int64_t>(pcg_map.year());
	d["tick_count"] = static_cast<int64_t>(pcg_map.tick_count());
	return d;
}

PackedByteArray WorldBridge::get_pcg_control_bytes() {
	auto& pcg_map = m_sim.map();
	const auto tiles = pcg_map.tiles();
	const int64_t needed = static_cast<int64_t>(tiles.size()) * 4;
	if (m_pcg_control_buf.size() != needed) {
		m_pcg_control_buf.resize(needed);
	}
	uint8_t* dst = m_pcg_control_buf.ptrw();
	for (size_t i = 0; i < tiles.size(); ++i) {
		const core::map::MapTile& t = tiles[i];
		const size_t base = i * 4;
		// R: Biome 离散索引 (0..5) 编码为 0, 50, 100, 150, 200, 250
		dst[base + 0] = static_cast<uint8_t>(static_cast<uint32_t>(t.biome) * 50u);
		// G: 煞气焦土混合权重 [0..255]
		const float scorch = std::clamp((t.blight - 18.0f) / 62.0f, 0.0f, 1.0f);
		dst[base + 1] = static_cast<uint8_t>(scorch * 255.0f);
		// B: 湿度 [0..255]
		dst[base + 2] = static_cast<uint8_t>(std::clamp(t.moisture, 0.0f, 1.0f) * 255.0f);
		// A: 海拔 [0..255]
		dst[base + 3] = static_cast<uint8_t>(std::clamp(t.elevation, 0.0f, 1.0f) * 255.0f);
	}
	return m_pcg_control_buf;
}

PackedByteArray WorldBridge::get_pcg_overlay_bytes(int p_mode) {
	if (p_mode < 0 || p_mode > 4) {
		ERR_FAIL_V_MSG(PackedByteArray{}, "pcg overlay mode out of range.");
	}
	const auto tiles = m_sim.map().tiles();
	const int64_t needed = static_cast<int64_t>(tiles.size()) * 4;
	if (m_pcg_overlay_buf.size() != needed) {
		m_pcg_overlay_buf.resize(needed);
	}
	uint8_t* dst = m_pcg_overlay_buf.ptrw();
	const auto to_u8 = [](float v) noexcept {
		return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f));
	};

	for (size_t i = 0; i < tiles.size(); ++i) {
		const core::map::MapTile& t = tiles[i];
		uint8_t r = 0;
		uint8_t g = 0;
		uint8_t b = 0;
		uint8_t a = 0;

		if (t.biome != core::map::Biome::Water) {
			if (p_mode == 1) {
				// 灵气
				r = 36;
				g = 225;
				b = 195;
				a = to_u8(t.qi * 2.15f);
			} else if (p_mode == 2) {
				// 煞气
				r = 215;
				g = 38;
				b = 148;
				a = to_u8(t.blight * 2.35f);
			} else if (p_mode == 3) {
				// 草类食物储量
				r = 128;
				g = 232;
				b = 58;
				a = to_u8(t.herb_food * 2.25f);
			} else if (p_mode == 4) {
				// 肉类食物储量
				r = 235;
				g = 142;
				b = 46;
				a = to_u8(t.meat_food * 2.25f);
			} else {
				// 综合视图：青绿灵气 + 暗紫红煞气 + 金黄富食
				r = to_u8(t.blight * 2.2f + t.meat_food * 0.8f);
				g = to_u8(t.qi * 1.5f + t.herb_food * 1.1f);
				b = to_u8(t.qi * 1.4f + t.blight * 1.7f);
				a = to_u8(std::min(170.0f, std::max(t.blight * 1.7f, std::max(t.qi - 35.0f, 0.0f) * 1.25f)));
			}
		}

		const size_t base = i * 4;
		dst[base + 0] = r;
		dst[base + 1] = g;
		dst[base + 2] = b;
		dst[base + 3] = a;
	}
	return m_pcg_overlay_buf;
}

PackedFloat32Array WorldBridge::get_pcg_prop_instances() {
	const auto props = m_sim.map().props();
	m_pcg_prop_buf.resize(static_cast<int64_t>(props.size()) * 6);
	float* dst = m_pcg_prop_buf.ptrw();
	for (size_t i = 0; i < props.size(); ++i) {
		const core::map::MapPropInstance& p = props[i];
		const size_t base = i * 6;
		dst[base + 0] = p.world_x;
		dst[base + 1] = p.world_y;
		dst[base + 2] = p.scale;
		dst[base + 3] = static_cast<float>(p.kind);
		dst[base + 4] = p.flip_x ? 1.0f : 0.0f;
		dst[base + 5] = 1.0f;
	}
	return m_pcg_prop_buf;
}

Dictionary WorldBridge::get_pcg_tile_info(int p_tx, int p_ty) const {
	Dictionary d;
	const auto& pcg_map = m_sim.map();
	const uint32_t w = pcg_map.width();
	const uint32_t h = pcg_map.height();
	if (p_tx < 0 || p_ty < 0 || static_cast<uint32_t>(p_tx) >= w || static_cast<uint32_t>(p_ty) >= h) {
		d["valid"] = false;
		return d;
	}
	const core::map::MapTile& t = pcg_map.tiles()[static_cast<size_t>(p_ty) * w + static_cast<size_t>(p_tx)];
	d["valid"] = true;
	d["tx"] = p_tx;
	d["ty"] = p_ty;
	d["biome"] = static_cast<int64_t>(t.biome);
	d["biome_name"] = sv_to_utf8(core::map::MapWorld::biome_name(t.biome));
	d["settlement"] = static_cast<int64_t>(t.settlement);
	d["settlement_name"] = sv_to_utf8(core::map::MapWorld::settlement_name(t.settlement));
	d["herb_food"] = static_cast<double>(t.herb_food);
	d["meat_food"] = static_cast<double>(t.meat_food);
	d["qi"] = static_cast<double>(t.qi);
	d["blight"] = static_cast<double>(t.blight);
	d["moisture"] = static_cast<double>(t.moisture);
	d["elevation"] = static_cast<double>(t.elevation);
	d["has_spirit_vein"] = (t.surface_flags & core::map::SurfaceFlag::SPIRIT_VEIN) != 0u;
	d["has_blight_rift"] = (t.surface_flags & core::map::SurfaceFlag::BLIGHT_RIFT) != 0u;
	d["succession_progress"] = static_cast<double>(t.succession_progress);
	d["settlement_decay"] = static_cast<double>(t.settlement_decay);
	return d;
}

Dictionary WorldBridge::get_pcg_summary() const {
	const auto& pcg_map = m_sim.map();
	const core::map::MapSummaryStats st = pcg_map.summary_stats();
	Dictionary d;
	d["width"] = static_cast<int64_t>(st.width);
	d["height"] = static_cast<int64_t>(st.height);
	d["water_tiles"] = static_cast<int64_t>(st.water_tiles);
	d["wasteland_tiles"] = static_cast<int64_t>(st.wasteland_tiles);
	d["plains_tiles"] = static_cast<int64_t>(st.plains_tiles);
	d["lush_tiles"] = static_cast<int64_t>(st.lush_tiles);
	d["forest_tiles"] = static_cast<int64_t>(st.forest_tiles);
	d["mountain_tiles"] = static_cast<int64_t>(st.mountain_tiles);
	d["active_settlements"] = static_cast<int64_t>(st.active_settlements);
	d["ruined_settlements"] = static_cast<int64_t>(st.ruined_settlements);
	d["spirit_veins"] = static_cast<int64_t>(st.spirit_veins);
	d["blight_rifts"] = static_cast<int64_t>(st.blight_rifts);
	d["total_herb_food"] = st.total_herb_food;
	d["total_meat_food"] = st.total_meat_food;
	d["year"] = static_cast<int64_t>(pcg_map.year());
	return d;
}

Array WorldBridge::pop_pcg_change_logs() {
	const auto logs = m_sim.map().pop_change_logs();
	Array arr;
	for (const core::map::MapChangeRecord& r : logs) {
		// 仅向《大荒纪事》推送显著事件（聚落兴衰/风化、天道、灾异），避免海量边界微调刷屏
		if (r.reason == core::map::MapChangeReason::NaturalSuccession
			|| r.reason == core::map::MapChangeReason::ActivityPressure) {
			continue;
		}
		Dictionary d;
		d["year"] = static_cast<int64_t>(r.year);
		d["type"] = change_log_type(r.reason);
		d["is_major"] = change_log_is_major(r.reason);
		d["level"] = change_log_is_major(r.reason) ? 1 : 0;
		d["tile_x"] = static_cast<int64_t>(r.x);
		d["tile_y"] = static_cast<int64_t>(r.y);
		const String pos = String("(") + String::num_int64(r.x) + String(",") + String::num_int64(r.y) + String(")");
		String msg = String::utf8("【大荒 ") + String::num_int64(r.year) + String::utf8(" 年】")
			+ pos + String::utf8(" ") + sv_to_utf8(core::map::MapWorld::change_reason_name(r.reason)) + String::utf8("：");
		if (r.old_settlement != r.new_settlement) {
			msg += sv_to_utf8(core::map::MapWorld::settlement_name(r.old_settlement))
				+ String::utf8(" → ") + sv_to_utf8(core::map::MapWorld::settlement_name(r.new_settlement));
		} else {
			msg += sv_to_utf8(core::map::MapWorld::biome_name(r.old_biome))
				+ String::utf8(" → ") + sv_to_utf8(core::map::MapWorld::biome_name(r.new_biome));
		}
		d["text"] = msg;
		arr.append(d);
	}
	return arr;
}

bool WorldBridge::pcg_place_settlement(int p_tx, int p_ty, bool p_large) {
	const auto res = m_sim.map().place_settlement(p_tx, p_ty, p_large);
	if (!res) {
		m_last_error = map_error_text(res.error());
		return false;
	}
	return true;
}

bool WorldBridge::pcg_ruin_settlement(int p_tx, int p_ty) {
	const auto res = m_sim.map().mark_settlement_extinct(p_tx, p_ty);
	if (!res) {
		m_last_error = map_error_text(res.error());
		return false;
	}
	return true;
}

bool WorldBridge::pcg_apply_activity(int p_kind, int p_tx, int p_ty, double p_radius, double p_intensity) {
	if (p_kind < 0 || p_kind > 3) {
		m_last_error = String::utf8("未知的人兽活动类型");
		ERR_FAIL_V_MSG(false, "activity kind out of range.");
	}
	if (!std::isfinite(p_radius) || p_radius <= 0.0 || p_radius > 24.0) {
		m_last_error = String::utf8("活动影响半径非法（0–24）");
		ERR_FAIL_V_MSG(false, "activity radius out of range.");
	}
	if (!std::isfinite(p_intensity)) {
		m_last_error = String::utf8("活动强度非法");
		ERR_FAIL_V_MSG(false, "activity intensity is not finite.");
	}
	const auto res = m_sim.map().apply_activity_pressure(
		static_cast<core::map::ActivityKind>(p_kind),
		p_tx,
		p_ty,
		static_cast<float>(p_radius),
		static_cast<float>(p_intensity)
	);
	if (!res) {
		m_last_error = map_error_text(res.error());
		return false;
	}
	return true;
}

bool WorldBridge::pcg_cast_divine(int p_power_id, int p_tx, int p_ty) {
	if (p_power_id < 0 || p_power_id > 1) {
		m_last_error = String::utf8("未知的地图权柄");
		ERR_FAIL_V_MSG(false, "divine power out of range.");
	}
	const auto res = m_sim.map().apply_divine_intervention(
		static_cast<core::map::DivineMapPower>(p_power_id),
		p_tx,
		p_ty
	);
	if (!res) {
		m_last_error = map_error_text(res.error());
		return false;
	}
	return true;
}

bool WorldBridge::pcg_trigger_calamity(int p_calamity_kind, int p_tx, int p_ty, double p_radius) {
	if (p_calamity_kind < 0 || p_calamity_kind > 3) {
		m_last_error = String::utf8("未知的灾异类型");
		ERR_FAIL_V_MSG(false, "calamity kind out of range.");
	}
	if (!std::isfinite(p_radius) || p_radius <= 0.0) {
		m_last_error = String::utf8("灾异半径非法");
		ERR_FAIL_V_MSG(false, "calamity radius out of range.");
	}
	const auto res = m_sim.trigger_calamity_at(
		static_cast<core::map::MapCalamityKind>(p_calamity_kind),
		p_tx,
		p_ty,
		static_cast<float>(p_radius)
	);
	if (!res) {
		m_last_error = sim_error_text(res.error());
		return false;
	}
	return true;
}

} // namespace godot
