#pragma once

// 开局配置数据 (plan §0 Q8 / design doc 第三章):
// 4 档部落规模 + 天命气运点（默认 100）+ 随机出生域奖励（+25）。
//
// Starter kits reference the building/tech catalogs so a typo cannot produce an
// unknown id; everything is validated at compile time below.

#include "base/fixed_types.h"
#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core::data {

// --- 天命气运点 -------------------------------------------------------------

inline constexpr uint16_t DEFAULT_FATE_POINTS = 100;
inline constexpr uint16_t RANDOM_DOMAIN_FATE_BONUS = 25;

struct ResourceAmount {
	ResourceKind kind{};
	uint32_t amount{};
};

// --- 初始建筑包 -------------------------------------------------------------

enum class StarterKitId : uint8_t {
	ExilesFirepit = 0,   // 火种流亡者：可移动篝火推车，无固定建筑
	SmallClanBrief = 1,  // 小型氏族：图腾柱 + 茅草屋 ×2 + 小型粮窖
	MediumTribeBrief = 2, // 中型部族：石砌大祭坛 + 木石民居 ×5 + 初级工坊 + 木栅栏
	MigrationBrief = 3,  // 迁徙大部：青铜祖庙 + 8 座木石民居 + 3 项一阶科技
	Count = 4,
};

struct StarterBuilding {
	Building building{};
	uint8_t count{};
};

// 火种流亡者的可移动篝火推车不是常规建筑（无固定地块、可打包迁徙），
// 用独立布尔标记，建筑表不收录（open_questions Q11）。
inline constexpr std::size_t STARTER_BUILDING_SLOTS = 6;
inline constexpr std::size_t STARTER_RESOURCE_SLOTS = 4;

struct StarterKit {
	StarterKitId id{};
	bool mobile_firepit{};
	uint8_t building_count{};
	std::array<StarterBuilding, STARTER_BUILDING_SLOTS> buildings{};
	uint8_t resource_count{};
	std::array<ResourceAmount, STARTER_RESOURCE_SLOTS> resources{};
	uint32_t starting_tech_mask{}; // bit_of(index_of(Tech::X))，0 = 未解锁科技
	std::string_view name{};
	std::string_view note{};
};

inline constexpr std::size_t STARTER_KIT_COUNT = static_cast<std::size_t>(StarterKitId::Count);

inline constexpr std::array<StarterKit, STARTER_KIT_COUNT> STARTER_KITS = {{
	{
		.id = StarterKitId::ExilesFirepit,
		.mobile_firepit = true,
		.building_count = 0,
		.buildings = {{
			{.building = Building::TotemPole, .count = 0},
			{.building = Building::TotemPole, .count = 0},
			{.building = Building::TotemPole, .count = 0},
			{.building = Building::TotemPole, .count = 0},
			{.building = Building::TotemPole, .count = 0},
			{.building = Building::TotemPole, .count = 0},
		}},
		.resource_count = 2,
		.resources = {{
			{.kind = ResourceKind::Grain, .amount = 40},
			{.kind = ResourceKind::Wood, .amount = 30},
			{.kind = ResourceKind::Stone, .amount = 0},
			{.kind = ResourceKind::Ore, .amount = 0},
		}},
		.starting_tech_mask = 0,
		.name = "火种流亡者",
		.note = "仅一座可移动篝火推车，机动性拉满；粮食消耗极低，几乎不吸引妖兽仇恨",
	},
	{
		.id = StarterKitId::SmallClanBrief,
		.mobile_firepit = false,
		.building_count = 3,
		.buildings = {{
			{.building = Building::TotemPole, .count = 1},
			{.building = Building::ThatchHut, .count = 2},
			{.building = Building::SmallGrainPit, .count = 1},
			{.building = Building::ThatchHut, .count = 0},
			{.building = Building::ThatchHut, .count = 0},
			{.building = Building::ThatchHut, .count = 0},
		}},
		.resource_count = 3,
		.resources = {{
			{.kind = ResourceKind::Grain, .amount = 90}, // 自带约 15 天口粮
			{.kind = ResourceKind::Wood, .amount = 40},
			{.kind = ResourceKind::Stone, .amount = 10},
			{.kind = ResourceKind::Ore, .amount = 0},
		}},
		.starting_tech_mask = 0,
		.name = "小型氏族",
		.note = "五脏俱全：可立刻分出 4 人狩猎队 + 5 人生产组 + 3 人科研祭祀组",
	},
	{
		.id = StarterKitId::MediumTribeBrief,
		.mobile_firepit = false,
		.building_count = 4,
		.buildings = {{
			{.building = Building::StoneAltar, .count = 1},
			{.building = Building::TimberStoneHouse, .count = 5},
			{.building = Building::PrimitiveWorkshop, .count = 1},
			{.building = Building::WoodenPalisade, .count = 1},
			{.building = Building::TimberStoneHouse, .count = 0},
			{.building = Building::TimberStoneHouse, .count = 0},
		}},
		.resource_count = 3,
		.resources = {{
			{.kind = ResourceKind::Grain, .amount = 200},
			{.kind = ResourceKind::Wood, .amount = 150},
			{.kind = ResourceKind::Stone, .amount = 60},
			{.kind = ResourceKind::Ore, .amount = 0},
		}},
		.starting_tech_mask = 0,
		.name = "中型部族",
		.note = "开局即有两支满编小队与完整生产力；盛世招妖提前触发，粮食消耗巨大",
	},
	{
		.id = StarterKitId::MigrationBrief,
		.mobile_firepit = false,
		.building_count = 2,
		.buildings = {{
			{.building = Building::BronzeAncestralTemple, .count = 1},
			{.building = Building::TimberStoneHouse, .count = 8},
			{.building = Building::TimberStoneHouse, .count = 0},
			{.building = Building::TimberStoneHouse, .count = 0},
			{.building = Building::TimberStoneHouse, .count = 0},
			{.building = Building::TimberStoneHouse, .count = 0},
		}},
		.resource_count = 4,
		.resources = {{
			{.kind = ResourceKind::Grain, .amount = 380},
			{.kind = ResourceKind::Wood, .amount = 260},
			{.kind = ResourceKind::Stone, .amount = 150},
			{.kind = ResourceKind::Ore, .amount = 40},
		}},
		// 3 项一阶科技：燧石打制 + 采集辨毒 + 篝火祭祀
		.starting_tech_mask = static_cast<uint32_t>(
			prereq_bit(Tech::FlintKnapping) | prereq_bit(Tech::HerbIdentification) |
			prereq_bit(Tech::CampfireRitual)
		),
		.name = "迁徙大部",
		.note = "最早可组建先遣队；但资源赤字严重，且 15 天内必有百岁妖王试探性进攻",
	},
}};

[[nodiscard]] constexpr const StarterKit& starter_kit(StarterKitId kit) noexcept {
	return STARTER_KITS[static_cast<std::size_t>(kit)];
}

// --- 规模档位 ---------------------------------------------------------------

struct ScaleDef {
	Scale id{};
	uint8_t pop_min{};
	uint8_t pop_max{};
	int16_t fate_cost{};   // 消耗气运点（火种流亡者为 0）
	int16_t fate_refund{}; // 火种流亡者返还 +40
	StarterKitId kit{};
	PerMille threat_attraction{}; // "盛世招妖"系数：越大越容易吸引妖兽/敌袭
	uint8_t forced_yao_probe_day{}; // >0 = 该天数内必有妖王试探性进攻
	std::string_view name{};
	std::string_view note{};
};

inline constexpr std::size_t SCALE_COUNT = static_cast<std::size_t>(Scale::Count);

inline constexpr std::array<ScaleDef, SCALE_COUNT> SCALE_DEFS = {{
	{
		.id = Scale::EmberExiles,
		.pop_min = 3,
		.pop_max = 5,
		.fate_cost = 0,
		.fate_refund = 40,
		.kit = StarterKitId::ExilesFirepit,
		.threat_attraction = 400,
		.forced_yao_probe_day = 0,
		.name = "火种流亡者",
		.note = "3~5 人，无固定建筑，可随时打包迁徙；返还 40 点气运点",
	},
	{
		.id = Scale::SmallClan,
		.pop_min = 12,
		.pop_max = 15,
		.fate_cost = 40,
		.fate_refund = 0,
		.kit = StarterKitId::SmallClanBrief,
		.threat_attraction = 1000,
		.forced_yao_probe_day = 0,
		.name = "小型氏族",
		.note = "12~15 人，节奏最平滑的标准开局",
	},
	{
		.id = Scale::MediumTribe,
		.pop_min = 30,
		.pop_max = 35,
		.fate_cost = 80,
		.fate_refund = 0,
		.kit = StarterKitId::MediumTribeBrief,
		.threat_attraction = 1300,
		.forced_yao_probe_day = 0,
		.name = "中型部族",
		.note = "30~35 人，诸侯起家；盛世招妖提前触发",
	},
	{
		.id = Scale::GreatMigration,
		.pop_min = 50,
		.pop_max = 50,
		.fate_cost = 100,
		.fate_refund = 0,
		.kit = StarterKitId::MigrationBrief,
		.threat_attraction = 1600,
		.forced_yao_probe_day = 15,
		.name = "迁徙大部",
		.note = "50 人满编前哨大队，可立刻组建先遣队；15 天内必遭妖王试探",
	},
}};

[[nodiscard]] constexpr const ScaleDef& scale_def(Scale scale) noexcept {
	return SCALE_DEFS[static_cast<std::size_t>(scale)];
}

// --- 天命气运定制项 ---------------------------------------------------------

struct FateOptionDef {
	FatePurchase category{};
	uint16_t cost{};
	bool is_beast{};   // 仅 CompanionBeast 类为 true，此时 beast 有效
	Species beast{};   // is_beast == false 时值被忽略（统一填 Species::LuShu 占位）
	std::string_view name{};
	std::string_view note{};
};

inline constexpr std::array<FateOptionDef, 8> FATE_OPTION_DEFS = {{
	{
		.category = FatePurchase::ChiefTrait,
		.cost = 30,
		.is_beast = false,
		.beast = Species::LuShu,
		.name = "天生神力",
		.note = "首领力量 +15，可单手挥舞双手重武",
	},
	{
		.category = FatePurchase::ChiefTrait,
		.cost = 35,
		.is_beast = false,
		.beast = Species::LuShu,
		.name = "通灵巫祝",
		.note = "首领神魂 +15，战斗中法术不消耗灵石",
	},
	{
		.category = FatePurchase::ChiefTrait,
		.cost = 20,
		.is_beast = false,
		.beast = Species::LuShu,
		.name = "鲁班转世",
		.note = "首领建造与炼器速度 +50%",
	},
	{
		.category = FatePurchase::AncestralRelic,
		.cost = 25,
		.is_beast = false,
		.beast = Species::LuShu,
		.name = "裂风骨矛",
		.note = "开局携带二阶异兽长矛，第一场战棋拥有核心支点",
	},
	{
		.category = FatePurchase::AncestralRelic,
		.cost = 20,
		.is_beast = false,
		.beast = Species::LuShu,
		.name = "玄龟小盾",
		.note = "开局携带一阶异兽盾，早期减伤",
	},
	{
		.category = FatePurchase::AncestralRelic,
		.cost = 30,
		.is_beast = false,
		.beast = Species::LuShu,
		.name = "火鸦羽扇",
		.note = "开局携带二阶火系法器，可点燃地面",
	},
	{
		.category = FatePurchase::CompanionBeast,
		.cost = 30,
		.is_beast = true,
		.beast = Species::LuShu,
		.name = "幼年鹿蜀",
		.note = "提供移动回血光环",
	},
	{
		.category = FatePurchase::CompanionBeast,
		.cost = 30,
		.is_beast = true,
		.beast = Species::Jiao,
		.name = "幼年狡",
		.note = "提供高额闪避与侦察视野",
	},
}};

[[nodiscard]] constexpr const FateOptionDef& fate_option(std::size_t index) noexcept {
	return FATE_OPTION_DEFS[index];
}

[[nodiscard]] consteval bool validate_scale_defs() noexcept {
	if (SCALE_DEFS.size() != SCALE_COUNT || STARTER_KITS.size() != STARTER_KIT_COUNT) {
		return false;
	}
	for (std::size_t i = 0; i < SCALE_DEFS.size(); ++i) {
		const ScaleDef& def = SCALE_DEFS[i];
		if (static_cast<std::size_t>(def.id) != i) {
			return false;
		}
		if (def.pop_min == 0 || def.pop_min > def.pop_max) {
			return false;
		}
		if (def.fate_cost < 0 || def.fate_cost > static_cast<int16_t>(DEFAULT_FATE_POINTS)) {
			return false;
		}
		if (def.fate_refund < 0 || def.fate_refund > static_cast<int16_t>(DEFAULT_FATE_POINTS)) {
			return false;
		}
		if (def.threat_attraction < 200 || def.threat_attraction > 2500) {
			return false;
		}
		if (static_cast<std::size_t>(def.kit) >= STARTER_KIT_COUNT) {
			return false;
		}
	}
	// Only the smallest tier refunds fate; only the largest forces a yao probe.
	if (SCALE_DEFS[static_cast<std::size_t>(Scale::EmberExiles)].fate_refund == 0) {
		return false;
	}
	for (std::size_t i = 1; i < SCALE_DEFS.size(); ++i) {
		if (SCALE_DEFS[i].fate_refund != 0) {
			return false;
		}
	}
	if (SCALE_DEFS[static_cast<std::size_t>(Scale::GreatMigration)].forced_yao_probe_day != 15) {
		return false;
	}
	// Threat attraction must rise with tribe size.
	for (std::size_t i = 1; i < SCALE_DEFS.size(); ++i) {
		if (SCALE_DEFS[i].threat_attraction <= SCALE_DEFS[i - 1].threat_attraction) {
			return false;
		}
	}
	// Kits: id matches slot, compact slots, non-zero counts only in used slots.
	for (std::size_t i = 0; i < STARTER_KITS.size(); ++i) {
		const StarterKit& kit = STARTER_KITS[i];
		if (static_cast<std::size_t>(kit.id) != i) {
			return false;
		}
		if (kit.building_count > STARTER_BUILDING_SLOTS) {
			return false;
		}
		for (std::size_t slot = 0; slot < STARTER_BUILDING_SLOTS; ++slot) {
			const bool used = slot < kit.building_count;
			if (used && kit.buildings[slot].count == 0) {
				return false;
			}
			if (!used && kit.buildings[slot].count != 0) {
				return false;
			}
		}
		if (kit.resource_count == 0 || kit.resource_count > STARTER_RESOURCE_SLOTS) {
			return false;
		}
		for (std::size_t slot = 0; slot < STARTER_RESOURCE_SLOTS; ++slot) {
			if (static_cast<std::size_t>(kit.resources[slot].kind) >= static_cast<std::size_t>(ResourceKind::Count)) {
				return false;
			}
		}
		// No duplicate building kinds inside one kit.
		for (std::size_t a = 0; a < kit.building_count; ++a) {
			for (std::size_t b = a + 1; b < kit.building_count; ++b) {
				if (kit.buildings[a].building == kit.buildings[b].building) {
					return false;
				}
			}
		}
	}
	// 火种流亡者：无固定建筑但有篝火推车。
	const StarterKit& exiles = STARTER_KITS[static_cast<std::size_t>(StarterKitId::ExilesFirepit)];
	if (!exiles.mobile_firepit || exiles.building_count != 0) {
		return false;
	}
	// Fate options: cost inside the documented bands, beasts must be flagged.
	if (FATE_OPTION_DEFS.size() != 8) {
		return false;
	}
	for (const FateOptionDef& option : FATE_OPTION_DEFS) {
		switch (option.category) {
			case FatePurchase::ChiefTrait:
				if (option.cost < 20 || option.cost > 35) {
					return false;
				}
				if (option.is_beast) {
					return false;
				}
				break;
			case FatePurchase::AncestralRelic:
				if (option.cost < 15 || option.cost > 30) {
					return false;
				}
				if (option.is_beast) {
					return false;
				}
				break;
			case FatePurchase::CompanionBeast:
				if (option.cost != 30 || !option.is_beast) {
					return false;
				}
				if (static_cast<std::size_t>(option.beast) >= static_cast<std::size_t>(Species::Count)) {
					return false;
				}
				break;
			default:
				return false;
		}
	}
	return true;
}

static_assert(validate_scale_defs());

} // namespace core::data
