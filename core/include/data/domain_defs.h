#pragma once

// 五大出生域 + 出生点保底模板 (plan §2.1, design doc §2.1/§2.2).
//
// The Spawn Guarantee Validator (world/spawn_guarantee.h, P1.2) consumes
// SPAWN_TEMPLATES: every hard requirement is a non-zero field, and a candidate
// spawn point must satisfy all of them before the settlement is placed.

#include "data/defs_common.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core::data {

enum class SpawnTemplateId : uint8_t {
	PlainsRiver = 0,     // 沃野平原：3 格内淡水河 + ≥4 格肥沃黑土 + 半径 8 无妖王
	ForestValley = 1,    // 苍莽山林：三面环山谷地，出口 1~2 格宽，谷内山泉 + 露天石/铜矿
	MarshIsland = 2,     // 天堑大泽：湖心岛/沙洲，浅水鱼群与芦苇
	VeinSanctuary = 3,   // 先天灵脉：半径 2 格上古结界 + 每日灵草
	BlightRelics = 4,    // 荒原瘴渊：5 格内 3 处古战场遗骸 + 1 处地热温泉眼
	Count = 5,
};

struct SpawnTemplate {
	SpawnTemplateId id{};
	std::string_view name{};
	// 沃野
	uint8_t river_within{};          // 0 = 不要求；否则半径内必须有淡水
	uint8_t fertile_tiles_within{};  // 半径内肥沃黑土格数下限
	uint8_t fertile_radius{};
	uint8_t no_yao_radius{};         // 半径内不得有妖王（0 = 无要求）
	// 山林
	bool needs_valley{};
	uint8_t valley_exit_min{}; // 谷口宽度下限（格）
	uint8_t valley_exit_max{}; // 谷口宽度上限（格）
	uint8_t spring_within{};
	uint8_t ore_within{};
	// 大泽
	bool needs_island{};
	uint8_t fish_reed_tiles{}; // 浅水鱼群 + 芦苇格数下限
	// 灵脉
	uint8_t sanctuary_radius{};         // 上古结界半径（大型妖兽不主动进入）
	uint8_t sanctuary_herbs_per_day{};  // 结界内每日刷新的低阶灵草
	// 瘴渊
	uint8_t relic_sites_within{}; // 古战场遗骸数量下限
	uint8_t relic_radius{};
	uint8_t hot_spring_within{};
	std::string_view note{};
};

inline constexpr std::size_t SPAWN_TEMPLATE_COUNT = static_cast<std::size_t>(SpawnTemplateId::Count);

inline constexpr std::array<SpawnTemplate, SPAWN_TEMPLATE_COUNT> SPAWN_TEMPLATES = {{
	{
		.id = SpawnTemplateId::PlainsRiver,
		.name = "河畔沃野",
		.river_within = 3,
		.fertile_tiles_within = 4,
		.fertile_radius = 3,
		.no_yao_radius = 8,
		.note = "农耕爆铺流：先点农耕与木栅，开河畔田，民兵清食草兽，先遣扩张",
	},
	{
		.id = SpawnTemplateId::ForestValley,
		.name = "环山谷地",
		.river_within = 0,
		.fertile_tiles_within = 0,
		.fertile_radius = 0,
		.no_yao_radius = 0,
		.needs_valley = true,
		.valley_exit_min = 1,
		.valley_exit_max = 2,
		.spring_within = 2,
		.ore_within = 3,
		.note = "地形卡位与游击狩猎流：谷口哨卡堵路，高地森林白嫖凶兽，梯田与机关陷阱",
	},
	{
		.id = SpawnTemplateId::MarshIsland,
		.name = "湖心沙洲",
		.river_within = 0,
		.fertile_tiles_within = 0,
		.fertile_radius = 0,
		.no_yao_radius = 0,
		.needs_island = true,
		.fish_reed_tiles = 6,
		.note = "水战控场与毒瘴借刀流：浅滩渔网保粮，长柄鱼叉与毒矛风筝渡水猛兽，独木舟远征",
	},
	{
		.id = SpawnTemplateId::VeinSanctuary,
		.name = "上古结界",
		.river_within = 0,
		.fertile_tiles_within = 0,
		.fertile_radius = 0,
		.no_yao_radius = 0,
		.sanctuary_radius = 2,
		.sanctuary_herbs_per_day = 2,
		.note = "精英斩首与以灵养战流：稳守结界速点引气入体与妖骨巫杖，精锐小队打闪击战",
	},
	{
		.id = SpawnTemplateId::BlightRelics,
		.name = "古战场遗骸",
		.river_within = 0,
		.fertile_tiles_within = 0,
		.fertile_radius = 0,
		.no_yao_radius = 0,
		.relic_sites_within = 3,
		.relic_radius = 5,
		.hot_spring_within = 5,
		.note = "捡尸拾荒与煞气淬体流：挖遗骸换上古残兵与肉干，煞区主场，食肉饮血",
	},
}};

struct SpeciesWeight {
	Species species{};
	uint16_t weight{}; // 0 = 该域不生成
};

// 8 slots per domain; unused slots carry weight 0. `fauna_count` is the number
// of meaningful entries so the AI/eco layer never has to test the weights.
inline constexpr std::size_t DOMAIN_FAUNA_SLOTS = 8;

struct DomainDef {
	Domain id{};
	std::string_view name{};         // 沃野平原
	std::string_view ancient_name{}; // 有莘之野
	uint8_t stars{};                 // 难度星级 1..5
	uint16_t base_qi{};              // 灵气初值 0..100
	uint16_t base_blight{};          // 煞气初值 0..100
	Bloodline innate_bloodline{};
	SpawnTemplateId spawn_template{};
	uint8_t fauna_count{};
	std::array<SpeciesWeight, DOMAIN_FAUNA_SLOTS> fauna{};
	std::string_view terrain_text{};
	std::string_view threat_text{};
	std::string_view strategy_text{};
};

inline constexpr std::size_t DOMAIN_COUNT = static_cast<std::size_t>(Domain::Count);

inline constexpr std::array<DomainDef, DOMAIN_COUNT> DOMAIN_DEFS = {{
	{
		.id = Domain::FertilePlains,
		.name = "沃野平原",
		.ancient_name = "有莘之野",
		.stars = 1,
		.base_qi = 50,
		.base_blight = 5,
		.innate_bloodline = Bloodline::ShenNongHerbBody,
		.spawn_template = SpawnTemplateId::PlainsRiver,
		.fauna_count = 3,
		.fauna = {{
			{.species = Species::LuShu, .weight = 30},
			{.species = Species::Jiao, .weight = 26},
			{.species = Species::Bo, .weight = 24},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
		}},
		.terrain_text = "地势平坦，河流纵横，野果与禾苗丰富",
		.threat_text = "缺乏天然屏障，四战之地，中期易遭掠食兽群与敌对部落围攻",
		.strategy_text = "农耕爆铺流",
	},
	{
		.id = Domain::VerdantForest,
		.name = "苍莽山林",
		.ancient_name = "青丘 / 苍梧",
		.stars = 2,
		.base_qi = 65,
		.base_blight = 12, // Q01: 基线未给定，暂定 12
		.innate_bloodline = Bloodline::MountainApeStep,
		.spawn_template = SpawnTemplateId::ForestValley,
		.fauna_count = 8,
		.fauna = {{
			{.species = Species::QianYang, .weight = 24},
			{.species = Species::Qu, .weight = 18},
			{.species = Species::Jiao, .weight = 12},
			{.species = Species::Zheng, .weight = 14},
			{.species = Species::GuDiao, .weight = 10},
			{.species = Species::LiLi, .weight = 8},
			{.species = Species::QiongQi, .weight = 4},
			{.species = Species::BaShe, .weight = 4},
		}},
		.terrain_text = "崇山峻岭，古木参天，多隐蔽山谷与矿脉",
		.threat_text = "耕地稀少，纯靠采集难以支撑大人口；深处潜伏伏击型凶兽",
		.strategy_text = "地形卡位与游击狩猎流",
	},
	{
		.id = Domain::GreatMarsh,
		.name = "天堑大泽",
		.ancient_name = "云梦 / 雷泽",
		.stars = 3,
		.base_qi = 60,
		.base_blight = 25,
		.innate_bloodline = Bloodline::FloodDragonVein,
		.spawn_template = SpawnTemplateId::MarshIsland,
		.fauna_count = 6,
		.fauna = {{
			{.species = Species::XuanGui, .weight = 26},
			{.species = Species::FuZhu, .weight = 22},
			{.species = Species::GuDiao, .weight = 10},
			{.species = Species::ShengYu, .weight = 18},
			{.species = Species::KuiNiu, .weight = 8},
			{.species = Species::BaShe, .weight = 10},
			{.species = Species::XuanGui, .weight = 0},
			{.species = Species::XuanGui, .weight = 0},
		}},
		.terrain_text = "湖泊沼泽密布，水道纵横，水产极丰",
		.threat_text = "陆地建筑空间受限，通行依赖舟楫与木栈道；深处盘踞剧毒水妖与两栖巨兽",
		.strategy_text = "水战控场与毒瘴借刀流",
	},
	{
		.id = Domain::SpiritVein,
		.name = "先天灵脉",
		.ancient_name = "昆仑之墟",
		.stars = 4,
		.base_qi = 90,
		.base_blight = 2, // Q01: 基线未给定，暂定 2
		.innate_bloodline = Bloodline::InnateDaoFetus,
		.spawn_template = SpawnTemplateId::VeinSanctuary,
		.fauna_count = 3,
		.fauna = {{
			{.species = Species::LuShu, .weight = 40},
			{.species = Species::FuZhu, .weight = 30},
			{.species = Species::NineTailFox, .weight = 6},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
			{.species = Species::LuShu, .weight = 0},
		}},
		.terrain_text = "灵气浓稠如雾，奇花异草遍地，天材地宝刷新率极高，地势高寒",
		.threat_text = "怀璧其罪：高灵气吸引强大灵兽与贪婪妖王，几乎无弱小野怪过渡",
		.strategy_text = "精英斩首与以灵养战流",
	},
	{
		.id = Domain::BlightWaste,
		.name = "荒原瘴渊",
		.ancient_name = "黑山 / 归墟边缘",
		.stars = 5,
		.base_qi = 15,
		.base_blight = 55,
		.innate_bloodline = Bloodline::SavageBlightBody,
		.spawn_template = SpawnTemplateId::BlightRelics,
		.fauna_count = 8,
		.fauna = {{
			{.species = Species::Qu, .weight = 14},
			{.species = Species::Zheng, .weight = 10},
			{.species = Species::BiFang, .weight = 22},
			{.species = Species::YongHe, .weight = 20},
			{.species = Species::ZhuHuai, .weight = 18},
			{.species = Species::QiongQi, .weight = 6},
			{.species = Species::TaoTie, .weight = 6},
			{.species = Species::HuoDou, .weight = 14},
		}},
		.terrain_text = "焦土裂谷，赤地千里，多陨铁与兽骨",
		.threat_text = "极度缺水缺粮，植被几乎无法自然生长，四周游荡狂暴的煞化凶兽",
		.strategy_text = "捡尸拾荒与煞气淬体流",
	},
}};

[[nodiscard]] constexpr const DomainDef& domain_def(Domain domain) noexcept {
	return DOMAIN_DEFS[static_cast<std::size_t>(domain)];
}

[[nodiscard]] constexpr const SpawnTemplate& spawn_template(SpawnTemplateId template_id) noexcept {
	return SPAWN_TEMPLATES[static_cast<std::size_t>(template_id)];
}

[[nodiscard]] consteval bool validate_domain_defs() noexcept {
	if (DOMAIN_DEFS.size() != DOMAIN_COUNT || SPAWN_TEMPLATES.size() != SPAWN_TEMPLATE_COUNT) {
		return false;
	}
	for (std::size_t i = 0; i < DOMAIN_DEFS.size(); ++i) {
		const DomainDef& domain = DOMAIN_DEFS[i];
		if (static_cast<std::size_t>(domain.id) != i) {
			return false;
		}
		if (domain.stars < 1 || domain.stars > 5) {
			return false;
		}
		if (domain.base_qi > 100 || domain.base_blight > 100) {
			return false;
		}
		if (domain.innate_bloodline == Bloodline::None) {
			return false;
		}
		if (static_cast<std::size_t>(domain.spawn_template) >= SPAWN_TEMPLATE_COUNT) {
			return false;
		}
		if (domain.fauna_count == 0 || domain.fauna_count > DOMAIN_FAUNA_SLOTS) {
			return false;
		}
		// Meaningful fauna slots come first, then zero-weight padding.
		for (std::size_t slot = 0; slot < DOMAIN_FAUNA_SLOTS; ++slot) {
			const bool meaningful = slot < domain.fauna_count;
			const SpeciesWeight& entry = domain.fauna[slot];
			if (meaningful) {
				if (entry.weight == 0) {
					return false;
				}
				if (static_cast<std::size_t>(entry.species) >= static_cast<std::size_t>(Species::Count)) {
					return false;
				}
			} else if (entry.weight != 0) {
				return false;
			}
		}
	}
	for (std::size_t i = 0; i < SPAWN_TEMPLATES.size(); ++i) {
		if (static_cast<std::size_t>(SPAWN_TEMPLATES[i].id) != i) {
			return false;
		}
	}
	// Difficulty stars must be unique and cover 1..5 (one domain per tier).
	for (std::size_t i = 0; i < DOMAIN_DEFS.size(); ++i) {
		for (std::size_t j = i + 1; j < DOMAIN_DEFS.size(); ++j) {
			if (DOMAIN_DEFS[i].stars == DOMAIN_DEFS[j].stars) {
				return false;
			}
		}
	}
	return true;
}

static_assert(validate_domain_defs());

} // namespace core::data
