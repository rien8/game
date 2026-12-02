#include "world_bridge.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string_view>
#include <vector>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/variant.hpp>

#include "bind_common.h"

#include "data/defs_common.h"
#include "data/tech_defs.h"
#include "data/building_defs.h"
#include "data/forge_defs.h"
#include "data/item_defs.h"
#include "data/species_defs.h"
#include "heaven/heaven_types.h"
#include "sim/commands.h"
#include "tribe/research.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"
#include "tribe/vanguard.h"

namespace dahuang {
namespace {

using core::sim::CmdError;
using core::sim::Command;

// --- 小工具 -----------------------------------------------------------------

[[nodiscard]] uint32_t popcount64(uint64_t p_value) noexcept {
	uint32_t count = 0;
	for (uint64_t bits = p_value; bits != 0; bits &= bits - 1) {
		++count;
	}
	return count;
}

// 预分配 Packed*Array；resize 失败（引擎侧 OOM）返回 false，由调用方降级。
template <typename PackedArray>
[[nodiscard]] bool prepare_packed(PackedArray &r_array, std::size_t p_count) {
	const int64_t result = r_array.resize(static_cast<int64_t>(p_count));
	return result == 0 && static_cast<std::size_t>(r_array.size()) == p_count;
}

[[nodiscard]] godot::PackedInt32Array pack_int32(const std::vector<int32_t> &p_values) {
	godot::PackedInt32Array packed;
	if (p_values.empty() || !prepare_packed(packed, p_values.size())) {
		return packed;
	}
	int32_t *data = packed.ptrw();
	for (std::size_t index = 0; index < p_values.size(); ++index) {
		data[index] = p_values[index];
	}
	return packed;
}

[[nodiscard]] bool to_int32(int64_t p_value, int32_t &r_value) noexcept {
	if (p_value < -0x80000000ll || p_value > 0x7FFFFFFFll) {
		return false;
	}
	r_value = static_cast<int32_t>(p_value);
	return true;
}

// target_x / target_y → TilePos（大地图方格坐标，越界由核心返回 InvalidTarget）。
[[nodiscard]] bool read_tile_pos(const godot::Dictionary &p_params, core::TilePos &r_pos) {
	int64_t x = 0;
	int64_t y = 0;
	if (!bind::read_int(p_params, "target_x", x) || !bind::read_int(p_params, "target_y", y)) {
		return false;
	}
	int32_t tile_x = 0;
	int32_t tile_y = 0;
	if (!to_int32(x, tile_x) || !to_int32(y, tile_y)) {
		return false;
	}
	r_pos = core::TilePos{.x = tile_x, .y = tile_y};
	return true;
}

// human_ids + 可选 member_count（默认取数组长度）→ 1..5 人成员表。
[[nodiscard]] bool read_party_members(
	const godot::Dictionary &p_params,
	std::array<core::HumanId, core::tribe::VANGUARD_MEMBER_SLOTS> &r_members,
	uint8_t &r_count
) {
	std::vector<int32_t> ids;
	if (!bind::read_int_array(p_params, "human_ids", ids)) {
		return false;
	}
	if (ids.empty() || ids.size() > core::tribe::VANGUARD_MEMBER_SLOTS) {
		return false;
	}
	int64_t count = 0;
	if (!bind::read_int_or(p_params, "member_count", static_cast<int64_t>(ids.size()), count)) {
		return false;
	}
	constexpr int64_t CAPACITY = static_cast<int64_t>(core::tribe::VANGUARD_MEMBER_SLOTS);
	if (count <= 0 || count > CAPACITY || static_cast<std::size_t>(count) > ids.size()) {
		return false;
	}
	for (int64_t index = 0; index < count; ++index) {
		const int32_t raw = ids[static_cast<std::size_t>(index)];
		if (raw <= 0) {
			return false;
		}
		r_members[static_cast<std::size_t>(index)] =
			core::HumanId::from(static_cast<uint32_t>(raw));
	}
	r_count = static_cast<uint8_t>(count);
	return true;
}

// beast_ids 取第一条作为围猎目标（P3.1 契约：单目标）。
[[nodiscard]] bool read_beast_target(const godot::Dictionary &p_params, core::BeastId &r_beast) {
	std::vector<int32_t> ids;
	if (!bind::read_int_array(p_params, "beast_ids", ids)) {
		return false;
	}
	if (ids.empty() || ids.front() <= 0) {
		return false;
	}
	r_beast = core::BeastId::from(static_cast<uint32_t>(ids.front()));
	return true;
}

// 天罚没有独立的 phase 枚举，桥接层用三态表达（P4 画劫云用）：
//   0 = 劫云预警（elapsed < warn_ticks，尚未落雷）
//   1 = 落雷中（预警结束，仍有雷数未结算）
//   2 = 已结算（resolved；succeeded 见 events() 的 TribulationResolved）
[[nodiscard]] int32_t tribulation_phase(const core::heaven::Tribulation &p_tribulation) noexcept {
	if (p_tribulation.resolved) {
		return 2;
	}
	return p_tribulation.elapsed >= p_tribulation.warn_ticks ? 1 : 0;
}

// ---------------------------------------------------------------------------
// P4.3 目录表（catalogs）：GDScript 侧的中文名表，下标即核心枚举值。
//
// 唯一真相源是 core/include/data/*.h 的 constexpr 表；这里只补「枚举 → 中文名」
// 与扁平字段，绝不复制数值。改核心数据表后无需同步改绑定的数值，只要枚举顺序不变。
// ---------------------------------------------------------------------------

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::ResourceKind::Count)>
	RESOURCE_NAMES = {"粮", "木", "石", "矿", "灵石", "兽材"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::DevFocus::Count)>
	DEV_FOCUS_NAMES = {"农耕", "工匠", "战技", "巫祝", "拓荒"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::tribe::LaborChannel::Count)>
	LABOR_CHANNEL_NAMES = {"采集", "生产", "科研", "守卫", "狩猎"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::tribe::GovernorMode::Count)>
	GOVERNOR_MODE_NAMES = {"直辖", "委任总督"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::tribe::GovernorOrder::Count)>
	GOVERNOR_ORDER_NAMES = {"均衡发展", "全力产粮", "专注采矿", "全力防守", "经营拓荒"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::TechBranch::Count)>
	TECH_BRANCH_NAMES = {"百工冶炼", "神农百草", "巫祝图腾", "城防开拓"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::Era::Count)>
	ERA_NAMES = {"蒙昧纪", "薪火纪", "戮妖纪", "神话纪"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::BeastTier::Count)>
	BEAST_TIER_NAMES = {"祥兽", "凶兽", "妖王", "太古灾厄"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::Domain::Count)>
	DOMAIN_NAMES = {"沃野平原", "苍莽山林", "天堑大泽", "先天灵脉", "荒原瘴渊"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::LootKind::Count)>
	LOOT_KIND_NAMES = {"骨", "角", "鳞", "羽", "筋", "血", "核"};

inline constexpr std::array<std::string_view, static_cast<std::size_t>(core::data::ItemKind::Count)>
	ITEM_KIND_NAMES = {"兽材", "草药", "口粮", "药剂", "天材地宝", "战利品", "锻造材料"};

// 有界枚举 → 名字（越界返回空串，不抛不越界）。
template <typename Enum, std::size_t N>
[[nodiscard]] std::string_view name_of(const std::array<std::string_view, N> &p_names, Enum p_value) noexcept {
	const std::size_t index = static_cast<std::size_t>(p_value);
	return index < p_names.size() ? p_names[index] : std::string_view{};
}

template <std::size_t N>
[[nodiscard]] godot::Array to_string_array(const std::array<std::string_view, N> &p_names) {
	godot::Array result;
	if (result.resize(static_cast<int64_t>(N)) != 0) {
		return godot::Array{};
	}
	for (std::size_t index = 0; index < N; ++index) {
		result[static_cast<int64_t>(index)] = bind::to_godot_string(p_names[index]);
	}
	return result;
}

// 数组元素写入失败（引擎侧 OOM）时统一返回空 Dictionary，调用方降级。

[[nodiscard]] godot::Dictionary build_catalogs() {
	godot::Dictionary result{};

	// --- 建筑（21 座）------------------------------------------------------
	{
		constexpr std::size_t count = core::data::BUILDING_DEFS.size();
		godot::Array buildings;
		if (buildings.resize(static_cast<int64_t>(count)) != 0) {
			return godot::Dictionary{};
		}
		for (std::size_t index = 0; index < count; ++index) {
			const core::data::BuildingDef &def = core::data::BUILDING_DEFS[index];
			godot::Dictionary item{};
			item["id"] = static_cast<int64_t>(index);
			item["name"] = bind::to_godot_string(def.name);
			item["tier"] = static_cast<int64_t>(def.tier);
			item["cost_grain"] = static_cast<int64_t>(def.cost_grain);
			item["cost_wood"] = static_cast<int64_t>(def.cost_wood);
			item["cost_stone"] = static_cast<int64_t>(def.cost_stone);
			item["cost_ore"] = static_cast<int64_t>(def.cost_ore);
			item["cost_total"] = static_cast<int64_t>(def.cost_grain) +
								 static_cast<int64_t>(def.cost_wood) +
								 static_cast<int64_t>(def.cost_stone) +
								 static_cast<int64_t>(def.cost_ore);
			item["build_days"] = static_cast<int64_t>(def.build_days);
			item["worker_slots"] = static_cast<int64_t>(def.worker_slots);
			item["housing"] = static_cast<int64_t>(def.housing);
			item["grain_per_day"] = static_cast<int64_t>(def.grain_per_day);
			item["wood_per_day"] = static_cast<int64_t>(def.wood_per_day);
			item["stone_per_day"] = static_cast<int64_t>(def.stone_per_day);
			item["ore_per_day"] = static_cast<int64_t>(def.ore_per_day);
			item["spirit_per_day"] = static_cast<int64_t>(def.spirit_per_day);
			item["prestige_per_day"] = static_cast<int64_t>(def.prestige_per_day);
			item["territory_bonus"] = static_cast<int64_t>(def.territory_bonus);
			item["is_core"] = def.is_settlement_core;
			item["note"] = bind::to_godot_string(def.note);
			buildings[static_cast<int64_t>(index)] = item;
		}
		result["buildings"] = buildings;
	}

	// --- 科技（18 项）------------------------------------------------------
	{
		constexpr std::size_t count = core::data::TECH_DEFS.size();
		godot::Array techs;
		if (techs.resize(static_cast<int64_t>(count)) != 0) {
			return godot::Dictionary{};
		}
		for (std::size_t index = 0; index < count; ++index) {
			const core::data::TechDef &def = core::data::TECH_DEFS[index];
			godot::Dictionary item{};
			item["id"] = static_cast<int64_t>(index);
			item["name"] = bind::to_godot_string(def.name);
			item["branch"] = static_cast<int64_t>(def.branch);
			item["branch_name"] = bind::to_godot_string(name_of(TECH_BRANCH_NAMES, def.branch));
			item["era"] = static_cast<int64_t>(def.era);
			item["era_name"] = bind::to_godot_string(name_of(ERA_NAMES, def.era));
			item["cost"] = static_cast<int64_t>(def.cost);
			item["prereq_mask"] = static_cast<int64_t>(def.prereq_mask);
			godot::PackedInt32Array prereqs;
			std::array<int32_t, static_cast<std::size_t>(core::data::Tech::Count)> prereq_ids{};
			std::size_t prereq_count = 0;
			for (std::size_t bit = 0; bit < static_cast<std::size_t>(core::data::Tech::Count); ++bit) {
				if ((def.prereq_mask & core::data::bit_of(bit)) != 0u) {
					prereq_ids[prereq_count] = static_cast<int32_t>(bit);
					++prereq_count;
				}
			}
			if (prereq_count > 0 && prepare_packed(prereqs, prereq_count)) {
				int32_t *data = prereqs.ptrw();
				for (std::size_t slot = 0; slot < prereq_count; ++slot) {
					data[slot] = prereq_ids[slot];
				}
			}
			item["prereqs"] = prereqs;
			item["effect"] = bind::to_godot_string(def.effect);
			techs[static_cast<int64_t>(index)] = item;
		}
		result["techs"] = techs;
	}

	// --- 异兽（24 种）------------------------------------------------------
	{
		constexpr std::size_t count = core::data::SPECIES_DEFS.size();
		godot::Array species;
		if (species.resize(static_cast<int64_t>(count)) != 0) {
			return godot::Dictionary{};
		}
		for (std::size_t index = 0; index < count; ++index) {
			const core::data::SpeciesDef &def = core::data::SPECIES_DEFS[index];
			godot::Dictionary item{};
			item["id"] = static_cast<int64_t>(index);
			item["name"] = bind::to_godot_string(def.name);
			item["tier"] = static_cast<int64_t>(def.tier);
			item["tier_name"] = bind::to_godot_string(name_of(BEAST_TIER_NAMES, def.tier));
			item["body_size"] = static_cast<int64_t>(def.body_size);
			item["habitat_mask"] = static_cast<int64_t>(def.habitat_mask);
			item["habitat"] = bind::to_godot_string(def.habitat_text);
			item["base_str"] = static_cast<int64_t>(def.base_str);
			item["base_con"] = static_cast<int64_t>(def.base_con);
			item["base_agi"] = static_cast<int64_t>(def.base_agi);
			item["base_spi"] = static_cast<int64_t>(def.base_spi);
			item["max_population"] = static_cast<int64_t>(def.max_population);
			item["lifespan_years"] = static_cast<int64_t>(def.lifespan_years);
			item["aggression"] = static_cast<int64_t>(def.aggression);
			item["evolve_threshold"] = static_cast<int64_t>(def.evolve_threshold);
			item["primary_loot"] = static_cast<int64_t>(def.primary_loot);
			item["primary_loot_name"] = bind::to_godot_string(name_of(LOOT_KIND_NAMES, def.primary_loot));
			item["loot_amount"] = static_cast<int64_t>(def.loot_amount);
			item["signature"] = bind::to_godot_string(def.signature);
			item["evolve_note"] = bind::to_godot_string(def.evolve_note);
			item["loot_note"] = bind::to_godot_string(def.loot_note);
			godot::PackedInt32Array domains;
			std::array<int32_t, static_cast<std::size_t>(core::data::Domain::Count)> domain_ids{};
			std::size_t domain_count = 0;
			for (std::size_t domain = 0; domain < static_cast<std::size_t>(core::data::Domain::Count); ++domain) {
				if ((def.habitat_mask & core::data::habitat_bit(static_cast<core::data::Domain>(domain))) != 0u) {
					domain_ids[domain_count] = static_cast<int32_t>(domain);
					++domain_count;
				}
			}
			if (domain_count > 0 && prepare_packed(domains, domain_count)) {
				int32_t *data = domains.ptrw();
				for (std::size_t slot = 0; slot < domain_count; ++slot) {
					data[slot] = domain_ids[slot];
				}
			}
			item["domains"] = domains;
			species[static_cast<int64_t>(index)] = item;
		}
		result["species"] = species;
	}

	// --- 锻造配方（12 条）--------------------------------------------------
	{
		constexpr std::size_t count = core::data::FORGE_RECIPES.size();
		godot::Array recipes;
		if (recipes.resize(static_cast<int64_t>(count)) != 0) {
			return godot::Dictionary{};
		}
		for (std::size_t index = 0; index < count; ++index) {
			const core::data::ForgeRecipe &recipe = core::data::FORGE_RECIPES[index];
			const core::data::ItemDef &output = core::data::item_def(recipe.output);
			const core::data::BuildingDef &building = core::data::building_def(recipe.required_building);
			const core::data::TechDef &tech = core::data::tech_def(recipe.required_tech);
			godot::Dictionary item{};
			item["id"] = static_cast<int64_t>(index);
			item["output"] = static_cast<int64_t>(recipe.output);
			item["output_name"] = bind::to_godot_string(output.name);
			item["output_kind"] = static_cast<int64_t>(output.kind);
			item["input_kind"] = static_cast<int64_t>(recipe.input_kind);
			item["input_kind_name"] = bind::to_godot_string(name_of(ITEM_KIND_NAMES, recipe.input_kind));
			item["input_amount"] = static_cast<int64_t>(recipe.input_amount);
			item["extra_input_kind"] = static_cast<int64_t>(recipe.extra_input_kind);
			item["extra_input_kind_name"] = bind::to_godot_string(name_of(ITEM_KIND_NAMES, recipe.extra_input_kind));
			item["extra_amount"] = static_cast<int64_t>(recipe.extra_amount);
			item["required_building"] = static_cast<int64_t>(recipe.required_building);
			item["required_building_name"] = bind::to_godot_string(building.name);
			item["labor_days"] = static_cast<int64_t>(recipe.labor_days);
			item["required_tech"] = static_cast<int64_t>(recipe.required_tech);
			item["required_tech_name"] = bind::to_godot_string(tech.name);
			recipes[static_cast<int64_t>(index)] = item;
		}
		result["forge_recipes"] = recipes;
	}

	// --- 兽纹（10 条）------------------------------------------------------
	{
		constexpr std::size_t count = core::data::BEAST_PATTERNS.size();
		godot::Array patterns;
		if (patterns.resize(static_cast<int64_t>(count)) != 0) {
			return godot::Dictionary{};
		}
		for (std::size_t index = 0; index < count; ++index) {
			const core::data::BeastPattern &pattern = core::data::BEAST_PATTERNS[index];
			godot::Dictionary item{};
			item["id"] = static_cast<int64_t>(index);
			item["species"] = static_cast<int64_t>(pattern.species);
			item["species_name"] = bind::to_godot_string(core::data::species_def(pattern.species).name);
			item["granted_skill"] = static_cast<int64_t>(pattern.granted_skill);
			item["required_tier"] = static_cast<int64_t>(pattern.required_tier);
			patterns[static_cast<int64_t>(index)] = item;
		}
		result["beast_patterns"] = patterns;
	}

	// --- 纯名字表（下标 = 枚举值）------------------------------------------
	result["resources"] = to_string_array(RESOURCE_NAMES);
	result["foci"] = to_string_array(DEV_FOCUS_NAMES);
	result["labor_channels"] = to_string_array(LABOR_CHANNEL_NAMES);
	result["governor_modes"] = to_string_array(GOVERNOR_MODE_NAMES);
	result["governor_orders"] = to_string_array(GOVERNOR_ORDER_NAMES);
	result["tech_branches"] = to_string_array(TECH_BRANCH_NAMES);
	result["eras"] = to_string_array(ERA_NAMES);
	result["beast_tiers"] = to_string_array(BEAST_TIER_NAMES);
	result["domains"] = to_string_array(DOMAIN_NAMES);
	result["loot_kinds"] = to_string_array(LOOT_KIND_NAMES);
	result["item_kinds"] = to_string_array(ITEM_KIND_NAMES);
	result["data_version"] = static_cast<int64_t>(core::data::DATA_VERSION);
	return result;
}


[[nodiscard]] bool is_milestone_kind(core::sim::EventKind p_kind) noexcept {
	switch (p_kind) {
		case core::sim::EventKind::MilestoneFirstSpiritGather:
		case core::sim::EventKind::MilestoneFirstTribulationWarn:
		case core::sim::EventKind::MilestoneFirstBattleWin:
		case core::sim::EventKind::MilestoneFirstSubTribeBuilt:
			return true;
		default:
			return false;
	}
}

[[nodiscard]] std::string_view event_kind_name(core::sim::EventKind p_kind) noexcept {
	switch (p_kind) {
		case core::sim::EventKind::MilestoneFirstSpiritGather: return "MILESTONE_FIRST_SPIRIT_GATHER";
		case core::sim::EventKind::MilestoneFirstTribulationWarn: return "MILESTONE_FIRST_TRIBULATION_WARN";
		case core::sim::EventKind::MilestoneFirstBattleWin: return "MILESTONE_FIRST_BATTLE_WIN";
		case core::sim::EventKind::MilestoneFirstSubTribeBuilt: return "MILESTONE_FIRST_SUB_TRIBE_BUILT";
		default: return {};
	}
}

[[nodiscard]] godot::Dictionary event_to_dict(const core::sim::Event &p_event) {
	godot::Dictionary item{};
	item["kind"] = static_cast<int64_t>(p_event.kind);
	item["kind_name"] = bind::to_godot_string(event_kind_name(p_event.kind));
	item["tick"] = p_event.tick;
	item["primary_kind"] = static_cast<int64_t>(p_event.primary.kind);
	item["primary_index"] = static_cast<int64_t>(p_event.primary.index);
	item["pos_x"] = static_cast<int64_t>(p_event.pos.x);
	item["pos_y"] = static_cast<int64_t>(p_event.pos.y);
	item["tribe"] = static_cast<int64_t>(p_event.tribe.raw());
	item["settlement"] = static_cast<int64_t>(p_event.settlement.raw());
	item["value"] = static_cast<int64_t>(p_event.value);
	item["aux"] = static_cast<int64_t>(p_event.aux);
	return item;
}

} // namespace

// ---------------------------------------------------------------------------
// 建世界 / 推进
// ---------------------------------------------------------------------------

bool DahuangWorld::create(
	int64_t p_seed,
	int64_t p_domain,
	int64_t p_scale,
	int64_t p_difficulty,
	bool p_tutorial_safe_start
) {
	clear_error();
	return guarded(false, [&]() -> bool {
		m_world.reset();
		m_events.clear();
		m_event_queue.clear();

		if (p_domain < -1 || p_domain >= static_cast<int64_t>(core::data::Domain::Count)) {
			set_error(bind::to_godot_string("create: domain must be -1 (random) or 0..4"));
			return false;
		}
		if (p_scale < 0 || p_scale >= static_cast<int64_t>(core::data::Scale::Count)) {
			set_error(bind::to_godot_string("create: scale must be 0..3"));
			return false;
		}
		if (p_difficulty < 0 || p_difficulty >= static_cast<int64_t>(core::data::Difficulty::Count)) {
			set_error(bind::to_godot_string("create: difficulty must be 0..2"));
			return false;
		}

		core::sim::StartConfig config{};
		config.seed = static_cast<uint64_t>(p_seed);
		config.scale = static_cast<core::data::Scale>(p_scale);
		config.difficulty = static_cast<core::data::Difficulty>(p_difficulty);
		if (p_domain < 0) {
			config.random_domain = true;
			config.domain = core::data::Domain::FertilePlains;
		} else {
			config.domain = static_cast<core::data::Domain>(p_domain);
		}
		// 开局人口取档位上界（与 sim_cli/leader_bot 口径一致），保证 seed 固定的
		// headless 冒烟一定能看到 humans > 0。
		config.population = core::data::scale_def(config.scale).pop_max;
		config.tutorial_safe_start = p_tutorial_safe_start;

		return create_world(config, "create");
	});
}

// Q36：人口 + 天命气运消费项的建世界重载。参数域校验与 create() 保持一致；
// 消费项数组的元素是 core::data::FatePurchase 类别（核心没有独立的
// FateSpendKind 枚举，见报告说明），每项取该类别下第一条 FATE_OPTION_DEFS 选项。
bool DahuangWorld::create_with_setup(
	int64_t p_seed,
	int64_t p_domain,
	int64_t p_scale,
	int64_t p_difficulty,
	int64_t p_population,
	godot::PackedInt32Array p_fate_spend_kinds,
	bool p_tutorial_safe_start
) {
	clear_error();
	return guarded(false, [&]() -> bool {
		m_world.reset();
		m_events.clear();
		m_event_queue.clear();

		if (p_domain < -1 || p_domain >= static_cast<int64_t>(core::data::Domain::Count)) {
			set_error(bind::to_godot_string(
				"create_with_setup: domain must be -1 (random) or 0..4"
			));
			return false;
		}
		if (p_scale < 0 || p_scale >= static_cast<int64_t>(core::data::Scale::Count)) {
			set_error(bind::to_godot_string("create_with_setup: scale must be 0..3"));
			return false;
		}
		if (p_difficulty < 0 || p_difficulty >= static_cast<int64_t>(core::data::Difficulty::Count)) {
			set_error(bind::to_godot_string("create_with_setup: difficulty must be 0..2"));
			return false;
		}

		const int64_t spend_count = p_fate_spend_kinds.size();
		if (spend_count < 0 || spend_count > static_cast<int64_t>(core::sim::MAX_FATE_SPENDS)) {
			set_error(bind::to_godot_string("create_with_setup: too many fate spend kinds"));
			return false;
		}

		core::sim::StartConfig config{};
		config.seed = static_cast<uint64_t>(p_seed);
		config.scale = static_cast<core::data::Scale>(p_scale);
		config.difficulty = static_cast<core::data::Difficulty>(p_difficulty);
		if (p_domain < 0) {
			config.random_domain = true;
			config.domain = core::data::Domain::FertilePlains;
		} else {
			config.domain = static_cast<core::data::Domain>(p_domain);
		}

		const core::data::ScaleDef &scale = core::data::scale_def(config.scale);
		if (p_population <= 0) {
			config.population = scale.pop_max;
		} else {
			const int64_t clamped = std::clamp<int64_t>(
				p_population,
				static_cast<int64_t>(scale.pop_min),
				static_cast<int64_t>(scale.pop_max)
			);
			config.population = static_cast<uint16_t>(clamped);
		}

		for (int64_t index = 0; index < spend_count; ++index) {
			const int32_t kind = p_fate_spend_kinds[index];
			if (kind < 0 || kind >= static_cast<int32_t>(core::data::FatePurchase::Count)) {
				set_error(bind::to_godot_string(
					"create_with_setup: fate spend kind must be 0..2 (FatePurchase)"
				));
				return false;
			}
			const auto category = static_cast<core::data::FatePurchase>(kind);
			bool found = false;
			for (std::size_t option = 0; option < core::data::FATE_OPTION_DEFS.size(); ++option) {
				if (core::data::FATE_OPTION_DEFS[option].category != category) {
					continue;
				}
				config.fate_spends[static_cast<std::size_t>(index)] = core::sim::FateSpend{
					.category = category,
					.option_index = static_cast<uint8_t>(option),
				};
				found = true;
				break;
			}
			if (!found) {
				set_error(bind::to_godot_string(
					"create_with_setup: no fate option for the requested spend kind"
				));
				return false;
			}
		}
		config.fate_spend_count = static_cast<uint8_t>(spend_count);
		config.tutorial_safe_start = p_tutorial_safe_start;

		return create_world(config, "create_with_setup");
	});
}

// create()/create_with_setup() 共用实现：调用方已完成参数校验与旧世界清理。
bool DahuangWorld::create_world(core::sim::StartConfig p_config, std::string_view p_operation) {
	std::expected<core::sim::WorldSim, core::Error> created =
		core::sim::WorldSim::create(p_config);
	if (!created) {
		set_error(bind::error_text(p_operation, created.error()));
		return false;
	}
	m_world = std::make_unique<core::sim::WorldSim>(std::move(*created));
	return true;
}

int64_t DahuangWorld::step(int64_t p_days) {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		if (!m_world) {
			set_error(bind::to_godot_string("step: world not created"));
			return 0;
		}
		if (p_days <= 0) {
			return 0;
		}
		const int64_t max_days = static_cast<int64_t>(std::numeric_limits<uint32_t>::max());
		const int64_t days = p_days < max_days ? p_days : max_days;
		constexpr std::size_t QUEUE_CAP = 512;
		for (int64_t day = 0; day < days; ++day) {
			m_world->step(1u);
			const std::span<const core::sim::Event> day_events = m_world->events().events();
			for (const core::sim::Event &event : day_events) {
				if (m_event_queue.size() < QUEUE_CAP || is_milestone_kind(event.kind)) {
					m_event_queue.push_back(event);
				}
			}
			if (day + 1 == days) {
				m_events.assign(day_events.begin(), day_events.end());
			}
		}
		return days;
	});
}

// ---------------------------------------------------------------------------
// 只读访问
// ---------------------------------------------------------------------------

int64_t DahuangWorld::tick() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		return m_world ? static_cast<int64_t>(m_world->tick()) : 0;
	});
}

int64_t DahuangWorld::state_hash() const {
	clear_error();
	return guarded<int64_t>(0, [&]() -> int64_t {
		return m_world ? static_cast<int64_t>(m_world->state_hash()) : 0;
	});
}

godot::Dictionary DahuangWorld::stats() const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		if (!m_world) {
			set_error(bind::to_godot_string("stats: world not created"));
			return result;
		}
		const core::sim::WorldSim &world = *m_world;
		const core::sim::SimStats sim_stats = world.stats();

		// 玩家部落与聚落聚合（SimStats 只给全图存量，HUD 需要玩家口径）。
		core::TribeId player_id{};
		int64_t fate_points = 0;
		double player_faith = 0.0;
		for (const core::tribe::Tribe &tribe : world.tribes()) {
			if (tribe.is_player) {
				player_id = tribe.id;
				fate_points = static_cast<int64_t>(tribe.fate_points);
				player_faith = static_cast<double>(tribe.faith_pool);
				break;
			}
		}
		int64_t player_settlements = 0;
		int64_t player_population = 0;
		int64_t stone = 0;
		int64_t ore = 0;
		for (const core::tribe::Settlement &settlement : world.settlements()) {
			stone += static_cast<int64_t>(settlement.stock.get(core::data::ResourceKind::Stone));
			ore += static_cast<int64_t>(settlement.stock.get(core::data::ResourceKind::Ore));
			if (settlement.owner == player_id) {
				++player_settlements;
				player_population += static_cast<int64_t>(settlement.population);
			}
		}

		result["tick"] = static_cast<int64_t>(sim_stats.tick);
		result["humans"] = static_cast<int64_t>(sim_stats.humans);
		result["beasts"] = static_cast<int64_t>(sim_stats.beasts);
		result["settlements"] = static_cast<int64_t>(sim_stats.settlements);
		result["player_settlements"] = player_settlements;
		result["tribes"] = static_cast<int64_t>(sim_stats.tribes);
		result["tech_count"] = static_cast<int64_t>(popcount64(sim_stats.tech_mask_player));
		result["grain"] = sim_stats.grain_total;
		result["wood"] = sim_stats.wood_total;
		result["stone"] = stone;
		result["ore"] = ore;
		result["surges"] = static_cast<int64_t>(sim_stats.surges);
		result["tribulations"] = static_cast<int64_t>(sim_stats.tribulations);
		result["vanguards"] = static_cast<int64_t>(sim_stats.vanguards);
		result["player_population"] = player_population;
		result["fate_points"] = fate_points;
		result["year"] = static_cast<int64_t>(sim_stats.tick / core::world::TICKS_PER_YEAR) + 1;
		result["max_generation"] = static_cast<int64_t>(sim_stats.max_generation);
		result["faith_total"] = static_cast<double>(sim_stats.faith_total);
		result["faith_player"] = player_faith;
		// domain 用实际抽中的出生域（random_domain 时 != create 入参）。
		result["domain"] = static_cast<int64_t>(world.player_domain());
		result["difficulty"] = static_cast<int64_t>(world.start_config().difficulty);
		result["state_hash"] = static_cast<int64_t>(world.state_hash());
		return result;
	});
}

godot::Dictionary DahuangWorld::snapshot() const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		if (!m_world) {
			set_error(bind::to_godot_string("snapshot: world not created"));
			return result;
		}
		const core::sim::WorldSim &world = *m_world;
		const core::world::WorldMap &map = world.map();
		result["width"] = static_cast<int64_t>(map.width());
		result["height"] = static_cast<int64_t>(map.height());

		// --- 地图（行主序，一次遍历直接写 packed 缓冲） ---
		const std::span<const core::world::MapTile> tiles = map.tiles();
		const std::size_t tile_count = tiles.size();
		godot::PackedInt32Array terrain;
		godot::PackedInt32Array flags;
		godot::PackedFloat32Array qi;
		godot::PackedFloat32Array blight;
		if (!prepare_packed(terrain, tile_count) || !prepare_packed(flags, tile_count) ||
			!prepare_packed(qi, tile_count) || !prepare_packed(blight, tile_count)) {
			set_error(bind::to_godot_string("snapshot: failed to allocate map arrays"));
			return result;
		}
		int32_t *terrain_data = terrain.ptrw();
		int32_t *flag_data = flags.ptrw();
		float *qi_data = qi.ptrw();
		float *blight_data = blight.ptrw();
		for (std::size_t index = 0; index < tile_count; ++index) {
			const core::world::MapTile &tile = tiles[index];
			terrain_data[index] = static_cast<int32_t>(tile.biome);
			flag_data[index] = static_cast<int32_t>(tile.surface_flags);
			qi_data[index] = tile.qi;
			blight_data[index] = tile.blight;
		}
		result["terrain"] = terrain;
		result["flags"] = flags;
		result["qi"] = qi;
		result["blight"] = blight;

		// --- 个体（含死者；alive 字段区分，P4 渲染自行过滤） ---
		const std::span<const core::agent::Human> humans = world.humans();
		std::vector<int32_t> human_values;
		human_values.reserve(humans.size() * 5u);
		for (const core::agent::Human &human : humans) {
			human_values.push_back(static_cast<int32_t>(human.id.raw()));
			human_values.push_back(human.pos.x);
			human_values.push_back(human.pos.y);
			human_values.push_back(static_cast<int32_t>(human.settlement.raw()));
			human_values.push_back(human.alive ? 1 : 0);
		}
		result["humans"] = pack_int32(human_values);
		result["human_count"] = static_cast<int64_t>(humans.size());

		const std::span<const core::agent::Beast> beasts = world.beasts();
		std::vector<int32_t> beast_values;
		beast_values.reserve(beasts.size() * 7u);
		for (const core::agent::Beast &beast : beasts) {
			beast_values.push_back(static_cast<int32_t>(beast.id.raw()));
			beast_values.push_back(beast.pos.x);
			beast_values.push_back(beast.pos.y);
			beast_values.push_back(static_cast<int32_t>(beast.species));
			beast_values.push_back(static_cast<int32_t>(beast.hp));
			beast_values.push_back(static_cast<int32_t>(beast.hp_max));
			beast_values.push_back(beast.alive ? 1 : 0);
		}
		result["beasts"] = pack_int32(beast_values);
		result["beast_count"] = static_cast<int64_t>(beasts.size());

		// --- 聚落 ---
		const std::span<const core::tribe::Settlement> settlements = world.settlements();
		std::vector<int32_t> settlement_values;
		settlement_values.reserve(settlements.size() * 7u);
		for (const core::tribe::Settlement &settlement : settlements) {
			settlement_values.push_back(static_cast<int32_t>(settlement.id.raw()));
			settlement_values.push_back(static_cast<int32_t>(settlement.owner.raw()));
			settlement_values.push_back(settlement.center.x);
			settlement_values.push_back(settlement.center.y);
			settlement_values.push_back(static_cast<int32_t>(settlement.territory_radius));
			settlement_values.push_back(static_cast<int32_t>(settlement.population));
			settlement_values.push_back(settlement.is_capital ? 1 : 0);
		}
		result["settlements"] = pack_int32(settlement_values);
		result["settlement_count"] = static_cast<int64_t>(settlements.size());

		// --- 部落：tech_mask 拆 lo/hi；prestige 截断成整数（核心是 float，
		//     P3.1 契约数组是 int32，HUD 用整数威望已够，小数部分留给未来版本）。 ---
		const std::span<const core::tribe::Tribe> tribes = world.tribes();
		std::vector<int32_t> tribe_values;
		tribe_values.reserve(tribes.size() * 7u);
		for (const core::tribe::Tribe &tribe : tribes) {
			tribe_values.push_back(static_cast<int32_t>(tribe.id.raw()));
			tribe_values.push_back(static_cast<int32_t>(tribe.focus));
			tribe_values.push_back(std::bit_cast<int32_t>(static_cast<uint32_t>(tribe.tech_mask)));
			tribe_values.push_back(std::bit_cast<int32_t>(static_cast<uint32_t>(tribe.tech_mask >> 32)));
			tribe_values.push_back(static_cast<int32_t>(tribe.prestige));
			tribe_values.push_back(static_cast<int32_t>(tribe.fate_points));
			tribe_values.push_back(tribe.is_player ? 1 : 0);
		}
		result["tribes"] = pack_int32(tribe_values);
		result["tribe_count"] = static_cast<int64_t>(tribes.size());

		// --- 天道：聚灵点 / 天罚 ---
		const core::heaven::HeavenState &heaven = world.heaven();
		std::vector<int32_t> surge_values;
		surge_values.reserve(heaven.surges.size() * 5u);
		for (const core::heaven::QiSurge &surge : heaven.surges) {
			surge_values.push_back(static_cast<int32_t>(surge.id.raw()));
			surge_values.push_back(surge.center.x);
			surge_values.push_back(surge.center.y);
			surge_values.push_back(static_cast<int32_t>(surge.radius));
			surge_values.push_back(static_cast<int32_t>(surge.phase));
		}
		result["surges"] = pack_int32(surge_values);
		result["surge_count"] = static_cast<int64_t>(heaven.surges.size());

		std::vector<int32_t> tribulation_values;
		tribulation_values.reserve(heaven.tribulations.size() * 6u);
		for (const core::heaven::Tribulation &tribulation : heaven.tribulations) {
			tribulation_values.push_back(static_cast<int32_t>(tribulation.id.raw()));
			tribulation_values.push_back(static_cast<int32_t>(tribulation.target.kind));
			tribulation_values.push_back(static_cast<int32_t>(tribulation.target.index));
			tribulation_values.push_back(tribulation_phase(tribulation));
			tribulation_values.push_back(static_cast<int32_t>(tribulation.elapsed));
			tribulation_values.push_back(static_cast<int32_t>(tribulation.bolts_left));
		}
		result["tribulations"] = pack_int32(tribulation_values);
		result["tribulation_count"] = static_cast<int64_t>(heaven.tribulations.size());

		// --- 先遣队 ---
		const std::span<const core::tribe::Vanguard> vanguards = world.vanguards();
		std::vector<int32_t> vanguard_values;
		vanguard_values.reserve(vanguards.size() * 8u);
		for (const core::tribe::Vanguard &vanguard : vanguards) {
			vanguard_values.push_back(static_cast<int32_t>(vanguard.id.raw()));
			vanguard_values.push_back(vanguard.pos.x);
			vanguard_values.push_back(vanguard.pos.y);
			vanguard_values.push_back(static_cast<int32_t>(vanguard.member_count));
			vanguard_values.push_back(static_cast<int32_t>(vanguard.supplies_days));
			vanguard_values.push_back(vanguard.arrived ? 1 : 0);
			vanguard_values.push_back(vanguard.settled ? 1 : 0);
			vanguard_values.push_back(vanguard.alive ? 1 : 0);
		}
		result["vanguards"] = pack_int32(vanguard_values);
		result["vanguard_count"] = static_cast<int64_t>(vanguards.size());
		return result;
	});
}

// ---------------------------------------------------------------------------
// P4.3 只读目录 / 聚落详情（面板数据源）
// ---------------------------------------------------------------------------

godot::Dictionary DahuangWorld::catalogs() const {
	clear_error();
	return guarded(godot::Dictionary{}, []() -> godot::Dictionary { return build_catalogs(); });
}

godot::Dictionary DahuangWorld::settlement_detail(int64_t p_settlement_id) const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		if (!m_world) {
			set_error(bind::to_godot_string("settlement_detail: world not created"));
			return result;
		}
		if (p_settlement_id <= 0 || p_settlement_id > 0xFFFFFFFFll) {
			set_error(bind::to_godot_string("settlement_detail: settlement id must be a positive u32"));
			return result;
		}
		const core::SettlementId target = core::SettlementId::from(static_cast<uint32_t>(p_settlement_id));
		const core::sim::WorldSim &world = *m_world;
		const core::tribe::Settlement *settlement = nullptr;
		for (const core::tribe::Settlement &candidate : world.settlements()) {
			if (candidate.id == target) {
				settlement = &candidate;
				break;
			}
		}
		if (settlement == nullptr) {
			set_error(bind::to_godot_string("settlement_detail: settlement not found"));
			return result;
		}

		result["id"] = static_cast<int64_t>(settlement->id.raw());
		result["owner"] = static_cast<int64_t>(settlement->owner.raw());
		result["center_x"] = static_cast<int64_t>(settlement->center.x);
		result["center_y"] = static_cast<int64_t>(settlement->center.y);
		result["territory_radius"] = static_cast<int64_t>(settlement->territory_radius);
		result["population"] = static_cast<int64_t>(settlement->population);
		result["is_capital"] = settlement->is_capital;
		result["mode"] = static_cast<int64_t>(settlement->mode);
		result["mode_name"] = bind::to_godot_string(name_of(GOVERNOR_MODE_NAMES, settlement->mode));
		result["order"] = static_cast<int64_t>(settlement->governor_order);
		result["order_name"] = bind::to_godot_string(name_of(GOVERNOR_ORDER_NAMES, settlement->governor_order));
		result["settlement_prestige"] = static_cast<double>(settlement->prestige);
		result["crowd_blight"] = static_cast<double>(settlement->crowd_blight);

		// --- 库存（6 类战略资源）---
		godot::PackedInt32Array stock;
		if (!prepare_packed(stock, static_cast<std::size_t>(core::data::ResourceKind::Count))) {
			set_error(bind::to_godot_string("settlement_detail: failed to allocate stock"));
			return godot::Dictionary{};
		}
		{
			int32_t *stock_data = stock.ptrw();
			for (std::size_t index = 0; index < static_cast<std::size_t>(core::data::ResourceKind::Count); ++index) {
				stock_data[index] = settlement->stock.amounts[index];
			}
		}
		result["stock"] = stock;

		// --- 劳力配比（5 通道权重原值；UI 自行归一化显示百分比）---
		godot::PackedInt32Array labor;
		if (!prepare_packed(labor, core::tribe::LABOR_CHANNEL_COUNT)) {
			set_error(bind::to_godot_string("settlement_detail: failed to allocate labor"));
			return godot::Dictionary{};
		}
		{
			int32_t *labor_data = labor.ptrw();
			for (std::size_t index = 0; index < core::tribe::LABOR_CHANNEL_COUNT; ++index) {
				labor_data[index] = static_cast<int32_t>(settlement->labor.weights[index]);
			}
		}
		result["labor"] = labor;

		// --- 建造队列（含每条工日进度与总工期）---
		godot::Array build_queue;
		const int64_t queue_size = static_cast<int64_t>(settlement->build_queue.size());
		if (build_queue.resize(queue_size) != 0) {
			set_error(bind::to_godot_string("settlement_detail: failed to allocate build_queue"));
			return godot::Dictionary{};
		}
		for (int64_t index = 0; index < queue_size; ++index) {
			const core::tribe::BuildOrder &order =
				settlement->build_queue[static_cast<std::size_t>(index)];
			const core::data::Building building = order.building;
			const std::size_t building_index = static_cast<std::size_t>(building);
			const bool building_valid = building_index < core::data::BUILDING_DEFS.size();
			const uint16_t build_days =
				building_valid ? core::data::BUILDING_DEFS[building_index].build_days : uint16_t{0};
			godot::Dictionary item{};
			item["building"] = static_cast<int64_t>(building);
			item["building_name"] = building_valid
										 ? bind::to_godot_string(core::data::BUILDING_DEFS[building_index].name)
										 : godot::String();
			item["work_days_done"] = static_cast<int64_t>(order.work_days_done);
			item["build_days"] = static_cast<int64_t>(build_days);
			const int64_t progress_per_mille =
				build_days == 0
					? 0
					: static_cast<int64_t>(order.work_days_done) * 1000 / static_cast<int64_t>(build_days);
			item["progress_per_mille"] = progress_per_mille > 1000 ? 1000 : progress_per_mille;
			item["completed"] = order.completed;
			build_queue[index] = item;
		}
		result["build_queue"] = build_queue;

		// --- 已建成/已摆放建筑：扁平 Building 值 + 交错 [id,x,y,building] ---
		{
			std::vector<int32_t> improvement_kinds;
			improvement_kinds.reserve(settlement->improvements.size());
			std::vector<int32_t> improvement_tiles;
			improvement_tiles.reserve(settlement->improvements.size() * 4u);
			for (const core::tribe::TileImprovement &improvement : settlement->improvements) {
				improvement_kinds.push_back(static_cast<int32_t>(improvement.kind));
				improvement_tiles.push_back(static_cast<int32_t>(improvement.id.raw()));
				improvement_tiles.push_back(improvement.pos.x);
				improvement_tiles.push_back(improvement.pos.y);
				improvement_tiles.push_back(static_cast<int32_t>(improvement.kind));
			}
			result["improvements"] = pack_int32(improvement_kinds);
			result["improvement_tiles"] = pack_int32(improvement_tiles);
		}

		// --- 岗位指派：交错 [human_id, channel] ---
		{
			std::vector<int32_t> jobs;
			jobs.reserve(settlement->jobs.size() * 2u);
			for (const core::tribe::JobAssignment &job : settlement->jobs) {
				jobs.push_back(static_cast<int32_t>(job.human.raw()));
				jobs.push_back(static_cast<int32_t>(job.channel));
			}
			result["jobs"] = pack_int32(jobs);
			result["job_count"] = static_cast<int64_t>(settlement->jobs.size());
		}

		// --- 领土格：由 center + territory_radius 推导（Chebyshev，裁剪到地图内）---
		{
			const int32_t width = static_cast<int32_t>(world.map().width());
			const int32_t height = static_cast<int32_t>(world.map().height());
			const int32_t radius = static_cast<int32_t>(settlement->territory_radius);
			const int32_t min_x = std::max<int32_t>(0, settlement->center.x - radius);
			const int32_t max_x = std::min<int32_t>(width - 1, settlement->center.x + radius);
			const int32_t min_y = std::max<int32_t>(0, settlement->center.y - radius);
			const int32_t max_y = std::min<int32_t>(height - 1, settlement->center.y + radius);
			std::vector<int32_t> tiles;
			for (int32_t y = min_y; y <= max_y; ++y) {
				for (int32_t x = min_x; x <= max_x; ++x) {
					tiles.push_back(x);
					tiles.push_back(y);
				}
			}
			result["territory_tiles"] = pack_int32(tiles);
			result["territory_tile_count"] = static_cast<int64_t>(tiles.size() / 2u);
		}

		// --- 所属部落的研究状态（科技树面板：在研高亮 / 进度 / 时代）---
		{
			const core::tribe::Tribe *owner = nullptr;
			for (const core::tribe::Tribe &tribe : world.tribes()) {
				if (tribe.id == settlement->owner) {
					owner = &tribe;
					break;
				}
			}
			int64_t researching = static_cast<int64_t>(core::data::Tech::Count);
			int64_t research_cost = 0;
			int64_t research_progress = 0;
			if (owner != nullptr) {
				result["focus"] = static_cast<int64_t>(owner->focus);
				result["focus_name"] = bind::to_godot_string(name_of(DEV_FOCUS_NAMES, owner->focus));
				result["tech_mask_lo"] = static_cast<int64_t>(std::bit_cast<int32_t>(
					static_cast<uint32_t>(owner->tech_mask & 0xFFFFFFFFu)));
				result["tech_mask_hi"] = static_cast<int64_t>(std::bit_cast<int32_t>(
					static_cast<uint32_t>(owner->tech_mask >> 32)));
				result["prestige"] = static_cast<double>(owner->prestige);
				result["fate_points"] = static_cast<int64_t>(owner->fate_points);
				result["is_player"] = owner->is_player;
				if (static_cast<std::size_t>(owner->researching) <
					static_cast<std::size_t>(core::data::Tech::Count)) {
					researching = static_cast<int64_t>(owner->researching);
					research_cost = static_cast<int64_t>(
						core::tribe::research_cost(*owner, owner->researching));
					research_progress = static_cast<int64_t>(owner->research_progress);
				}
			}
			result["researching"] = researching;
			result["research_cost"] = research_cost;
			result["research_progress"] = research_progress;
		}
		return result;
	});
}

godot::Array DahuangWorld::events() const {
	clear_error();
	return guarded(godot::Array{}, [&]() -> godot::Array {
		godot::Array result;
		const int64_t count = static_cast<int64_t>(m_events.size());
		if (count == 0) {
			return result;
		}
		if (result.resize(count) != 0) {
			set_error(bind::to_godot_string("events: failed to allocate array"));
			return godot::Array{};
		}
		for (int64_t index = 0; index < count; ++index) {
			result[index] = event_to_dict(m_events[static_cast<std::size_t>(index)]);
		}
		return result;
	});
}

godot::Array DahuangWorld::pop_event_logs() {
	clear_error();
	return guarded(godot::Array{}, [&]() -> godot::Array {
		godot::Array result;
		const int64_t count = static_cast<int64_t>(m_event_queue.size());
		if (count == 0) {
			return result;
		}
		if (result.resize(count) != 0) {
			set_error(bind::to_godot_string("pop_event_logs: failed to allocate array"));
			return godot::Array{};
		}
		for (int64_t index = 0; index < count; ++index) {
			result[index] = event_to_dict(m_event_queue[static_cast<std::size_t>(index)]);
		}
		m_event_queue.clear();
		return result;
	});
}

godot::Dictionary DahuangWorld::get_tutorial_state_snapshot() const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		if (!m_world) {
			set_error(bind::to_godot_string("get_tutorial_state_snapshot: world not created"));
			return result;
		}
		const core::sim::TutorialStateSnapshot snap = m_world->tutorial_state();
		result["has_selected_focus"] = snap.has_selected_focus;
		result["equipped_weapon_roles"] = static_cast<int64_t>(snap.equipped_weapon_roles);
		result["battles_won"] = static_cast<int64_t>(snap.battles_won);
		result["has_crafted_or_imprinted"] = snap.has_crafted_or_imprinted;
		result["sub_tribe_count"] = static_cast<int64_t>(snap.sub_tribe_count);
		result["has_surplus_for_vanguard"] = snap.has_surplus_for_vanguard;
		result["tutorial_beast_id"] = static_cast<int64_t>(snap.tutorial_beast.raw());
		result["tutorial_beast_alive"] = snap.tutorial_beast_alive;
		result["tutorial_beast_x"] = static_cast<int64_t>(snap.tutorial_beast_pos.x);
		result["tutorial_beast_y"] = static_cast<int64_t>(snap.tutorial_beast_pos.y);
		result["capital_id"] = static_cast<int64_t>(snap.capital_id.raw());
		result["capital_x"] = static_cast<int64_t>(snap.capital_pos.x);
		result["capital_y"] = static_cast<int64_t>(snap.capital_pos.y);
		return result;
	});
}

bool DahuangWorld::grant_tutorial_reward(double p_food, double p_wood) {
	clear_error();
	return guarded(false, [&]() -> bool {
		if (!m_world) {
			set_error(bind::to_godot_string("grant_tutorial_reward: world not created"));
			return false;
		}
		const int32_t grain = p_food > 0.0 ? static_cast<int32_t>(std::llround(p_food)) : 0;
		const int32_t wood = p_wood > 0.0 ? static_cast<int32_t>(std::llround(p_wood)) : 0;
		return m_world->grant_starting_supplies(grain, wood);
	});
}

godot::String DahuangWorld::last_error() const {
	return m_last_error;
}

// ---------------------------------------------------------------------------
// 指令转发：kind == core::sim::Command variant 下标（0..12）
// ---------------------------------------------------------------------------

int64_t DahuangWorld::submit_command(int64_t p_kind, godot::Dictionary p_params) {
	clear_error();
	return guarded<int64_t>(-static_cast<int64_t>(CmdError::InvalidArgument), [&]() -> int64_t {
		const auto reject = [this](CmdError p_error, std::string_view p_detail) -> int64_t {
			set_error(bind::error_text(p_detail, p_error));
			return -static_cast<int64_t>(p_error);
		};
		if (!m_world) {
			return reject(CmdError::InvalidArgument, "submit_command: world not created");
		}

		constexpr int64_t BUILDING_COUNT = static_cast<int64_t>(core::data::Building::Count);
		constexpr int64_t TECH_COUNT = static_cast<int64_t>(core::data::Tech::Count);
		constexpr int64_t FOCUS_COUNT = static_cast<int64_t>(core::data::DevFocus::Count);
		constexpr int64_t RESOURCE_COUNT = static_cast<int64_t>(core::data::ResourceKind::Count);
		constexpr int64_t GOVERNOR_MODE_COUNT =
			static_cast<int64_t>(core::tribe::GovernorMode::Count);
		constexpr int64_t GOVERNOR_ORDER_COUNT =
			static_cast<int64_t>(core::tribe::GovernorOrder::Count);
		constexpr int64_t RESPONSE_COUNT =
			static_cast<int64_t>(core::heaven::TribulationResponse::Count);

		Command command{};
		switch (p_kind) {
			case 0: { // SetLaborPolicy
				core::sim::SetLaborPolicyCmd cmd{};
				uint32_t settlement = 0;
				std::vector<int32_t> weights;
				if (!bind::read_id(p_params, "settlement", settlement) ||
					!bind::read_int_array(p_params, "weights", weights) ||
					weights.size() != core::tribe::LABOR_CHANNEL_COUNT) {
					return reject(
						CmdError::InvalidArgument,
						"SetLaborPolicy: need settlement + weights[5]"
					);
				}
				cmd.settlement = core::SettlementId::from(settlement);
				for (std::size_t index = 0; index < core::tribe::LABOR_CHANNEL_COUNT; ++index) {
					if (weights[index] < 0 || weights[index] > 0xFFFF) {
						return reject(CmdError::InvalidArgument, "SetLaborPolicy: weight out of range");
					}
					cmd.weights[index] = static_cast<uint16_t>(weights[index]);
				}
				command = cmd;
				break;
			}
			case 1: { // QueueBuild
				core::sim::QueueBuildCmd cmd{};
				uint32_t settlement = 0;
				int64_t building = 0;
				if (!bind::read_id(p_params, "settlement", settlement) ||
					!bind::read_enum(p_params, "building", BUILDING_COUNT, building)) {
					return reject(CmdError::InvalidArgument, "QueueBuild: need settlement + building");
				}
				cmd.settlement = core::SettlementId::from(settlement);
				cmd.building = static_cast<core::data::Building>(building);
				command = cmd;
				break;
			}
			case 2: { // CancelBuild
				core::sim::CancelBuildCmd cmd{};
				uint32_t settlement = 0;
				int64_t index = 0;
				if (!bind::read_id(p_params, "settlement", settlement) ||
					!bind::read_int(p_params, "index", index) || index < 0 || index > 0xFFFFFFFFll) {
					return reject(CmdError::InvalidArgument, "CancelBuild: need settlement + index");
				}
				cmd.settlement = core::SettlementId::from(settlement);
				cmd.index = static_cast<uint32_t>(index);
				command = cmd;
				break;
			}
			case 3: { // Improve
				core::sim::ImproveCmd cmd{};
				uint32_t settlement = 0;
				int64_t building = 0;
				if (!bind::read_id(p_params, "settlement", settlement) ||
					!bind::read_enum(p_params, "building", BUILDING_COUNT, building) ||
					!read_tile_pos(p_params, cmd.pos)) {
					return reject(
						CmdError::InvalidArgument,
						"Improve: need settlement + building + target_x/target_y"
					);
				}
				cmd.settlement = core::SettlementId::from(settlement);
				cmd.kind = static_cast<core::data::Building>(building);
				command = cmd;
				break;
			}
			case 4: { // SetResearch
				core::sim::SetResearchCmd cmd{};
				int64_t tech = 0;
				if (!bind::read_enum(p_params, "tech", TECH_COUNT, tech)) {
					return reject(CmdError::InvalidArgument, "SetResearch: need tech");
				}
				cmd.tech = static_cast<core::data::Tech>(tech);
				command = cmd;
				break;
			}
			case 5: { // SetFocus
				core::sim::SetFocusCmd cmd{};
				int64_t focus = 0;
				if (!bind::read_enum(p_params, "focus", FOCUS_COUNT, focus)) {
					return reject(CmdError::InvalidArgument, "SetFocus: need focus");
				}
				cmd.focus = static_cast<core::data::DevFocus>(focus);
				command = cmd;
				break;
			}
			case 6: { // SetGovernor
				core::sim::SetGovernorCmd cmd{};
				uint32_t settlement = 0;
				int64_t mode = 0;
				int64_t order = 0;
				if (!bind::read_id(p_params, "settlement", settlement) ||
					!bind::read_enum(p_params, "mode", GOVERNOR_MODE_COUNT, mode) ||
					!bind::read_enum(p_params, "order", GOVERNOR_ORDER_COUNT, order)) {
					return reject(
						CmdError::InvalidArgument,
						"SetGovernor: need settlement + mode + order"
					);
				}
				cmd.settlement = core::SettlementId::from(settlement);
				cmd.mode = static_cast<uint8_t>(mode);
				cmd.order = static_cast<uint8_t>(order);
				command = cmd;
				break;
			}
			case 7: { // FormVanguard
				core::sim::FormVanguardCmd cmd{};
				uint32_t origin = 0;
				std::array<core::HumanId, core::tribe::VANGUARD_MEMBER_SLOTS> members{};
				uint8_t member_count = 0;
				if (!bind::read_id(p_params, "origin", origin) ||
					!read_party_members(p_params, members, member_count) ||
					!read_tile_pos(p_params, cmd.target)) {
					return reject(
						CmdError::InvalidArgument,
						"FormVanguard: need origin + human_ids + target_x/target_y"
					);
				}
				cmd.origin = core::SettlementId::from(origin);
				cmd.members = members;
				cmd.member_count = member_count;
				command = cmd;
				break;
			}
			case 8: { // MoveVanguard
				core::sim::MoveVanguardCmd cmd{};
				uint32_t vanguard = 0;
				if (!bind::read_id(p_params, "vanguard", vanguard) ||
					!read_tile_pos(p_params, cmd.target)) {
					return reject(
						CmdError::InvalidArgument,
						"MoveVanguard: need vanguard + target_x/target_y"
					);
				}
				cmd.vanguard = core::VanguardId::from(vanguard);
				command = cmd;
				break;
			}
			case 9: { // SettleVanguard
				core::sim::SettleVanguardCmd cmd{};
				uint32_t vanguard = 0;
				if (!bind::read_id(p_params, "vanguard", vanguard)) {
					return reject(CmdError::InvalidArgument, "SettleVanguard: need vanguard");
				}
				cmd.vanguard = core::VanguardId::from(vanguard);
				command = cmd;
				break;
			}
			case 10: { // PrepareTribulation
				core::sim::PrepareTribulationCmd cmd{};
				uint32_t tribulation = 0;
				int64_t response = 0;
				if (!bind::read_id(p_params, "tribulation_id", tribulation) ||
					!bind::read_enum(p_params, "response", RESPONSE_COUNT, response)) {
					return reject(
						CmdError::InvalidArgument,
						"PrepareTribulation: need tribulation_id + response"
					);
				}
				cmd.tribulation = core::TribulationId::from(tribulation);
				cmd.response = static_cast<uint8_t>(response);
				command = cmd;
				break;
			}
			case 11: { // StartHunt
				core::sim::StartHuntCmd cmd{};
				uint32_t origin = 0;
				std::array<core::HumanId, core::tribe::VANGUARD_MEMBER_SLOTS> members{};
				uint8_t member_count = 0;
				int64_t auto_resolve = 1;
				if (!bind::read_id(p_params, "origin", origin) ||
					!read_beast_target(p_params, cmd.target) ||
					!read_party_members(p_params, members, member_count) ||
					!bind::read_int_or(p_params, "auto_resolve", 1, auto_resolve)) {
					return reject(
						CmdError::InvalidArgument,
						"StartHunt: need origin + beast_ids + human_ids"
					);
				}
				cmd.origin = core::SettlementId::from(origin);
				cmd.members = members;
				cmd.member_count = member_count;
				// P3.1 只做转发；当前 WorldSim 仍走抽象结算，auto_resolve=false 由
				// P2.8/P3.2 的战棋回写链路消费（见交付报告的契约缺口）。
				cmd.auto_resolve = auto_resolve != 0;
				command = cmd;
				break;
			}
			case 12: { // TransferResource
				core::sim::TransferResourceCmd cmd{};
				uint32_t from = 0;
				uint32_t to = 0;
				int64_t resource = 0;
				int64_t amount = 0;
				if (!bind::read_id(p_params, "from", from) && !bind::read_id(p_params, "settlement", from)) {
					return reject(CmdError::InvalidArgument, "TransferResource: need from settlement");
				}
				if (!bind::read_id(p_params, "to", to) && !bind::read_id(p_params, "target_settlement", to)) {
					return reject(CmdError::InvalidArgument, "TransferResource: need to settlement");
				}
				if (!bind::read_enum(p_params, "resource", RESOURCE_COUNT, resource) ||
					!bind::read_int(p_params, "amount", amount) || amount < 0 ||
					amount > 0xFFFFFFFFll) {
					return reject(
						CmdError::InvalidArgument,
						"TransferResource: need resource + amount >= 0"
					);
				}
				cmd.from = core::SettlementId::from(from);
				cmd.to = core::SettlementId::from(to);
				cmd.kind = static_cast<core::data::ResourceKind>(resource);
				cmd.amount = static_cast<uint32_t>(amount);
				command = cmd;
				break;
			}
			default:
				return reject(CmdError::Unsupported, "submit_command: unknown kind (0..12)");
		}

		const std::expected<core::sim::CommandAck, CmdError> ack = m_world->submit(command);
		if (!ack) {
			set_error(bind::error_text("submit_command", ack.error()));
			return -static_cast<int64_t>(ack.error());
		}
		for (const core::sim::Event &event : m_world->events().events()) {
			if (is_milestone_kind(event.kind)) {
				m_event_queue.push_back(event);
			}
		}
		return 0;
	});
}

// ---------------------------------------------------------------------------
// 版本 / 自检
// ---------------------------------------------------------------------------

godot::String DahuangWorld::core_version() {
	godot::String version = godot::String::utf8("dahuang-bridge/");
	version += bind::to_godot_string(bind::BRIDGE_VERSION);
	version += godot::String::utf8(" core/data_v");
	version += godot::String::num_int64(static_cast<int64_t>(core::data::DATA_VERSION));
	return version;
}

// ---------------------------------------------------------------------------
// Phase 2 扩展契约（高频扁平缓冲 / 空间检视 / 便捷指令）
// ---------------------------------------------------------------------------

godot::Dictionary DahuangWorld::get_world_stats() const {
	return stats();
}

godot::PackedByteArray DahuangWorld::get_map_overlay_bytes() const {
	clear_error();
	return guarded(godot::PackedByteArray{}, [&]() -> godot::PackedByteArray {
		if (!m_world) {
			set_error(bind::to_godot_string("get_map_overlay_bytes: world not created"));
			return godot::PackedByteArray{};
		}
		const auto tiles = m_world->map().tiles();
		const int64_t expected = static_cast<int64_t>(tiles.size()) * 4;
		if (m_overlay_buffer.size() != expected) {
			m_overlay_buffer.resize(expected);
		}
		if (expected > 0) {
			uint8_t *dst = m_overlay_buffer.ptrw();
			auto clamp_u8 = [](float v) noexcept -> uint8_t {
				return static_cast<uint8_t>(std::clamp(v, 0.0f, 255.0f));
			};
			for (std::size_t i = 0; i < tiles.size(); ++i) {
				const core::world::MapTile &tile = tiles[i];
				dst[i * 4 + 0] = clamp_u8(tile.blight * 2.55f);
				dst[i * 4 + 1] = clamp_u8(tile.qi * 2.55f);
				dst[i * 4 + 2] = clamp_u8((tile.herb_food + tile.meat_food) * 0.5f * 2.55f);
				dst[i * 4 + 3] = tile.surface_flags;
			}
		}
		return m_overlay_buffer;
	});
}

godot::PackedFloat32Array DahuangWorld::get_entity_render_data() const {
	clear_error();
	return guarded(godot::PackedFloat32Array{}, [&]() -> godot::PackedFloat32Array {
		if (!m_world) {
			set_error(bind::to_godot_string("get_entity_render_data: world not created"));
			return godot::PackedFloat32Array{};
		}
		const auto humans = m_world->humans();
		const auto beasts = m_world->beasts();
		int64_t alive_count = 0;
		for (const core::agent::Human &human : humans) {
			if (human.alive) {
				++alive_count;
			}
		}
		for (const core::agent::Beast &beast : beasts) {
			if (beast.alive) {
				++alive_count;
			}
		}
		const int64_t expected = alive_count * 4;
		if (m_entity_render_buffer.size() != expected) {
			m_entity_render_buffer.resize(expected);
		}
		if (expected > 0) {
			float *dst = m_entity_render_buffer.ptrw();
			int64_t out_idx = 0;
			for (const core::agent::Human &human : humans) {
				if (!human.alive) {
					continue;
				}
				const uint32_t gen_clamped = std::min<uint32_t>(999u, static_cast<uint32_t>(human.generation));
				dst[out_idx++] = static_cast<float>(human.pos.x);
				dst[out_idx++] = static_cast<float>(human.pos.y);
				dst[out_idx++] = static_cast<float>(static_cast<uint8_t>(human.intent.kind));
				dst[out_idx++] = static_cast<float>(human.tribe.raw() * 1000u + gen_clamped);
			}
			for (const core::agent::Beast &beast : beasts) {
				if (!beast.alive) {
					continue;
				}
				const uint32_t hp_max = std::max<uint32_t>(1u, beast.hp_max);
				dst[out_idx++] = static_cast<float>(beast.pos.x);
				dst[out_idx++] = static_cast<float>(beast.pos.y);
				dst[out_idx++] = -static_cast<float>(static_cast<uint8_t>(beast.species) + 1u);
				dst[out_idx++] = static_cast<float>(beast.hp) / static_cast<float>(hp_max);
			}
		}
		return m_entity_render_buffer;
	});
}

godot::Dictionary DahuangWorld::query_entity_or_tribe_at(double p_world_x, double p_world_y) const {
	clear_error();
	return guarded(godot::Dictionary{}, [&]() -> godot::Dictionary {
		godot::Dictionary result{};
		if (!m_world) {
			set_error(bind::to_godot_string("query_entity_or_tribe_at: world not created"));
			return result;
		}
		constexpr double MAX_DIST_SQ = 6.25;

		const core::tribe::Settlement *best_settlement = nullptr;
		double best_dist_sq = MAX_DIST_SQ;
		for (const core::tribe::Settlement &settlement : m_world->settlements()) {
			const double dx = static_cast<double>(settlement.center.x) - p_world_x;
			const double dy = static_cast<double>(settlement.center.y) - p_world_y;
			const double d2 = dx * dx + dy * dy;
			if (d2 <= best_dist_sq) {
				best_dist_sq = d2;
				best_settlement = &settlement;
			}
		}
		if (best_settlement != nullptr) {
			result["kind"] = godot::String::utf8("settlement");
			result["id"] = static_cast<int64_t>(best_settlement->id.raw());
			result["tribe"] = static_cast<int64_t>(best_settlement->owner.raw());
			result["x"] = static_cast<int64_t>(best_settlement->center.x);
			result["y"] = static_cast<int64_t>(best_settlement->center.y);
			result["population"] = static_cast<int64_t>(best_settlement->population);
			result["territory_radius"] = static_cast<int64_t>(best_settlement->territory_radius);
			result["is_capital"] = best_settlement->is_capital;
			return result;
		}

		const core::agent::Human *best_human = nullptr;
		best_dist_sq = MAX_DIST_SQ;
		for (const core::agent::Human &human : m_world->humans()) {
			if (!human.alive) {
				continue;
			}
			const double dx = static_cast<double>(human.pos.x) - p_world_x;
			const double dy = static_cast<double>(human.pos.y) - p_world_y;
			const double d2 = dx * dx + dy * dy;
			if (d2 <= best_dist_sq) {
				best_dist_sq = d2;
				best_human = &human;
			}
		}
		if (best_human != nullptr) {
			result["kind"] = godot::String::utf8("human");
			result["id"] = static_cast<int64_t>(best_human->id.raw());
			result["tribe"] = static_cast<int64_t>(best_human->tribe.raw());
			result["settlement"] = static_cast<int64_t>(best_human->settlement.raw());
			result["x"] = static_cast<int64_t>(best_human->pos.x);
			result["y"] = static_cast<int64_t>(best_human->pos.y);
			result["hp"] = static_cast<int64_t>(best_human->hp);
			result["age_years"] = static_cast<int64_t>(best_human->age_years);
			result["generation"] = static_cast<int64_t>(best_human->generation);
			result["traits"] = static_cast<int64_t>(best_human->traits);
			result["intent"] = static_cast<int64_t>(best_human->intent.kind);
			return result;
		}

		const core::agent::Beast *best_beast = nullptr;
		best_dist_sq = MAX_DIST_SQ;
		for (const core::agent::Beast &beast : m_world->beasts()) {
			if (!beast.alive) {
				continue;
			}
			const double dx = static_cast<double>(beast.pos.x) - p_world_x;
			const double dy = static_cast<double>(beast.pos.y) - p_world_y;
			const double d2 = dx * dx + dy * dy;
			if (d2 <= best_dist_sq) {
				best_dist_sq = d2;
				best_beast = &beast;
			}
		}
		if (best_beast != nullptr) {
			result["kind"] = godot::String::utf8("beast");
			result["id"] = static_cast<int64_t>(best_beast->id.raw());
			result["species"] = static_cast<int64_t>(best_beast->species);
			result["x"] = static_cast<int64_t>(best_beast->pos.x);
			result["y"] = static_cast<int64_t>(best_beast->pos.y);
			result["hp"] = static_cast<int64_t>(best_beast->hp);
			result["hp_max"] = static_cast<int64_t>(best_beast->hp_max);
			result["age_years"] = static_cast<int64_t>(best_beast->age_years);
			return result;
		}

		const int32_t max_x = static_cast<int32_t>(m_world->map().width()) - 1;
		const int32_t max_y = static_cast<int32_t>(m_world->map().height()) - 1;
		const int32_t tx = std::clamp(static_cast<int32_t>(std::llround(p_world_x)), 0, std::max(0, max_x));
		const int32_t ty = std::clamp(static_cast<int32_t>(std::llround(p_world_y)), 0, std::max(0, max_y));
		const core::world::MapTile &tile = m_world->map().tile_at(tx, ty);
		result["kind"] = godot::String::utf8("tile");
		result["x"] = static_cast<int64_t>(tx);
		result["y"] = static_cast<int64_t>(ty);
		result["biome"] = static_cast<int64_t>(tile.biome);
		result["qi"] = static_cast<double>(tile.qi);
		result["blight"] = static_cast<double>(tile.blight);
		result["herb_food"] = static_cast<double>(tile.herb_food);
		result["meat_food"] = static_cast<double>(tile.meat_food);
		result["surface_flags"] = static_cast<int64_t>(tile.surface_flags);
		return result;
	});
}

bool DahuangWorld::set_tribe_focus(int64_t p_tribe_id, int64_t p_focus_id) {
	clear_error();
	return guarded(false, [&]() -> bool {
		if (!m_world) {
			set_error(bind::to_godot_string("set_tribe_focus: world not created"));
			return false;
		}
		if (p_tribe_id <= 0 || p_focus_id < 0 ||
			p_focus_id >= static_cast<int64_t>(core::data::DevFocus::Count)) {
			set_error(bind::to_godot_string("set_tribe_focus: invalid tribe_id or focus_id"));
			return false;
		}
		core::sim::SetFocusCmd cmd{};
		cmd.focus = static_cast<core::data::DevFocus>(p_focus_id);
		const auto ack = m_world->submit(Command{cmd});
		if (!ack) {
			set_error(bind::to_godot_string(core::sim::to_string(ack.error())));
			return false;
		}
		return ack->accepted;
	});
}

bool DahuangWorld::dispatch_vanguard(
	int64_t p_from_settlement_id,
	int64_t p_target_x,
	int64_t p_target_y,
	int64_t p_squad_size
) {
	clear_error();
	return guarded(false, [&]() -> bool {
		if (!m_world) {
			set_error(bind::to_godot_string("dispatch_vanguard: world not created"));
			return false;
		}
		if (p_from_settlement_id <= 0 || p_squad_size < 1 || p_squad_size > 5) {
			set_error(bind::to_godot_string("dispatch_vanguard: invalid settlement_id or squad_size"));
			return false;
		}
		const core::SettlementId origin = core::SettlementId::from(static_cast<uint32_t>(p_from_settlement_id));
		core::sim::FormVanguardCmd cmd{};
		cmd.origin = origin;
		cmd.target = core::TilePos{
			.x = static_cast<int32_t>(p_target_x),
			.y = static_cast<int32_t>(p_target_y),
		};
		uint8_t picked = 0;
		for (const core::agent::Human &human : m_world->humans()) {
			if (!human.alive || human.settlement != origin || human.age_years < 16u) {
				continue;
			}
			cmd.members[picked] = human.id;
			++picked;
			if (picked >= static_cast<uint8_t>(p_squad_size)) {
				break;
			}
		}
		cmd.member_count = picked;
		const auto ack = m_world->submit(Command{cmd});
		if (!ack) {
			set_error(bind::to_godot_string(core::sim::to_string(ack.error())));
			return false;
		}
		return ack->accepted;
	});
}

// ---------------------------------------------------------------------------
// Godot 侧注册
// ---------------------------------------------------------------------------

void DahuangWorld::_bind_methods() {
	godot::ClassDB::bind_method(
		godot::D_METHOD("create", "seed", "domain", "scale", "difficulty", "tutorial_safe_start"),
		&DahuangWorld::create,
		DEFVAL(false)
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD(
			"create_with_setup",
			"seed",
			"domain",
			"scale",
			"difficulty",
			"population",
			"fate_spend_kinds",
			"tutorial_safe_start"
		),
		&DahuangWorld::create_with_setup,
		DEFVAL(false)
	);
	godot::ClassDB::bind_method(godot::D_METHOD("step", "days"), &DahuangWorld::step);
	godot::ClassDB::bind_method(godot::D_METHOD("tick"), &DahuangWorld::tick);
	godot::ClassDB::bind_method(godot::D_METHOD("state_hash"), &DahuangWorld::state_hash);
	godot::ClassDB::bind_method(godot::D_METHOD("stats"), &DahuangWorld::stats);
	godot::ClassDB::bind_method(godot::D_METHOD("snapshot"), &DahuangWorld::snapshot);
	godot::ClassDB::bind_method(godot::D_METHOD("events"), &DahuangWorld::events);
	godot::ClassDB::bind_method(godot::D_METHOD("pop_event_logs"), &DahuangWorld::pop_event_logs);
	godot::ClassDB::bind_method(
		godot::D_METHOD("get_tutorial_state_snapshot"),
		&DahuangWorld::get_tutorial_state_snapshot
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("grant_tutorial_reward", "food", "wood"),
		&DahuangWorld::grant_tutorial_reward
	);
	godot::ClassDB::bind_method(godot::D_METHOD("last_error"), &DahuangWorld::last_error);
	godot::ClassDB::bind_method(
		godot::D_METHOD("submit_command", "kind", "params"),
		&DahuangWorld::submit_command
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("catalogs"),
		&DahuangWorld::catalogs
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("settlement_detail", "settlement_id"),
		&DahuangWorld::settlement_detail
	);
	godot::ClassDB::bind_static_method(
		"DahuangWorld",
		godot::D_METHOD("core_version"),
		&DahuangWorld::core_version
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("get_world_stats"),
		&DahuangWorld::get_world_stats
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("get_map_overlay_bytes"),
		&DahuangWorld::get_map_overlay_bytes
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("get_entity_render_data"),
		&DahuangWorld::get_entity_render_data
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("query_entity_or_tribe_at", "world_x", "world_y"),
		&DahuangWorld::query_entity_or_tribe_at
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("set_tribe_focus", "tribe_id", "focus_id"),
		&DahuangWorld::set_tribe_focus
	);
	godot::ClassDB::bind_method(
		godot::D_METHOD("dispatch_vanguard", "from_settlement_id", "target_x", "target_y", "squad_size"),
		&DahuangWorld::dispatch_vanguard
	);
}

} // namespace dahuang
