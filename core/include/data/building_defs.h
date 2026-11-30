#pragma once

// 建筑配置表（design doc §3.1 开局建筑、§4.2 领土与地块改良，plan §2.6 聚落）.
//
// 共 21 座，取自 open_questions Q04 点名的清单：
// 聚落核心 3（图腾柱 / 石砌大祭坛 / 青铜祖庙）+ 居住 2 + 仓储 2 + 生产 7 + 工艺 2 + 军事防御 5。
// 枚举顺序固定为「先核心后派生」：三个聚落核心占据下标 0..2，其余按类别排列。
//
// tier 对应科技时代（1 蒙昧 / 2 薪火 / 3 戮妖 / 4 神话），也是建筑的解锁门槛。
// 产出字段为「每天」数值；数值均为 P1.1 初始平衡值，统一在 P1.9 用 CLI key=value
// 覆盖扫参（open_questions Q03）。
//
// 已知留白：BuildingDef 没有储存容量字段，粮窖/粮仓的容量与腐坏减免由聚落库存规则
// 另行结算，本表只在 note 里标注用途；工坊/熔炉是消耗侧建筑，也没有对应的产出字段。

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core::data {

// 21 座建筑，下标即 BUILDING_DEFS 下标。
enum class Building : uint8_t {
	// --- 聚落核心（is_settlement_core，提供威望与领土加成）--------------------
	TotemPole = 0,             // 图腾柱（小型氏族开局）
	StoneAltar = 1,            // 石砌大祭坛（中型部族开局）
	BronzeAncestralTemple = 2, // 青铜祖庙（迁徙大部开局）
	// --- 居住 -----------------------------------------------------------------
	ThatchHut = 3,        // 茅草屋
	TimberStoneHouse = 4, // 木石民居
	// --- 仓储 -----------------------------------------------------------------
	SmallGrainPit = 5, // 小型粮窖
	Granary = 6,       // 粮仓
	// --- 生产（地块改良）------------------------------------------------------
	LumberCamp = 7,        // 伐木场
	Quarry = 8,            // 采石场
	HunterCamp = 9,        // 猎人营地
	Farmland = 10,         // 农田
	SpiritArrayNode = 11,  // 聚灵阵眼
	SpiritField = 12,      // 灵田
	MeteoriteMine = 13,    // 陨铁矿场
	// --- 工艺 -----------------------------------------------------------------
	PrimitiveWorkshop = 14, // 初级工坊
	BloomeryForge = 15,     // 熔炉 / 百工坊
	// --- 军事 / 防御 ----------------------------------------------------------
	WoodenPalisade = 16,     // 木栅栏
	Watchtower = 17,         // 瞭望哨塔
	TribulationPlatform = 18, // 渡劫台
	LightningWardTotem = 19, // 避雷图腾
	BeastPen = 20,           // 兽栏
	Count = 21,
};

[[nodiscard]] constexpr std::size_t index_of(Building value) noexcept {
	return static_cast<std::size_t>(value);
}

struct BuildingDef {
	Building id{};
	uint8_t tier{}; // 1..4，对应科技时代
	uint16_t cost_grain{};
	uint16_t cost_wood{};
	uint16_t cost_stone{};
	uint16_t cost_ore{};
	uint16_t build_days{};
	uint8_t worker_slots{};
	int16_t housing{};         // 人口容量
	int16_t grain_per_day{};
	int16_t wood_per_day{};
	int16_t stone_per_day{};
	int16_t ore_per_day{};
	int16_t spirit_per_day{};
	int16_t prestige_per_day{};
	uint8_t territory_bonus{}; // 领土半径加成 0..2
	bool is_settlement_core{}; // 是否为聚落中心建筑
	std::string_view name{};
	std::string_view note{}; // 一句话用途
};

inline constexpr std::array<BuildingDef, static_cast<std::size_t>(Building::Count)> BUILDING_DEFS = {{
	// --- 聚落核心 -------------------------------------------------------------
	BuildingDef{
		.id = Building::TotemPole,
		.tier = 1,
		.cost_grain = 15,
		.cost_wood = 30,
		.cost_stone = 10,
		.cost_ore = 0,
		.build_days = 2,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 2,
		.territory_bonus = 1,
		.is_settlement_core = true,
		.name = "图腾柱",
		.note = "聚落核心：威望 +2/天，领土半径 +1。",
	},
	BuildingDef{
		.id = Building::StoneAltar,
		.tier = 2,
		.cost_grain = 20,
		.cost_wood = 40,
		.cost_stone = 80,
		.cost_ore = 0,
		.build_days = 5,
		.worker_slots = 3,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 3,
		.territory_bonus = 2,
		.is_settlement_core = true,
		.name = "石砌大祭坛",
		.note = "聚落核心：威望 +3/天，领土半径 +2。",
	},
	BuildingDef{
		.id = Building::BronzeAncestralTemple,
		.tier = 3,
		.cost_grain = 40,
		.cost_wood = 80,
		.cost_stone = 200,
		.cost_ore = 120,
		.build_days = 12,
		.worker_slots = 4,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 4,
		.territory_bonus = 2,
		.is_settlement_core = true,
		.name = "青铜祖庙",
		.note = "聚落核心：威望 +4/天，领土半径 +2，文明点数产出枢纽。",
	},

	// --- 居住 -----------------------------------------------------------------
	BuildingDef{
		.id = Building::ThatchHut,
		.tier = 1,
		.cost_grain = 0,
		.cost_wood = 25,
		.cost_stone = 5,
		.cost_ore = 0,
		.build_days = 1,
		.worker_slots = 0,
		.housing = 4,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "茅草屋",
		.note = "基础居所：人口容量 +4。",
	},
	BuildingDef{
		.id = Building::TimberStoneHouse,
		.tier = 2,
		.cost_grain = 10,
		.cost_wood = 60,
		.cost_stone = 50,
		.cost_ore = 0,
		.build_days = 4,
		.worker_slots = 0,
		.housing = 8,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "木石民居",
		.note = "进阶居所：人口容量 +8。",
	},

	// --- 仓储 -----------------------------------------------------------------
	BuildingDef{
		.id = Building::SmallGrainPit,
		.tier = 1,
		.cost_grain = 5,
		.cost_wood = 20,
		.cost_stone = 15,
		.cost_ore = 0,
		.build_days = 2,
		.worker_slots = 1,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "小型粮窖",
		.note = "粮食储存：延缓粮秣腐坏（容量由聚落库存规则结算）。",
	},
	BuildingDef{
		.id = Building::Granary,
		.tier = 2,
		.cost_grain = 10,
		.cost_wood = 70,
		.cost_stone = 60,
		.cost_ore = 0,
		.build_days = 5,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "粮仓",
		.note = "大型粮食储存：显著延缓粮秣腐坏（容量由聚落库存规则结算）。",
	},

	// --- 生产（地块改良）------------------------------------------------------
	BuildingDef{
		.id = Building::LumberCamp,
		.tier = 1,
		.cost_grain = 0,
		.cost_wood = 30,
		.cost_stone = 10,
		.cost_ore = 0,
		.build_days = 2,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 3,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "伐木场",
		.note = "森林地块改良：木材 +3/天。",
	},
	BuildingDef{
		.id = Building::Quarry,
		.tier = 1,
		.cost_grain = 0,
		// P1.9 石料 bootstrap：采石场本身不消耗石料，否则初始包 10 石被伐木场吃光后永久死锁。
		.cost_wood = 30,
		.cost_stone = 0,
		.cost_ore = 0,
		.build_days = 2,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 2,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "采石场",
		.note = "山脉地块改良：石料 +2/天。",
	},
	BuildingDef{
		.id = Building::HunterCamp,
		.tier = 1,
		.cost_grain = 0,
		.cost_wood = 35,
		.cost_stone = 15,
		.cost_ore = 0,
		.build_days = 2,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 3, // P1.9：2 -> 3，让猎人营地在食物经济里能真正撑起人口
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "猎人营地",
		.note = "野兽边缘地块改良：自动捕获小型野味，粮食 +2/天。",
	},
	BuildingDef{
		.id = Building::Farmland,
		.tier = 2,
		.cost_grain = 10,
		.cost_wood = 60,
		.cost_stone = 40,
		.cost_ore = 0,
		.build_days = 4,
		.worker_slots = 3,
		.housing = 0,
		.grain_per_day = 4,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "农田",
		.note = "平原/河畔地块改良：粮食 +4/天（需刀耕火种）。",
	},
	BuildingDef{
		.id = Building::SpiritArrayNode,
		.tier = 2,
		.cost_grain = 20,
		.cost_wood = 50,
		.cost_stone = 70,
		.cost_ore = 0,
		.build_days = 6,
		.worker_slots = 1,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 2,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "聚灵阵眼",
		.note = "高灵气地块改良：灵石 +2/天。",
	},
	BuildingDef{
		.id = Building::SpiritField,
		.tier = 3,
		.cost_grain = 60,
		.cost_wood = 120,
		.cost_stone = 200,
		.cost_ore = 20,
		.build_days = 10,
		.worker_slots = 3,
		.housing = 0,
		.grain_per_day = 3,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 1,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "灵田",
		.note = "高灵气地块改良：灵草粮食 +3/天、灵石 +1/天（需灵植培育）。",
	},
	BuildingDef{
		.id = Building::MeteoriteMine,
		.tier = 3,
		.cost_grain = 50,
		.cost_wood = 150,
		.cost_stone = 180,
		.cost_ore = 20,
		.build_days = 12,
		.worker_slots = 3,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 2,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "陨铁矿场",
		.note = "荒原地块改良：矿石 +2/天（熔魂锻造另需百工 T4）。",
	},

	// --- 工艺 -----------------------------------------------------------------
	BuildingDef{
		.id = Building::PrimitiveWorkshop,
		.tier = 1,
		.cost_grain = 5,
		.cost_wood = 30,
		.cost_stone = 20,
		.cost_ore = 0,
		.build_days = 3,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "初级工坊",
		.note = "石器与骨器加工：解锁基础建造与装备制作。",
	},
	BuildingDef{
		.id = Building::BloomeryForge,
		.tier = 2,
		.cost_grain = 20,
		.cost_wood = 50,
		.cost_stone = 70,
		.cost_ore = 10,
		.build_days = 6,
		.worker_slots = 3,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "百工坊",
		.note = "熔炉与锻造：消耗矿石/兽材产出武器防具（消耗侧建筑）。",
	},

	// --- 军事 / 防御 ----------------------------------------------------------
	BuildingDef{
		.id = Building::WoodenPalisade,
		.tier = 1,
		.cost_grain = 0,
		.cost_wood = 40,
		.cost_stone = 0,
		.cost_ore = 0,
		.build_days = 2,
		.worker_slots = 0,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "木栅栏",
		.note = "简易木栅：提升聚落防御，延缓兽潮突入。",
	},
	BuildingDef{
		.id = Building::Watchtower,
		.tier = 2,
		.cost_grain = 0,
		.cost_wood = 80,
		.cost_stone = 50,
		.cost_ore = 0,
		.build_days = 4,
		.worker_slots = 1,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "瞭望哨塔",
		.note = "视野与预警：提前 5 天预警兽潮动向。",
	},
	BuildingDef{
		.id = Building::TribulationPlatform,
		.tier = 3,
		.cost_grain = 60,
		.cost_wood = 100,
		.cost_stone = 250,
		.cost_ore = 40,
		.build_days = 12,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "渡劫台",
		.note = "引雷渡劫场所：集中天雷，降低对聚落建筑的波及。",
	},
	BuildingDef{
		.id = Building::LightningWardTotem,
		.tier = 4,
		.cost_grain = 100,
		.cost_wood = 300,
		.cost_stone = 500,
		.cost_ore = 200,
		.build_days = 24,
		.worker_slots = 2,
		.housing = 0,
		.grain_per_day = 0,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 1,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "避雷图腾",
		.note = "辅助渡劫：为范围内族人分担天雷伤害（需血脉融魂阵）。",
	},
	BuildingDef{
		.id = Building::BeastPen,
		.tier = 4,
		.cost_grain = 150,
		.cost_wood = 400,
		.cost_stone = 300,
		.cost_ore = 100,
		.build_days = 20,
		.worker_slots = 4,
		.housing = 0,
		.grain_per_day = 2,
		.wood_per_day = 0,
		.stone_per_day = 0,
		.ore_per_day = 0,
		.spirit_per_day = 0,
		.prestige_per_day = 0,
		.territory_bonus = 0,
		.is_settlement_core = false,
		.name = "兽栏",
		.note = "驯养鹿蜀、羬羊：粮食 +2/天，并提供战棋坐骑（需异兽驯化）。",
	},
}};

// 表长必须等于枚举档位数，且落在设计文档点名的约 20 座区间内（P1.1 数据门）。
static_assert(BUILDING_DEFS.size() == static_cast<std::size_t>(Building::Count));
static_assert(BUILDING_DEFS.size() >= 18u && BUILDING_DEFS.size() <= 22u);

// 下标即 Building 的数值；非法枚举值夹取到首项，保持无异常且行为确定。
[[nodiscard]] constexpr const BuildingDef& building_def(Building building) noexcept {
	const std::size_t index = index_of(building);
	return BUILDING_DEFS[index < BUILDING_DEFS.size() ? index : 0u];
}

// 表的编译期校验门（P1.1 出口：ID 引用完整、区间合法、档位数与枚举一致）。
[[nodiscard]] consteval bool validate_building_defs() noexcept {
	constexpr std::size_t count = static_cast<std::size_t>(Building::Count);

	// 各时代造价合计与工期区间（P1.1 初始平衡值）。
	constexpr std::array<uint32_t, 4> cost_lo = {20u, 80u, 300u, 900u};
	constexpr std::array<uint32_t, 4> cost_hi = {60u, 150u, 500u, 1400u};
	constexpr std::array<uint8_t, 4> days_lo = {1u, 3u, 8u, 20u};
	constexpr std::array<uint8_t, 4> days_hi = {3u, 6u, 14u, 30u};

	std::array<bool, 4> tier_seen = {};  // 四个时代各至少一座
	std::array<bool, 5> produced = {};   // 粮/木/石/矿/灵石 各至少一条产出
	bool prestige_seen = false;
	bool housing_seen = false;
	bool seen_derived = false;
	std::size_t core_count = 0;

	for (std::size_t i = 0; i < count; ++i) {
		const BuildingDef& def = BUILDING_DEFS[i];
		if (index_of(def.id) != i) {
			return false; // id 必须等于下标
		}
		if (def.name.empty() || def.note.empty()) {
			return false;
		}
		if (def.tier < 1 || def.tier > 4) {
			return false;
		}

		const std::size_t tier = static_cast<std::size_t>(def.tier - 1u);
		const uint32_t cost_total = static_cast<uint32_t>(def.cost_grain) +
									static_cast<uint32_t>(def.cost_wood) +
									static_cast<uint32_t>(def.cost_stone) +
									static_cast<uint32_t>(def.cost_ore);
		if (cost_total < cost_lo[tier] || cost_total > cost_hi[tier]) {
			return false;
		}
		if (def.build_days < days_lo[tier] || def.build_days > days_hi[tier]) {
			return false;
		}
		if (def.worker_slots > 8) {
			return false;
		}
		if (def.housing < 0) {
			return false;
		}
		if (def.territory_bonus > 2) {
			return false;
		}

		// 每日产出的量级统一压在 0..6（单座建筑的初始平衡上限）。
		const std::array<int16_t, 6> per_day = {
			def.grain_per_day,
			def.wood_per_day,
			def.stone_per_day,
			def.ore_per_day,
			def.spirit_per_day,
			def.prestige_per_day,
		};
		for (const int16_t value : per_day) {
			if (value < 0 || value > 6) {
				return false;
			}
		}

		// 先核心后派生：核心占据表头，每个核心对应一个时代，且只有核心给领土加成。
		if (def.is_settlement_core) {
			if (seen_derived || def.territory_bonus < 1) {
				return false;
			}
			if (def.tier != static_cast<uint8_t>(core_count + 1u)) {
				return false;
			}
			++core_count;
		} else {
			seen_derived = true;
			if (def.territory_bonus != 0) {
				return false;
			}
		}

		if (def.housing > 0) {
			housing_seen = true;
		}
		if (def.grain_per_day > 0) {
			produced[0] = true;
		}
		if (def.wood_per_day > 0) {
			produced[1] = true;
		}
		if (def.stone_per_day > 0) {
			produced[2] = true;
		}
		if (def.ore_per_day > 0) {
			produced[3] = true;
		}
		if (def.spirit_per_day > 0) {
			produced[4] = true;
		}
		if (def.prestige_per_day > 0) {
			prestige_seen = true;
		}
		tier_seen[tier] = true;
	}

	if (core_count != 3u) {
		return false; // 图腾柱 / 石砌大祭坛 / 青铜祖庙
	}
	if (!housing_seen || !prestige_seen) {
		return false;
	}
	for (const bool seen : tier_seen) {
		if (!seen) {
			return false; // 四个时代都必须有建筑
		}
	}
	for (const bool seen : produced) {
		if (!seen) {
			return false; // 五类可产出资源都必须有来源
		}
	}

	return true;
}

static_assert(validate_building_defs());

} // namespace core::data
