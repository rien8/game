#pragma once

// 24 异兽的「斩兽夺魄」掉落表 (plan §2.5 夺能闭环 / doc/code_artifact.md 第六章).
//
// 结算流程（P2.7）：击杀后先按 needs_part_break 过滤条目（部位未破坏则跳过），
// 再按 weight 加权随机抽取条目、在 [min_amount, max_amount] 内取数量，最后折算成
// 对应 BeastMaterial 物品（见 item_defs.h 的 item_for_loot）。
//
// 设计约束：
//   - 与 SPECIES_DEFS 一一对应，species 字段必须等于表下标；
//   - 每表 2..4 个条目，同表内 kind 不重复，min <= max，weight > 0；
//   - 祥兽以血/筋为主，凶兽以骨/角/鳞/羽为主；
//   - 妖王必含 Core，且 needs_part_break 只出现在妖王表（部位破坏是妖王机制）。
//
// 权重与数量是 P1.1 的初始平衡值，P2.7 用大样本掉落分布卡方检验校准。

#include <array>
#include <cstddef>
#include <cstdint>

#include "data/defs_common.h"
#include "data/species_defs.h"

namespace core::data {

struct LootEntry {
	LootKind kind{};
	uint8_t min_amount{};
	uint8_t max_amount{};
	uint16_t weight{};        // 相对权重（>0）
	bool needs_part_break{};  // 是否必须部位破坏才掉落
};

struct LootTable {
	Species species{};
	std::array<LootEntry, 4> entries{};
	uint8_t entry_count{};    // <= 4，entries 的未用槽位保持值初始化
};

inline constexpr std::array<LootTable, static_cast<std::size_t>(Species::Count)> LOOT_TABLES = {{
	// 1 鹿蜀 · 祥兽
	{
		.species = Species::LuShu,
		.entries = {{
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 60, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 1, .weight = 25, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 1, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 2 羬羊 · 祥兽
	{
		.species = Species::QianYang,
		.entries = {{
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 55, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 1, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 3 麮 · 祥兽
	{
		.species = Species::Qu,
		.entries = {{
			{.kind = LootKind::Horn, .min_amount = 1, .max_amount = 2, .weight = 45, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 40, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 1, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 4 狡 · 祥兽
	{
		.species = Species::Jiao,
		.entries = {{
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 60, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 40, .needs_part_break = false},
		}},
		.entry_count = 2,
	},
	// 5 旋龟 · 祥兽
	{
		.species = Species::XuanGui,
		.entries = {{
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 2, .weight = 50, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 35, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 1, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 6 夫诸 · 祥兽
	{
		.species = Species::FuZhu,
		.entries = {{
			{.kind = LootKind::Horn, .min_amount = 1, .max_amount = 2, .weight = 45, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 35, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 1, .weight = 20, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 7 狰 · 凶兽
	{
		.species = Species::Zheng,
		.entries = {{
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 40, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 35, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 1, .weight = 25, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 8 蛊雕 · 凶兽
	{
		.species = Species::GuDiao,
		.entries = {{
			{.kind = LootKind::Feather, .min_amount = 1, .max_amount = 2, .weight = 40, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 30, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 9 驳 · 凶兽
	{
		.species = Species::Bo,
		.entries = {{
			{.kind = LootKind::Horn, .min_amount = 1, .max_amount = 1, .weight = 40, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 35, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 10 狸力 · 凶兽
	{
		.species = Species::LiLi,
		.entries = {{
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 45, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 11 毕方 · 凶兽
	{
		.species = Species::BiFang,
		.entries = {{
			{.kind = LootKind::Feather, .min_amount = 1, .max_amount = 2, .weight = 50, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 1, .weight = 20, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 12 胜遇 · 凶兽
	{
		.species = Species::ShengYu,
		.entries = {{
			{.kind = LootKind::Feather, .min_amount = 1, .max_amount = 2, .weight = 45, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 1, .weight = 25, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 13 雍和 · 凶兽
	{
		.species = Species::YongHe,
		.entries = {{
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 45, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 14 诸怀 · 凶兽
	{
		.species = Species::ZhuHuai,
		.entries = {{
			{.kind = LootKind::Horn, .min_amount = 1, .max_amount = 2, .weight = 40, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 1, .weight = 20, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 1, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 15 穷奇 · 妖王（核心 / 双翼需部位破坏）
	{
		.species = Species::QiongQi,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 35, .needs_part_break = true},
			{.kind = LootKind::Feather, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = true},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 16 九尾天狐 · 妖王（核心需部位破坏）
	{
		.species = Species::NineTailFox,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 45, .needs_part_break = true},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
		}},
		.entry_count = 3,
	},
	// 17 饕餮 · 妖王（腹部核心需部位破坏）
	{
		.species = Species::TaoTie,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 2, .weight = 40, .needs_part_break = true},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 20, .needs_part_break = false},
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 1, .weight = 10, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 18 夔牛 · 妖王（雷核需部位破坏）
	{
		.species = Species::KuiNiu,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 45, .needs_part_break = true},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 15, .needs_part_break = false},
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 1, .weight = 10, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 19 巴蛇 · 妖王（蛇鳞 / 内丹需部位破坏）
	{
		.species = Species::BaShe,
		.entries = {{
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 3, .weight = 40, .needs_part_break = true},
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 25, .needs_part_break = true},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 20, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 20 祸斗 · 妖王（火核需部位破坏）
	{
		.species = Species::HuoDou,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 40, .needs_part_break = true},
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 1, .weight = 10, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 21 相柳 · 灾厄（Phase 5+ 预留，无部位破坏数据）
	{
		.species = Species::XiangLiu,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 35, .needs_part_break = false},
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 3, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 20, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 22 烛阴 · 灾厄（Phase 5+ 预留，无部位破坏数据）
	{
		.species = Species::ZhuYin,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 40, .needs_part_break = false},
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 2, .weight = 30, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 20, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 1, .weight = 10, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 23 计蒙 · 灾厄（Phase 5+ 预留，无部位破坏数据）
	{
		.species = Species::JiMeng,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 40, .needs_part_break = false},
			{.kind = LootKind::Horn, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
			{.kind = LootKind::Scale, .min_amount = 1, .max_amount = 2, .weight = 20, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 1, .weight = 15, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
	// 24 蜚 · 灾厄（Phase 5+ 预留，无部位破坏数据）
	{
		.species = Species::Fei,
		.entries = {{
			{.kind = LootKind::Core, .min_amount = 1, .max_amount = 1, .weight = 35, .needs_part_break = false},
			{.kind = LootKind::Bone, .min_amount = 1, .max_amount = 2, .weight = 25, .needs_part_break = false},
			{.kind = LootKind::Sinew, .min_amount = 1, .max_amount = 2, .weight = 20, .needs_part_break = false},
			{.kind = LootKind::Blood, .min_amount = 1, .max_amount = 2, .weight = 20, .needs_part_break = false},
		}},
		.entry_count = 4,
	},
}};

// 表长必须是 24，且与 Species 枚举档位数一一对应 (plan §2.5).
static_assert(LOOT_TABLES.size() == static_cast<std::size_t>(Species::Count));
static_assert(LOOT_TABLES.size() == 24u, "24 异兽的掉落表必须正好 24 条 (plan §2.5)");

[[nodiscard]] constexpr const LootTable& loot_table(Species species) noexcept {
	return LOOT_TABLES[index_of(species)];
}

[[nodiscard]] consteval bool validate_loot_tables() noexcept {
	for (std::size_t i = 0; i < LOOT_TABLES.size(); ++i) {
		const LootTable& table = LOOT_TABLES[i];

		// 1) 下标与 species 必须一一对应，条目数 2..4。
		if (table.species != static_cast<Species>(i)) {
			return false;
		}
		const std::size_t active_count = static_cast<std::size_t>(table.entry_count);
		if (active_count < 2 || active_count > table.entries.size()) {
			return false;
		}

		const SpeciesDef& def = species_def(table.species);
		bool has_core = false;
		bool has_primary = false;
		for (std::size_t j = 0; j < table.entries.size(); ++j) {
			const LootEntry& entry = table.entries[j];

			// 2) 未使用槽位必须保持值初始化（kind 缺省 = Bone，数量/权重为 0，无部位破坏）。
			if (j >= active_count) {
				if (entry.kind != LootKind::Bone || entry.min_amount != 0 || entry.max_amount != 0
					|| entry.weight != 0 || entry.needs_part_break) {
					return false;
				}
				continue;
			}

			// 3) 单条目合法性：kind 有效、1 <= min <= max、weight > 0。
			if (static_cast<uint8_t>(entry.kind) >= static_cast<uint8_t>(LootKind::Count)
				|| entry.min_amount < 1 || entry.min_amount > entry.max_amount || entry.weight == 0) {
				return false;
			}

			// 4) 部位破坏是妖王专属机制；同一张表内 kind 不得重复。
			if (entry.needs_part_break && def.tier != BeastTier::YaoKing) {
				return false;
			}
			for (std::size_t k = j + 1; k < active_count; ++k) {
				if (table.entries[k].kind == entry.kind) {
					return false;
				}
			}

			has_core = has_core || entry.kind == LootKind::Core;
			has_primary = has_primary || entry.kind == def.primary_loot;
		}

		// 5) 妖王必含 Core；主掉落部位必须在表内出现（与 species_defs.h 交叉一致）。
		if (def.tier == BeastTier::YaoKing && !has_core) {
			return false;
		}
		if (!has_primary) {
			return false;
		}
	}
	return true;
}

static_assert(validate_loot_tables());

} // namespace core::data
