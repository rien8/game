#pragma once

// P2.7 锻造配方 / 兽纹 / 物种→尤里卡科技映射（流 C；plan §2.5 夺能闭环、§4.5 科技与尤里卡）.
//
// 本头文件只含 constexpr 数据表与编译期校验，运行时结算在 tribe/loot_flow.cpp。
// 三张表分别回答三个问题：
//   1) FORGE_RECIPES   —— 百工坊把「兽材 + 战略物资」锻成什么成品（Item）；
//   2) BEAST_PATTERNS  —— 击杀妖王/灾厄后能铭刻哪一种兽纹（skill_defs.h 的 SkillId）；
//   3) SPECIES_EUREKA  —— 首次击杀某物种时给哪个科技一次性文化进度（Q15 单槽位）。
//
// 数据约束（validate_*() 在编译期守住，P1.1 数据门同款写法）：
//   * ForgeRecipe：output 必须是合法 Item，input_kind/extra_input_kind 必须是合法
//     ItemKind，input_amount >= 1，extra_amount == 0 时表示不需要额外材料（此时
//     extra_input_kind 被忽略），required_building / required_tech 必须是合法枚举，
//     labor_days > 0；表里必须同时出现初级工坊与百工坊两种建筑；
//   * BeastPattern：只收妖王（tier=2）与灾厄（tier=3），每只高阶兽至多一条，
//     妖王/灾厄必须全覆盖（对应 plan §2.5「兽纹临时增益」）；
//   * SpeciesEureka：与 SPECIES_DEFS 一一对应（species == 表下标），24 种全覆盖，
//     culture > 0 且不超过对应科技成本；时代分档与物种阶位匹配：
//       祥兽 → 蒙昧/薪火（T1/T2），凶兽 → 薪火/戮妖（T2/T3），
//       妖王 → 戮妖/神话（T3/T4），灾厄 → 神话（T4）。
//
// 契约缺口（P2.7 汇报里单列，本模块不自行发明）：
//   * ItemKind 是「物品大类」（兽材/草药/口粮/药剂/天财/战利品/锻造材料 共 7 类），
//     无法表达 骨/角/鳞/羽/筋/血/核 这种具体部位；因此配方输入用 ItemKind::BeastMaterial
//     表示「任意兽材」，具体部位由 loot_flow 的 roll_loot 决定、再由装备/血脉系统消费。
//     若后续要求配方绑定具体部位，需要给 ForgeRecipe 增补 Item 字段（改冻结数据表）。
//   * Item 表没有武器/防具条目（装备在 weapon_defs.h 的 Weapon 域），所以本表产出只能是
//     既有的材料/消耗品 Item（兽皮/皮革、灵膏、肉干、兽核、青铜锭、陨铁）。
//     真正的「武器锻造」需要 Item 表或 ForgeRecipe.output 的类型先升级。
//   * ForgeRecipe 没有战略资源字段（ResourceKind），因为 spec 冻结的字段只有 ItemKind；
//     「兽材 + 战略资源」里的战略资源用 ItemKind::CraftMaterial / Herb / Food / Treasure
//     这些物品大类代替，真正的 ResourceKind 消耗由聚落库存层另算。
//
// 选择口径：forge_item 按表序返回「第一个材料够 + 建筑在场 + 科技点亮」的配方，
// 所以表序即优先级（高阶/高价值配方在前，低阶保底配方在后）。

#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/item_defs.h"
#include "data/skill_defs.h"
#include "data/species_defs.h"
#include "data/tech_defs.h"

#include <array>
#include <cstddef>
#include <cstdint>

namespace core::data {

// --- 锻造配方 ---------------------------------------------------------------

// 配方：耗费 input_amount 个 input_kind，外加 extra_amount 个 extra_input_kind；
// extra_amount == 0 表示不需要额外材料（extra_input_kind 的值被忽略）。
struct ForgeRecipe {
	Item output{};
	ItemKind input_kind{};
	uint8_t input_amount{};        // 消耗的兽材数量
	ItemKind extra_input_kind{};   // 额外材料类别（可为占位 = BeastMaterial）
	uint8_t extra_amount{};        // 额外材料数量（0 = 不需要）
	Building required_building{Building::PrimitiveWorkshop};
	uint16_t labor_days{};         // 工日
	Tech required_tech{};
};

inline constexpr std::size_t FORGE_RECIPE_COUNT = 12;

// 表序 = forge_item 的优先级：高阶/高价值成品在前，低阶保底配方在后。
// 初级工坊（PrimitiveWorkshop）做皮/药/口粮，百工坊（BloomeryForge）做冶炼与高阶材料。
inline constexpr std::array<ForgeRecipe, FORGE_RECIPE_COUNT> FORGE_RECIPES = {{
	// 陨铁：4 兽材 + 2 锻造材料，百工坊 T4 陨铁融魂。裂风弑神戟 / 陨锋芒弩的素材。
	{
		.output = Item::MeteoricIron,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 4,
		.extra_input_kind = ItemKind::CraftMaterial,
		.extra_amount = 2,
		.required_building = Building::BloomeryForge,
		.labor_days = 5,
		.required_tech = Tech::MeteoricSoulforge,
	},
	// 兽核：3 兽材 + 1 天材地宝，百工坊祭骨炼魄把兽魄凝成内丹（陨铁融魂的副产物）。
	{
		.output = Item::BeastCore,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 3,
		.extra_input_kind = ItemKind::Treasure,
		.extra_amount = 1,
		.required_building = Building::BloomeryForge,
		.labor_days = 3,
		.required_tech = Tech::BoneSoulRitual,
	},
	// 灵膏（精炼）：3 兽材 + 2 草药，百工坊灵植培育后的批量炼药。
	{
		.output = Item::SpiritPaste,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 3,
		.extra_input_kind = ItemKind::Herb,
		.extra_amount = 2,
		.required_building = Building::BloomeryForge,
		.labor_days = 2,
		.required_tech = Tech::SpiritCultivation,
	},
	// 青铜锭：3 兽材 + 1 锻造材料，百工坊青铜冶铸的制式军备素材。
	{
		.output = Item::BronzeIngot,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 3,
		.extra_input_kind = ItemKind::CraftMaterial,
		.extra_amount = 1,
		.required_building = Building::BloomeryForge,
		.labor_days = 3,
		.required_tech = Tech::BronzeCasting,
	},
	// 兽皮（精制）：3 兽材 + 1 锻造材料，百工坊兽骨剥制工艺鞣制皮甲料。
	{
		.output = Item::BeastHide,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 3,
		.extra_input_kind = ItemKind::CraftMaterial,
		.extra_amount = 1,
		.required_building = Building::BloomeryForge,
		.labor_days = 2,
		.required_tech = Tech::BoneCarving,
	},
	// 灵膏：2 兽血兽材 + 1 草药，初级工坊采集辨毒后即可炼药（前期主力恢复品）。
	{
		.output = Item::SpiritPaste,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 2,
		.extra_input_kind = ItemKind::Herb,
		.extra_amount = 1,
		.required_building = Building::PrimitiveWorkshop,
		.labor_days = 2,
		.required_tech = Tech::HerbIdentification,
	},
	// 兽皮：2 兽材，初级工坊燧石打制的高效保底配方（最早可用的锻造产物）。
	{
		.output = Item::BeastHide,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 2,
		.extra_input_kind = ItemKind::BeastMaterial,
		.extra_amount = 0,
		.required_building = Building::PrimitiveWorkshop,
		.labor_days = 1,
		.required_tech = Tech::FlintKnapping,
	},
	// 肉干：2 兽材 + 1 口粮，初级工坊篝火祭祀的熏制处理（远征口粮）。
	{
		.output = Item::DriedMeat,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 2,
		.extra_input_kind = ItemKind::Food,
		.extra_amount = 1,
		.required_building = Building::PrimitiveWorkshop,
		.labor_days = 1,
		.required_tech = Tech::CampfireRitual,
	},
	// 肉干（批量）：3 兽材，初级工坊刀耕火种后的大宗熏肉。
	{
		.output = Item::DriedMeat,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 3,
		.extra_input_kind = ItemKind::BeastMaterial,
		.extra_amount = 0,
		.required_building = Building::PrimitiveWorkshop,
		.labor_days = 1,
		.required_tech = Tech::SlashAndBurn,
	},
	// 干粮：1 兽材 + 2 口粮，把猎获混入谷物的随军干粮。
	{
		.output = Item::RationGrain,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 1,
		.extra_input_kind = ItemKind::Food,
		.extra_amount = 2,
		.required_building = Building::PrimitiveWorkshop,
		.labor_days = 1,
		.required_tech = Tech::SlashAndBurn,
	},
	// 兽皮（批量）：4 兽材，百工坊骨器工艺的大宗皮革加工。
	{
		.output = Item::BeastHide,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 4,
		.extra_input_kind = ItemKind::BeastMaterial,
		.extra_amount = 0,
		.required_building = Building::BloomeryForge,
		.labor_days = 2,
		.required_tech = Tech::BoneCarving,
	},
	// 陨铁（低阶）：2 兽材 + 1 锻造材料，百工坊陨铁融魂的试作配方。
	{
		.output = Item::MeteoricIron,
		.input_kind = ItemKind::BeastMaterial,
		.input_amount = 2,
		.extra_input_kind = ItemKind::CraftMaterial,
		.extra_amount = 1,
		.required_building = Building::BloomeryForge,
		.labor_days = 4,
		.required_tech = Tech::MeteoricSoulforge,
	},
}};

// --- 兽纹（击杀妖王/灾厄后的临时增益，plan §2.5 夺能闭环第 2 条用途）---------

// granted_skill 是 skill_defs.h 的 SkillId 原值（spec 要求 uint32_t，避免与
// Item / LootKind 的 8 位枚举混用）；required_tier 是 BeastTier 的原值（妖王=2、灾厄=3）。
struct BeastPattern {
	Species species{};
	uint32_t granted_skill{0};
	uint8_t required_tier{0};
};

inline constexpr std::size_t BEAST_PATTERN_COUNT = 10;

// 6 妖王 + 4 灾厄全覆盖；兽纹技能优先取该兽的招牌战技（见 skill_defs.h 神兵绝技段）。
inline constexpr std::array<BeastPattern, BEAST_PATTERN_COUNT> BEAST_PATTERNS = {{
	{.species = Species::QiongQi, .granted_skill = static_cast<uint32_t>(Skill::GaleRend), .required_tier = static_cast<uint8_t>(BeastTier::YaoKing)},
	{.species = Species::NineTailFox, .granted_skill = static_cast<uint32_t>(Skill::FoxFireCharm), .required_tier = static_cast<uint8_t>(BeastTier::YaoKing)},
	{.species = Species::TaoTie, .granted_skill = static_cast<uint32_t>(Skill::DevourShield), .required_tier = static_cast<uint8_t>(BeastTier::YaoKing)},
	{.species = Species::KuiNiu, .granted_skill = static_cast<uint32_t>(Skill::ThunderDrum), .required_tier = static_cast<uint8_t>(BeastTier::YaoKing)},
	{.species = Species::BaShe, .granted_skill = static_cast<uint32_t>(Skill::SoulPierce), .required_tier = static_cast<uint8_t>(BeastTier::YaoKing)},
	{.species = Species::HuoDou, .granted_skill = static_cast<uint32_t>(Skill::LavaSurge), .required_tier = static_cast<uint8_t>(BeastTier::YaoKing)},
	{.species = Species::XiangLiu, .granted_skill = static_cast<uint32_t>(Skill::NineHeadBite), .required_tier = static_cast<uint8_t>(BeastTier::Calamity)},
	{.species = Species::ZhuYin, .granted_skill = static_cast<uint32_t>(Skill::SunMoonCycle), .required_tier = static_cast<uint8_t>(BeastTier::Calamity)},
	{.species = Species::JiMeng, .granted_skill = static_cast<uint32_t>(Skill::TidalSweep), .required_tier = static_cast<uint8_t>(BeastTier::Calamity)},
	{.species = Species::Fei, .granted_skill = static_cast<uint32_t>(Skill::PoisonMist), .required_tier = static_cast<uint8_t>(BeastTier::Calamity)},
}};

// --- 物种→尤里卡科技 --------------------------------------------------------

// 首次击杀（previous_kills == 0）时给该科技一次性 culture 点研究进度（绝对点数，
// 不是 research.h 的 EUREKA_BONUS_PER_MILLE 百分比；Q15 单槽位由 apply_eureka 处理）。
struct SpeciesEureka {
	Species species{};
	Tech tech{};
	uint16_t culture{0};
};

inline constexpr std::size_t SPECIES_EUREKA_COUNT = static_cast<std::size_t>(Species::Count);

// 24 种与 SPECIES_DEFS 一一对应；culture 按阶位分档（祥 15 / 凶 25 / 妖王 50 / 灾厄 80），
// 18 项科技全部被至少一个物种覆盖，保证首杀任何在研科技都有机会吃到加速。
inline constexpr std::array<SpeciesEureka, SPECIES_EUREKA_COUNT> SPECIES_EUREKA = {{
	// 祥兽：T1/T2 基础科技
	{.species = Species::LuShu, .tech = Tech::CampfireRitual, .culture = 15},
	{.species = Species::QianYang, .tech = Tech::FlintKnapping, .culture = 15},
	{.species = Species::Qu, .tech = Tech::HerbIdentification, .culture = 15},
	{.species = Species::Jiao, .tech = Tech::Wheelbarrow, .culture = 15},
	{.species = Species::XuanGui, .tech = Tech::Palisade, .culture = 15},
	{.species = Species::FuZhu, .tech = Tech::DugoutCanoe, .culture = 15},
	// 凶兽：T2/T3 中段科技
	{.species = Species::Zheng, .tech = Tech::BeastBloodTattoo, .culture = 25},
	{.species = Species::GuDiao, .tech = Tech::BoneCarving, .culture = 25},
	{.species = Species::Bo, .tech = Tech::Watchtower, .culture = 25},
	{.species = Species::LiLi, .tech = Tech::PostRoads, .culture = 25},
	{.species = Species::BiFang, .tech = Tech::SlashAndBurn, .culture = 25},
	{.species = Species::ShengYu, .tech = Tech::SpiritCultivation, .culture = 25},
	{.species = Species::YongHe, .tech = Tech::BoneSoulRitual, .culture = 25},
	{.species = Species::ZhuHuai, .tech = Tech::BronzeCasting, .culture = 25},
	// 妖王：T3/T4 高阶科技
	{.species = Species::QiongQi, .tech = Tech::MeteoricSoulforge, .culture = 50},
	{.species = Species::NineTailFox, .tech = Tech::BloodlineFusion, .culture = 50},
	{.species = Species::TaoTie, .tech = Tech::MegalithFortress, .culture = 50},
	{.species = Species::KuiNiu, .tech = Tech::BoneSoulRitual, .culture = 50},
	{.species = Species::BaShe, .tech = Tech::BeastDomestication, .culture = 50},
	{.species = Species::HuoDou, .tech = Tech::BronzeCasting, .culture = 50},
	// 灾厄：T4 神话科技
	{.species = Species::XiangLiu, .tech = Tech::MeteoricSoulforge, .culture = 80},
	{.species = Species::ZhuYin, .tech = Tech::BloodlineFusion, .culture = 80},
	{.species = Species::JiMeng, .tech = Tech::MegalithFortress, .culture = 80},
	{.species = Species::Fei, .tech = Tech::BeastDomestication, .culture = 80},
}};

// --- 编译期校验门 -----------------------------------------------------------

[[nodiscard]] consteval bool validate_forge_recipes() noexcept {
	if (FORGE_RECIPES.size() != FORGE_RECIPE_COUNT || FORGE_RECIPE_COUNT < 10u) {
		return false;
	}
	bool has_primitive_workshop = false;
	bool has_bloomery_forge = false;
	for (const ForgeRecipe& recipe : FORGE_RECIPES) {
		if (static_cast<std::size_t>(recipe.output) >= ITEM_COUNT) {
			return false; // 成品必须存在
		}
		if (static_cast<std::size_t>(recipe.input_kind) >= static_cast<std::size_t>(ItemKind::Count)) {
			return false; // 输入大类必须存在
		}
		if (recipe.input_amount == 0) {
			return false;
		}
		if (static_cast<std::size_t>(recipe.required_building) >= static_cast<std::size_t>(Building::Count)) {
			return false;
		}
		if (static_cast<std::size_t>(recipe.required_tech) >= static_cast<std::size_t>(Tech::Count)) {
			return false;
		}
		if (recipe.labor_days == 0) {
			return false;
		}
		if (recipe.extra_amount > 0) {
			if (static_cast<std::size_t>(recipe.extra_input_kind) >= static_cast<std::size_t>(ItemKind::Count)) {
				return false;
			}
			if (recipe.extra_input_kind == recipe.input_kind) {
				return false; // 额外材料必须是另一大类，避免同类别重复计数
			}
		}
		if (recipe.required_building == Building::PrimitiveWorkshop) {
			has_primitive_workshop = true;
		}
		if (recipe.required_building == Building::BloomeryForge) {
			has_bloomery_forge = true;
		}
	}
	// 两种工坊都要有配方，保证 P2.7 的「建筑在场」校验两条分支都真实可达。
	return has_primitive_workshop && has_bloomery_forge;
}

static_assert(validate_forge_recipes());

[[nodiscard]] consteval bool validate_beast_patterns() noexcept {
	if (BEAST_PATTERNS.size() != BEAST_PATTERN_COUNT || BEAST_PATTERN_COUNT < 6u) {
		return false;
	}
	std::array<uint8_t, static_cast<std::size_t>(Species::Count)> seen{};
	for (const BeastPattern& pattern : BEAST_PATTERNS) {
		const std::size_t index = index_of(pattern.species);
		if (index >= static_cast<std::size_t>(Species::Count) || seen[index] != 0) {
			return false; // 物种必须合法且每只兽至多一条
		}
		seen[index] = 1;

		const SpeciesDef& def = species_def(pattern.species);
		if (def.tier != BeastTier::YaoKing && def.tier != BeastTier::Calamity) {
			return false; // 兽纹只给妖王/灾厄
		}
		if (pattern.required_tier != static_cast<uint8_t>(def.tier)) {
			return false; // 门槛必须等于该兽真实阶位
		}
		if (pattern.granted_skill >= static_cast<uint32_t>(SKILL_COUNT)) {
			return false; // 授予技能必须落在 skill_defs.h 的 Skill 表内
		}
	}
	// 妖王 6 种 + 灾厄 4 种必须全覆盖（plan §2.5 高阶兽都有兽纹）。
	for (std::size_t i = 0; i < SPECIES_DEFS.size(); ++i) {
		const BeastTier tier = SPECIES_DEFS[i].tier;
		if ((tier == BeastTier::YaoKing || tier == BeastTier::Calamity) && seen[i] == 0) {
			return false;
		}
	}
	return true;
}

static_assert(validate_beast_patterns());

[[nodiscard]] consteval bool validate_species_eureka() noexcept {
	if (SPECIES_EUREKA.size() != SPECIES_EUREKA_COUNT || SPECIES_EUREKA_COUNT != static_cast<std::size_t>(Species::Count)) {
		return false;
	}
	// 18 项科技全被覆盖，避免出现「某些在研科技永远吃不到首杀尤里卡」。
	std::array<uint8_t, static_cast<std::size_t>(Tech::Count)> tech_seen{};
	for (std::size_t i = 0; i < SPECIES_EUREKA.size(); ++i) {
		const SpeciesEureka& row = SPECIES_EUREKA[i];
		if (row.species != static_cast<Species>(i)) {
			return false; // 与 SPECIES_DEFS 一一对应
		}
		const std::size_t tech_index = index_of(row.tech);
		if (tech_index >= static_cast<std::size_t>(Tech::Count)) {
			return false;
		}
		if (row.culture == 0 || row.culture > TECH_DEFS[tech_index].cost) {
			return false; // 文化点必须在 (0, 科技成本] 内，单次尤里卡不能直接点亮科技
		}
		tech_seen[tech_index] = 1;

		// 时代分档与物种阶位匹配：强兽给高阶科技的起研加速，弱兽只给基础科技。
		const Era era = TECH_DEFS[tech_index].era;
		const BeastTier tier = species_def(row.species).tier;
		switch (tier) {
			case BeastTier::Auspicious:
				if (era != Era::Savage && era != Era::Kindling) {
					return false;
				}
				break;
			case BeastTier::Fierce:
				if (era != Era::Kindling && era != Era::BeastSlaying) {
					return false;
				}
				break;
			case BeastTier::YaoKing:
				if (era != Era::BeastSlaying && era != Era::Mythic) {
					return false;
				}
				break;
			case BeastTier::Calamity:
				if (era != Era::Mythic) {
					return false;
				}
				break;
			case BeastTier::Count:
				return false;
		}
	}
	for (const uint8_t seen : tech_seen) {
		if (seen == 0) {
			return false;
		}
	}
	return true;
}

static_assert(validate_species_eureka());

} // namespace core::data
