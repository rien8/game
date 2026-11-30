#pragma once

// Item catalog: beast materials, herbs, food, treasures and forge inputs.
//
// Phase 1 uses this for loot/stock transfers and the beastiary; the crafting
// recipes themselves arrive in P2.7. Strategic resources live in
// core::data::ResourceKind (data/defs_common.h) — items are the discrete things
// carried by individuals, squads and the forge.

#include "data/defs_common.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace core::data {

enum class ItemKind : uint8_t {
	BeastMaterial = 0, // 兽材（对应 LootKind 的七类）
	Herb = 1,          // 采集草药
	Food = 2,          // 口粮
	Medicine = 3,      // 药剂（战斗消耗品）
	Treasure = 4,      // 天材地宝（聚灵产物）
	Trophy = 5,        // 战利品/纪念物
	CraftMaterial = 6, // 冶炼与锻造材料
	Count = 7,
};

enum class Item : uint8_t {
	// 兽材：顺序必须与 LootKind (Bone/Horn/Scale/Feather/Sinew/Blood/Core) 一致。
	BeastBone = 0,
	BeastHorn = 1,
	BeastScale = 2,
	BeastFeather = 3,
	BeastSinew = 4,
	BeastBlood = 5,
	BeastCore = 6,
	// 采集
	SpiritHerb = 7,
	PoisonHerb = 8,
	// 口粮
	DriedMeat = 9,
	RationGrain = 10,
	// 药剂
	SpiritPaste = 11,
	// 天材地宝（聚灵点产物，plan §2.2）
	VermilionFruit = 12,   // 朱果
	NineLeafGanoderma = 13, // 九叶灵芝
	StoneMilk = 14,        // 万年石乳
	// 战利品
	ThunderRelic = 15, // 雷击舍利（仅洪荒渡劫失败掉落）
	// 锻造材料
	BeastHide = 16,
	BronzeIngot = 17,
	MeteoricIron = 18,
	Count = 19,
};

struct ItemDef {
	Item id{};
	ItemKind kind{};
	uint16_t stack_limit{}; // 0 = 不堆叠
	uint16_t loot_weight{}; // 掉落表现用相对权重
	std::string_view name{};
	std::string_view note{};
};

inline constexpr std::size_t ITEM_COUNT = static_cast<std::size_t>(Item::Count);

inline constexpr std::array<ItemDef, ITEM_COUNT> ITEM_DEFS = {{
	{.id = Item::BeastBone, .kind = ItemKind::BeastMaterial, .stack_limit = 99, .loot_weight = 40, .name = "兽骨", .note = "锻造骨器与箭矢的基础材料"},
	{.id = Item::BeastHorn, .kind = ItemKind::BeastMaterial, .stack_limit = 99, .loot_weight = 22, .name = "兽角", .note = "重盾、长矛与号角的材料"},
	{.id = Item::BeastScale, .kind = ItemKind::BeastMaterial, .stack_limit = 99, .loot_weight = 20, .name = "兽鳞", .note = "轻甲与盾面的材料"},
	{.id = Item::BeastFeather, .kind = ItemKind::BeastMaterial, .stack_limit = 99, .loot_weight = 14, .name = "兽羽", .note = "羽饰、箭羽与火系法器的材料"},
	{.id = Item::BeastSinew, .kind = ItemKind::BeastMaterial, .stack_limit = 99, .loot_weight = 16, .name = "兽筋", .note = "弓弦与绳索的材料"},
	{.id = Item::BeastBlood, .kind = ItemKind::BeastMaterial, .stack_limit = 20, .loot_weight = 12, .name = "兽血", .note = "兽血纹身与血祭的媒介"},
	{.id = Item::BeastCore, .kind = ItemKind::BeastMaterial, .stack_limit = 10, .loot_weight = 6, .name = "兽核", .note = "内丹；陨铁融魂与炼药的核心"},
	{.id = Item::SpiritHerb, .kind = ItemKind::Herb, .stack_limit = 99, .loot_weight = 10, .name = "低阶灵草", .note = "灵脉结界内每日刷新，可炼药或果腹"},
	{.id = Item::PoisonHerb, .kind = ItemKind::Herb, .stack_limit = 99, .loot_weight = 8, .name = "毒草", .note = "巫蛊炼毒的原料"},
	{.id = Item::DriedMeat, .kind = ItemKind::Food, .stack_limit = 99, .loot_weight = 8, .name = "肉干", .note = "古战场遗骸中可挖出的耐存口粮"},
	{.id = Item::RationGrain, .kind = ItemKind::Food, .stack_limit = 200, .loot_weight = 4, .name = "干粮", .note = "先遣队与战棋小队的随队口粮"},
	{.id = Item::SpiritPaste, .kind = ItemKind::Medicine, .stack_limit = 30, .loot_weight = 3, .name = "灵膏", .note = "战中恢复气血的药剂"},
	{.id = Item::VermilionFruit, .kind = ItemKind::Treasure, .stack_limit = 20, .loot_weight = 2, .name = "朱果", .note = "聚灵点天材，服用大幅增益"},
	{.id = Item::NineLeafGanoderma, .kind = ItemKind::Treasure, .stack_limit = 20, .loot_weight = 1, .name = "九叶灵芝", .note = "聚灵点天材，延寿与提纯血脉"},
	{.id = Item::StoneMilk, .kind = ItemKind::Treasure, .stack_limit = 20, .loot_weight = 2, .name = "万年石乳", .note = "聚灵点天材，淬体与淬器"},
	{.id = Item::ThunderRelic, .kind = ItemKind::Trophy, .stack_limit = 5, .loot_weight = 0, .name = "雷击舍利", .note = "洪荒难度渡劫失败才掉落，可锻造雷属神兵"},
	{.id = Item::BeastHide, .kind = ItemKind::CraftMaterial, .stack_limit = 99, .loot_weight = 18, .name = "兽皮", .note = "皮甲、箭袋与帐篷的材料"},
	{.id = Item::BronzeIngot, .kind = ItemKind::CraftMaterial, .stack_limit = 99, .loot_weight = 4, .name = "青铜锭", .note = "青铜冶铸后的制式军备材料"},
	{.id = Item::MeteoricIron, .kind = ItemKind::CraftMaterial, .stack_limit = 99, .loot_weight = 2, .name = "陨铁", .note = "陨铁融魂的高阶材料"},
}};

[[nodiscard]] constexpr const ItemDef& item_def(Item item) noexcept {
	return ITEM_DEFS[static_cast<std::size_t>(item)];
}

// The first seven items are the loot kinds, in the same order.
[[nodiscard]] constexpr Item item_for_loot(LootKind kind) noexcept {
	return static_cast<Item>(static_cast<std::size_t>(kind));
}

[[nodiscard]] constexpr bool item_is_beast_material(Item item) noexcept {
	return static_cast<std::size_t>(item) < static_cast<std::size_t>(LootKind::Count);
}

[[nodiscard]] consteval bool validate_item_defs() noexcept {
	if (ITEM_DEFS.size() != ITEM_COUNT) {
		return false;
	}
	for (std::size_t i = 0; i < ITEM_DEFS.size(); ++i) {
		if (static_cast<std::size_t>(ITEM_DEFS[i].id) != i) {
			return false;
		}
		if (static_cast<std::size_t>(ITEM_DEFS[i].kind) >= static_cast<std::size_t>(ItemKind::Count)) {
			return false;
		}
	}
	return true;
}

static_assert(validate_item_defs());

} // namespace core::data
