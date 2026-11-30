// P2.7 出口门: 掉落 / 锻造 / 尤里卡（流 C；plan §2.5 斩兽夺魄、§4.5 科技与尤里卡、§5 A7）.
//
//   1) 24 种掉落表与 SPECIES 一一对应，entry_count / min<=max / weight>0 合法；
//   2) needs_part_break 条目在 mask=0 时绝不出现，置位后 1000 次抽样至少出现一次；
//   3) 数量在区间内，首杀 1500‰ 后 ≥ 普通且不超 ceil(max×1.5)，难度倍率线性生效；
//   4) 首杀倍率口径 0→1500、1+→1000；
//   5) 同 seed 同上下文 LootRoll 逐位一致（含 RNG 调用序列）；
//   6) 10000 次大样本分布贴合权重（±3 个百分点）；
//   7) 锻造配方静态合法（输出 Item / 输入 kind / 建筑 / 科技 / 工日）；
//   8) forge_item 的四类失败路径 + 成功路径；
//   9) forge_item 确定性且不修改 Tribe 状态；
//  10) 兽纹只给妖王/灾厄，祥兽/凶兽 NotFound；
//  11) 物种→尤里卡 24 种全覆盖且只在首杀给 culture；
//  12) apply_eureka 遵守 Q15 单槽位（非在研科技不缓存）；
//  13) 尤里卡推进不 overflow（夹到 research_cost）。

#include "test_framework.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/rng.h"
#include "data/forge_defs.h"
#include "data/item_defs.h"
#include "data/loot_defs.h"
#include "data/skill_defs.h"
#include "data/species_defs.h"
#include "data/tech_defs.h"
#include "tribe/loot_flow.h"
#include "tribe/research.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstddef>
#include <cstdint>

using core::TribeId;
using namespace core::tribe;

namespace data = core::data;

namespace {

[[nodiscard]] Tribe make_tribe() {
	Tribe tribe{};
	tribe.id = TribeId::from(1);
	tribe.is_player = true;
	return tribe;
}

void grant_tech(Tribe& tribe, data::Tech tech) noexcept {
	tribe.tech_mask |= static_cast<uint64_t>(data::bit_of(data::index_of(tech)));
}

// 掉落结果里是否含某物品。
[[nodiscard]] bool roll_contains(const LootRoll& roll, data::Item item) noexcept {
	for (std::size_t slot = 0; slot < static_cast<std::size_t>(roll.count); ++slot) {
		if (roll.items[slot] == item) {
			return true;
		}
	}
	return false;
}

// 按 Item 反查 LootTable 条目（Item 的下标与 LootKind 前 7 项一致）。
[[nodiscard]] const data::LootEntry* find_entry_for_item(
	const data::LootTable& table,
	data::Item item
) noexcept {
	const std::size_t item_index = static_cast<std::size_t>(item);
	if (item_index >= static_cast<std::size_t>(data::LootKind::Count)) {
		return nullptr;
	}
	const data::LootKind kind = static_cast<data::LootKind>(item_index);
	for (std::size_t entry_index = 0; entry_index < static_cast<std::size_t>(table.entry_count); ++entry_index) {
		if (table.entries[entry_index].kind == kind) {
			return &table.entries[entry_index];
		}
	}
	return nullptr;
}

// ceil(value × 1.5) 的整数写法：首杀上限 = ceil(max_amount × 1500 / 1000)。
[[nodiscard]] uint8_t loot_amount_upper_bound(uint8_t max_amount) noexcept {
	const uint32_t tripled = static_cast<uint32_t>(max_amount) * 3u;
	return static_cast<uint8_t>((tripled + 1u) / 2u);
}

[[nodiscard]] ForgeRequest make_forge_request(
	Tribe& tribe,
	data::ItemKind input_kind,
	uint8_t input_amount
) noexcept {
	ForgeRequest request{};
	request.input_kind = input_kind;
	request.input_amount = input_amount;
	request.workshop = data::Building::PrimitiveWorkshop;
	request.workshop_present = true;
	request.tribe = &tribe;
	return request;
}

} // namespace

TEST_CASE(tribe_loot, loot_tables_cover_all_species) {
	ASSERT_EQ(data::LOOT_TABLES.size(), static_cast<std::size_t>(data::Species::Count));
	ASSERT_EQ(data::LOOT_TABLES.size(), 24u);

	for (std::size_t i = 0; i < data::LOOT_TABLES.size(); ++i) {
		const data::LootTable& table = data::LOOT_TABLES[i];
		// 表项与 SPECIES_DEFS 下标一一对应。
		ASSERT_TRUE(table.species == static_cast<data::Species>(i));
		ASSERT_TRUE(&data::loot_table(static_cast<data::Species>(i)) == &table);
		// entry_count 合法（2..4）。
		ASSERT_TRUE(table.entry_count >= 2);
		ASSERT_TRUE(static_cast<std::size_t>(table.entry_count) <= table.entries.size());
		for (std::size_t entry_index = 0; entry_index < static_cast<std::size_t>(table.entry_count); ++entry_index) {
			const data::LootEntry& entry = table.entries[entry_index];
			ASSERT_TRUE(entry.weight > 0);
			ASSERT_TRUE(entry.min_amount >= 1);
			ASSERT_TRUE(entry.min_amount <= entry.max_amount);
		}
	}
}

TEST_CASE(tribe_loot, part_break_filter_skips_locked_entries) {
	// 穷奇：条目 0（核心）/ 条目 1（双翼）都要求部位破坏；mask=0 时两者都不可掉。
	const data::LootTable& qiongqi = data::loot_table(data::Species::QiongQi);
	ASSERT_TRUE(qiongqi.entries[0].needs_part_break);
	ASSERT_TRUE(qiongqi.entries[1].needs_part_break);

	LootContext context{};
	context.species = data::Species::QiongQi;
	context.part_break_mask = 0;
	context.previous_kills = 7;

	core::Rng rng(0x20251201u);
	for (int roll_index = 0; roll_index < 500; ++roll_index) {
		const LootRoll result = roll_loot(context, rng);
		ASSERT_EQ(result.count, 1);
		ASSERT_FALSE(roll_contains(result, data::Item::BeastCore));
		ASSERT_FALSE(roll_contains(result, data::Item::BeastFeather));
		ASSERT_TRUE(result.amounts[0] >= 1);
	}

	// 巴蛇：条目 0（蛇鳞）/ 条目 1（内丹）都要求部位破坏；mask=0 时只剩骨/筋。
	context.species = data::Species::BaShe;
	core::Rng ba_she_rng(0x20251201u);
	for (int roll_index = 0; roll_index < 500; ++roll_index) {
		const LootRoll result = roll_loot(context, ba_she_rng);
		ASSERT_EQ(result.count, 1);
		ASSERT_FALSE(roll_contains(result, data::Item::BeastScale));
		ASSERT_FALSE(roll_contains(result, data::Item::BeastCore));
	}

	// 非法物种：返回空结果且不消耗随机数（不越界访问 LOOT_TABLES）。
	LootContext invalid{};
	invalid.species = static_cast<data::Species>(99);
	invalid.part_break_mask = 0xFu;
	core::Rng invalid_rng(0x20251201u);
	const LootRoll empty = roll_loot(invalid, invalid_rng);
	ASSERT_EQ(empty.count, 0);
	ASSERT_EQ(invalid_rng.calls(), 0u);
}

TEST_CASE(tribe_loot, part_break_mask_enables_entry) {
	LootContext context{};
	context.species = data::Species::QiongQi;
	context.previous_kills = 7;

	// 只破坏部位 0（核心）：核心可掉，双翼仍锁定。
	context.part_break_mask = data::bit_of(0);
	core::Rng core_rng(0x777u);
	bool core_seen = false;
	for (int roll_index = 0; roll_index < 1000; ++roll_index) {
		const LootRoll result = roll_loot(context, core_rng);
		ASSERT_EQ(result.count, 1);
		core_seen = core_seen || roll_contains(result, data::Item::BeastCore);
	}
	ASSERT_TRUE(core_seen);

	// 只破坏部位 1（双翼）：羽可掉，核心仍锁定。
	context.part_break_mask = data::bit_of(1);
	core::Rng feather_rng(0x777u);
	bool feather_seen = false;
	for (int roll_index = 0; roll_index < 1000; ++roll_index) {
		const LootRoll result = roll_loot(context, feather_rng);
		ASSERT_EQ(result.count, 1);
		ASSERT_FALSE(roll_contains(result, data::Item::BeastCore));
		feather_seen = feather_seen || roll_contains(result, data::Item::BeastFeather);
	}
	ASSERT_TRUE(feather_seen);
}

TEST_CASE(tribe_loot, loot_amount_within_range_and_bonus) {
	LootContext normal{};
	normal.species = data::Species::QiongQi;
	normal.part_break_mask = data::bit_of(0) | data::bit_of(1);
	normal.difficulty_loot_mul = 1000;
	normal.previous_kills = 7;

	LootContext first_kill = normal;
	first_kill.previous_kills = 0;

	const data::LootTable& table = data::loot_table(data::Species::QiongQi);
	for (uint64_t seed = 1; seed <= 128; ++seed) {
		core::Rng normal_rng(seed);
		core::Rng first_kill_rng(seed);
		const LootRoll normal_roll = roll_loot(normal, normal_rng);
		const LootRoll first_kill_roll = roll_loot(first_kill, first_kill_rng);

		ASSERT_EQ(normal_roll.count, 1);
		ASSERT_EQ(first_kill_roll.count, 1);
		// 同 seed 先抽条目再抽数量：首杀只放大数量，条目与基础数量不变。
		ASSERT_TRUE(normal_roll.items[0] == first_kill_roll.items[0]);

		const uint8_t normal_amount = normal_roll.amounts[0];
		const uint8_t first_amount = first_kill_roll.amounts[0];
		const data::LootEntry* entry = find_entry_for_item(table, normal_roll.items[0]);
		ASSERT_TRUE(entry != nullptr);
		ASSERT_TRUE(normal_amount >= entry->min_amount);
		ASSERT_TRUE(normal_amount <= entry->max_amount);
		// 首杀 1500‰：数量 ≥ 普通，且 ≤ ceil(max × 1.5)。
		ASSERT_TRUE(first_amount >= normal_amount);
		ASSERT_TRUE(first_amount <= loot_amount_upper_bound(entry->max_amount));

		// 难度 2000‰：首杀数量 = floor(base × 1500 × 2000 / 1000²) = 3 × base。
		LootContext hard = first_kill;
		hard.difficulty_loot_mul = 2000;
		core::Rng hard_rng(seed);
		const LootRoll hard_roll = roll_loot(hard, hard_rng);
		ASSERT_EQ(hard_roll.count, 1);
		ASSERT_EQ(hard_roll.amounts[0], static_cast<uint8_t>(3u * static_cast<uint32_t>(normal_amount)));

		// 难度 0‰ 向下取整后夹到至少 1。
		LootContext zero_difficulty = normal;
		zero_difficulty.difficulty_loot_mul = 0;
		core::Rng zero_rng(seed);
		const LootRoll zero_roll = roll_loot(zero_difficulty, zero_rng);
		ASSERT_EQ(zero_roll.count, 1);
		ASSERT_EQ(zero_roll.amounts[0], 1);
	}
}

TEST_CASE(tribe_loot, first_kill_multiplier) {
	ASSERT_EQ(first_kill_loot_mul(0), 1500);
	ASSERT_EQ(first_kill_loot_mul(1), 1000);
	ASSERT_EQ(first_kill_loot_mul(2), 1000);
	ASSERT_EQ(first_kill_loot_mul(9999), 1000);
	ASSERT_EQ(first_kill_loot_mul(0xFFFFFFFFu), 1000);
}

TEST_CASE(tribe_loot, roll_loot_is_deterministic) {
	LootContext context{};
	context.species = data::Species::TaoTie;
	context.part_break_mask = 0xFu; // 四个条目槽位都可掉（含需要部位破坏的核心）
	context.previous_kills = 0;     // 首杀倍率也参与确定性
	context.difficulty_loot_mul = 1250;

	for (uint64_t seed = 1; seed <= 64; ++seed) {
		core::Rng rng_a(seed);
		core::Rng rng_b(seed);
		const LootRoll roll_a = roll_loot(context, rng_a);
		const LootRoll roll_b = roll_loot(context, rng_b);

		ASSERT_EQ(roll_a.count, roll_b.count);
		for (std::size_t slot = 0; slot < roll_a.items.size(); ++slot) {
			ASSERT_TRUE(roll_a.items[slot] == roll_b.items[slot]);
			ASSERT_EQ(roll_a.amounts[slot], roll_b.amounts[slot]);
		}
		// RNG 调用序列与终态也必须逐位一致（draw 顺序不能漂移）。
		ASSERT_EQ(rng_a.calls(), rng_b.calls());
		ASSERT_EQ(rng_a.raw_state(), rng_b.raw_state());
	}
}

TEST_CASE(tribe_loot, loot_distribution_matches_weights) {
	// 鹿蜀表：血 60 / 筋 25 / 骨 15，三项都不需要部位破坏。
	const data::LootTable& table = data::loot_table(data::Species::LuShu);
	ASSERT_EQ(table.entry_count, 3);
	ASSERT_EQ(table.entries[0].kind, data::LootKind::Blood);
	ASSERT_EQ(table.entries[0].weight, 60);
	ASSERT_EQ(table.entries[1].kind, data::LootKind::Sinew);
	ASSERT_EQ(table.entries[1].weight, 25);
	ASSERT_EQ(table.entries[2].kind, data::LootKind::Bone);
	ASSERT_EQ(table.entries[2].weight, 15);

	LootContext context{};
	context.species = data::Species::LuShu;
	context.previous_kills = 5; // 非首杀，数量不放大

	constexpr uint32_t ROLLS = 10000;
	core::Rng rng(0xC0FFEEu);
	std::array<uint32_t, static_cast<std::size_t>(data::LootKind::Count)> counts{};
	for (uint32_t roll_index = 0; roll_index < ROLLS; ++roll_index) {
		const LootRoll result = roll_loot(context, rng);
		ASSERT_EQ(result.count, 1);
		const std::size_t item_index = static_cast<std::size_t>(result.items[0]);
		ASSERT_TRUE(item_index < static_cast<std::size_t>(data::LootKind::Count));
		++counts[item_index];
	}

	// 期望 6000 / 2500 / 1500，±3 个百分点（±300 次）内。
	const uint32_t blood = counts[static_cast<std::size_t>(data::LootKind::Blood)];
	const uint32_t sinew = counts[static_cast<std::size_t>(data::LootKind::Sinew)];
	const uint32_t bone = counts[static_cast<std::size_t>(data::LootKind::Bone)];
	ASSERT_TRUE(blood >= 5700u && blood <= 6300u);
	ASSERT_TRUE(sinew >= 2200u && sinew <= 2800u);
	ASSERT_TRUE(bone >= 1200u && bone <= 1800u);
	uint32_t total = 0;
	for (const uint32_t count : counts) {
		total += count;
	}
	ASSERT_EQ(total, ROLLS);
}

TEST_CASE(tribe_loot, forge_recipes_are_valid) {
	ASSERT_EQ(data::FORGE_RECIPE_COUNT, data::FORGE_RECIPES.size());
	ASSERT_TRUE(data::FORGE_RECIPE_COUNT >= 10u);

	std::array<bool, static_cast<std::size_t>(data::ItemKind::Count)> input_kinds{};
	std::array<bool, static_cast<std::size_t>(data::Building::Count)> buildings{};
	std::array<bool, data::ITEM_COUNT> outputs{};
	uint32_t distinct_outputs = 0;

	for (const data::ForgeRecipe& recipe : data::FORGE_RECIPES) {
		// 输出是合法 Item。
		ASSERT_TRUE(static_cast<std::size_t>(recipe.output) < data::ITEM_COUNT);
		ASSERT_TRUE(data::item_def(recipe.output).id == recipe.output);
		// 输入是合法 ItemKind 且数量 > 0。
		ASSERT_TRUE(static_cast<std::size_t>(recipe.input_kind) < static_cast<std::size_t>(data::ItemKind::Count));
		ASSERT_TRUE(recipe.input_amount >= 1);
		// 额外材料：数量为 0 表示不需要；否则必须是合法且不同的类别。
		if (recipe.extra_amount > 0) {
			ASSERT_TRUE(static_cast<std::size_t>(recipe.extra_input_kind) < static_cast<std::size_t>(data::ItemKind::Count));
			ASSERT_TRUE(recipe.extra_input_kind != recipe.input_kind);
		}
		// 建筑 / 科技 / 工日合法。
		ASSERT_TRUE(static_cast<std::size_t>(recipe.required_building) < static_cast<std::size_t>(data::Building::Count));
		ASSERT_TRUE(static_cast<std::size_t>(recipe.required_tech) < static_cast<std::size_t>(data::Tech::Count));
		ASSERT_TRUE(recipe.labor_days > 0);

		input_kinds[static_cast<std::size_t>(recipe.input_kind)] = true;
		buildings[static_cast<std::size_t>(recipe.required_building)] = true;
		const std::size_t output_index = static_cast<std::size_t>(recipe.output);
		if (!outputs[output_index]) {
			outputs[output_index] = true;
			++distinct_outputs;
		}
	}

	// 初级工坊与百工坊都必须有配方（两条建筑校验分支都可测），兽材是核心输入。
	ASSERT_TRUE(buildings[static_cast<std::size_t>(data::Building::PrimitiveWorkshop)]);
	ASSERT_TRUE(buildings[static_cast<std::size_t>(data::Building::BloomeryForge)]);
	ASSERT_TRUE(input_kinds[static_cast<std::size_t>(data::ItemKind::BeastMaterial)]);
	// 至少 5 种不同产物，避免锻造只是单一物品的同义反复。
	ASSERT_TRUE(distinct_outputs >= 5u);
}

TEST_CASE(tribe_loot, forge_item_checks_workshop_tech_and_materials) {
	Tribe tribe = make_tribe();
	grant_tech(tribe, data::Tech::FlintKnapping);
	ForgeRequest request = make_forge_request(tribe, data::ItemKind::BeastMaterial, 2);

	// 成功路径：2 兽材 + 初级工坊 + 燧石打制 → 表序第一个可造配方产出兽皮。
	const auto forged = forge_item(request, data::ItemKind::BeastMaterial, 0);
	ASSERT_OK(forged);
	ASSERT_TRUE(*forged == data::Item::BeastHide);

	// 失败 1：工坊不在场 → PrerequisiteMissing。
	ForgeRequest no_workshop = request;
	no_workshop.workshop_present = false;
	const auto missing_workshop = forge_item(no_workshop, data::ItemKind::BeastMaterial, 0);
	ASSERT_FALSE(missing_workshop.has_value());
	ASSERT_TRUE(missing_workshop.error() == core::Error::PrerequisiteMissing);

	// 失败 2：建筑不符（猎人营地不是锻造建筑）→ PrerequisiteMissing。
	ForgeRequest wrong_workshop = request;
	wrong_workshop.workshop = data::Building::HunterCamp;
	const auto building_mismatch = forge_item(wrong_workshop, data::ItemKind::BeastMaterial, 0);
	ASSERT_FALSE(building_mismatch.has_value());
	ASSERT_TRUE(building_mismatch.error() == core::Error::PrerequisiteMissing);

	// 失败 3：科技未点亮 → PrerequisiteMissing。
	Tribe no_tech_tribe = make_tribe();
	ForgeRequest no_tech = request;
	no_tech.tribe = &no_tech_tribe;
	const auto tech_missing = forge_item(no_tech, data::ItemKind::BeastMaterial, 0);
	ASSERT_FALSE(tech_missing.has_value());
	ASSERT_TRUE(tech_missing.error() == core::Error::PrerequisiteMissing);

	// 失败 4：材料不足 → InsufficientResource。
	ForgeRequest few_materials = request;
	few_materials.input_amount = 1;
	const auto insufficient = forge_item(few_materials, data::ItemKind::BeastMaterial, 0);
	ASSERT_FALSE(insufficient.has_value());
	ASSERT_TRUE(insufficient.error() == core::Error::InsufficientResource);

	// 额外防护：非法枚举 → InvalidArgument；无 Tribe → PrerequisiteMissing。
	ForgeRequest invalid_input = request;
	invalid_input.input_kind = data::ItemKind::Count;
	const auto invalid_kind = forge_item(invalid_input, data::ItemKind::BeastMaterial, 0);
	ASSERT_FALSE(invalid_kind.has_value());
	ASSERT_TRUE(invalid_kind.error() == core::Error::InvalidArgument);

	ForgeRequest invalid_workshop = request;
	invalid_workshop.workshop = data::Building::Count;
	const auto invalid_building = forge_item(invalid_workshop, data::ItemKind::BeastMaterial, 0);
	ASSERT_FALSE(invalid_building.has_value());
	ASSERT_TRUE(invalid_building.error() == core::Error::InvalidArgument);

	ForgeRequest no_tribe = request;
	no_tribe.tribe = nullptr;
	const auto unknown_tech = forge_item(no_tribe, data::ItemKind::BeastMaterial, 0);
	ASSERT_FALSE(unknown_tech.has_value());
	ASSERT_TRUE(unknown_tech.error() == core::Error::PrerequisiteMissing);

	// 额外材料路径：2 兽材 + 1 草药 + 采集辨毒 → 表序更靠前的灵膏配方（先天材）。
	Tribe herbalist = make_tribe();
	grant_tech(herbalist, data::Tech::HerbIdentification);
	ForgeRequest herbal_request = make_forge_request(herbalist, data::ItemKind::BeastMaterial, 2);
	const auto spirit_paste = forge_item(herbal_request, data::ItemKind::Herb, 1);
	ASSERT_OK(spirit_paste);
	ASSERT_TRUE(*spirit_paste == data::Item::SpiritPaste);
	// 同样的请求但额外材料不足：灵膏配方被跳过，落到要求燧石打制的保底配方 →
	// 该 Tribe 没有燧石打制，最终 PrerequisiteMissing（而不是错误地产出灵膏）。
	const auto no_extra = forge_item(herbal_request, data::ItemKind::Herb, 0);
	ASSERT_FALSE(no_extra.has_value());
	ASSERT_TRUE(no_extra.error() == core::Error::PrerequisiteMissing);
}

TEST_CASE(tribe_loot, forge_item_is_deterministic_and_repeatable) {
	Tribe tribe = make_tribe();
	grant_tech(tribe, data::Tech::FlintKnapping);
	const ForgeRequest request = make_forge_request(tribe, data::ItemKind::BeastMaterial, 2);

	const uint64_t tech_mask_before = tribe.tech_mask;
	const data::Tech researching_before = tribe.researching;
	const float progress_before = tribe.research_progress;

	const auto first = forge_item(request, data::ItemKind::BeastMaterial, 0);
	ASSERT_OK(first);
	for (int repeat = 0; repeat < 8; ++repeat) {
		const auto again = forge_item(request, data::ItemKind::BeastMaterial, 0);
		ASSERT_OK(again);
		ASSERT_TRUE(*again == *first);
	}

	// 锻造是纯查询：不修改 Tribe 的科技/研究状态。
	ASSERT_EQ(tribe.tech_mask, tech_mask_before);
	ASSERT_TRUE(tribe.researching == researching_before);
	ASSERT_NEAR(tribe.research_progress, progress_before, 0.0f);

	// 相同科技状态的另一个 Tribe 也得到同一产物。
	Tribe twin = make_tribe();
	grant_tech(twin, data::Tech::FlintKnapping);
	ForgeRequest twin_request = request;
	twin_request.tribe = &twin;
	const auto twin_result = forge_item(twin_request, data::ItemKind::BeastMaterial, 0);
	ASSERT_OK(twin_result);
	ASSERT_TRUE(*twin_result == *first);
}

TEST_CASE(tribe_loot, beast_pattern_only_for_high_tier) {
	ASSERT_TRUE(data::BEAST_PATTERN_COUNT >= 6u);
	ASSERT_EQ(data::BEAST_PATTERNS.size(), data::BEAST_PATTERN_COUNT);

	std::array<uint8_t, static_cast<std::size_t>(data::Species::Count)> pattern_seen{};
	for (const data::BeastPattern& pattern : data::BEAST_PATTERNS) {
		const std::size_t species_index = data::index_of(pattern.species);
		ASSERT_TRUE(species_index < static_cast<std::size_t>(data::Species::Count));
		ASSERT_EQ(pattern_seen[species_index], 0);
		pattern_seen[species_index] = 1;

		const data::SpeciesDef& def = data::species_def(pattern.species);
		// 兽纹只给妖王（2）/ 灾厄（3），且门槛等于该兽真实阶位。
		ASSERT_TRUE(pattern.required_tier >= static_cast<uint8_t>(data::BeastTier::YaoKing));
		ASSERT_EQ(pattern.required_tier, static_cast<uint8_t>(def.tier));
		ASSERT_TRUE(pattern.granted_skill < static_cast<uint32_t>(data::SKILL_COUNT));
	}

	for (std::size_t species_index = 0; species_index < static_cast<std::size_t>(data::Species::Count); ++species_index) {
		const data::Species species = static_cast<data::Species>(species_index);
		const data::BeastTier tier = data::species_def(species).tier;
		const bool high_tier = tier == data::BeastTier::YaoKing || tier == data::BeastTier::Calamity;
		const auto skill = beast_pattern_skill(species);
		if (high_tier) {
			ASSERT_OK(skill);
			ASSERT_TRUE(*skill < static_cast<uint32_t>(data::SKILL_COUNT));
			ASSERT_EQ(pattern_seen[species_index], 1);
		} else {
			ASSERT_FALSE(skill.has_value());
			ASSERT_TRUE(skill.error() == core::Error::NotFound);
		}
	}

	// 招牌兽纹与 skill_defs.h 的兽技一致，非法物种 NotFound。
	const auto qiongqi = beast_pattern_skill(data::Species::QiongQi);
	ASSERT_OK(qiongqi);
	ASSERT_EQ(*qiongqi, static_cast<uint32_t>(data::Skill::GaleRend));
	const auto xiang_liu = beast_pattern_skill(data::Species::XiangLiu);
	ASSERT_OK(xiang_liu);
	ASSERT_EQ(*xiang_liu, static_cast<uint32_t>(data::Skill::NineHeadBite));
	const auto invalid = beast_pattern_skill(static_cast<data::Species>(99));
	ASSERT_FALSE(invalid.has_value());
	ASSERT_TRUE(invalid.error() == core::Error::NotFound);
}

TEST_CASE(tribe_loot, species_eureka_covers_all_species_and_first_kill_only) {
	ASSERT_EQ(data::SPECIES_EUREKA_COUNT, static_cast<std::size_t>(data::Species::Count));
	ASSERT_EQ(data::SPECIES_EUREKA.size(), data::SPECIES_EUREKA_COUNT);
	ASSERT_EQ(data::SPECIES_EUREKA_COUNT, 24u);

	std::array<bool, static_cast<std::size_t>(data::Tech::Count)> tech_seen{};
	for (std::size_t species_index = 0; species_index < data::SPECIES_EUREKA.size(); ++species_index) {
		const data::SpeciesEureka& row = data::SPECIES_EUREKA[species_index];
		const data::Species species = static_cast<data::Species>(species_index);
		ASSERT_TRUE(row.species == species);
		ASSERT_TRUE(static_cast<std::size_t>(row.tech) < static_cast<std::size_t>(data::Tech::Count));
		ASSERT_TRUE(row.culture > 0);
		// 单次文化点不能直接点亮科技（必须小于等于研究成本）。
		ASSERT_TRUE(row.culture <= data::TECH_DEFS[data::index_of(row.tech)].cost);
		tech_seen[data::index_of(row.tech)] = true;

		// 首杀：返回映射的科技与 culture。
		const EurekaGain first_kill = species_eureka(species, 0);
		ASSERT_TRUE(first_kill.tech == row.tech);
		ASSERT_EQ(first_kill.culture, row.culture);
		// 非首杀：Tech::Count / 0，不再给尤里卡。
		const EurekaGain repeat_kill = species_eureka(species, 1);
		ASSERT_TRUE(repeat_kill.tech == data::Tech::Count);
		ASSERT_EQ(repeat_kill.culture, 0);
		const EurekaGain many_kills = species_eureka(species, 123456u);
		ASSERT_TRUE(many_kills.tech == data::Tech::Count);
		ASSERT_EQ(many_kills.culture, 0);
	}

	// 18 项科技全部被至少一个物种覆盖。
	for (const bool seen : tech_seen) {
		ASSERT_TRUE(seen);
	}

	const EurekaGain invalid = species_eureka(static_cast<data::Species>(99), 0);
	ASSERT_TRUE(invalid.tech == data::Tech::Count);
	ASSERT_EQ(invalid.culture, 0);
}

TEST_CASE(tribe_loot, apply_eureka_only_advances_current_research) {
	Tribe tribe = make_tribe();
	tribe.researching = data::Tech::FlintKnapping;
	tribe.research_progress = 10.0f;

	const EurekaGain matching{.tech = data::Tech::FlintKnapping, .culture = 20};
	ASSERT_TRUE(apply_eureka(tribe, matching));
	ASSERT_NEAR(tribe.research_progress, 30.0f, 0.0f);

	// 正在研究别的科技：Q15 单槽位无处存放 → false，进度与目标都不动。
	const EurekaGain other_tech{.tech = data::Tech::BoneCarving, .culture = 20};
	ASSERT_FALSE(apply_eureka(tribe, other_tech));
	ASSERT_TRUE(tribe.researching == data::Tech::FlintKnapping);
	ASSERT_NEAR(tribe.research_progress, 30.0f, 0.0f);

	// 空闲（无在研科技）：false 且不缓存（不会自动以该科技起研）。
	Tribe idle = make_tribe();
	const EurekaGain idle_gain{.tech = data::Tech::HerbIdentification, .culture = 15};
	ASSERT_FALSE(apply_eureka(idle, idle_gain));
	ASSERT_TRUE(idle.researching == data::Tech::Count);
	ASSERT_NEAR(idle.research_progress, 0.0f, 0.0f);

	// 已点亮的科技：false，进度不变。
	Tribe unlocked = make_tribe();
	grant_tech(unlocked, data::Tech::FlintKnapping);
	unlocked.researching = data::Tech::FlintKnapping;
	unlocked.research_progress = 5.0f;
	ASSERT_FALSE(apply_eureka(unlocked, matching));
	ASSERT_NEAR(unlocked.research_progress, 5.0f, 0.0f);

	// 非法 gain（Count 科技 / culture=0）：false 且不推进。
	ASSERT_FALSE(apply_eureka(tribe, EurekaGain{}));
	ASSERT_FALSE(apply_eureka(tribe, EurekaGain{.tech = data::Tech::FlintKnapping, .culture = 0}));
	ASSERT_NEAR(tribe.research_progress, 30.0f, 0.0f);
}

TEST_CASE(tribe_loot, eureka_does_not_overflow_progress) {
	Tribe tribe = make_tribe();
	tribe.researching = data::Tech::FlintKnapping;
	const uint32_t cost = research_cost(tribe, data::Tech::FlintKnapping);
	ASSERT_EQ(cost, 40u);

	// 超大 culture（uint16 上限）只能把进度夹到 research_cost，绝不 overflow。
	tribe.research_progress = 35.0f;
	const EurekaGain huge{.tech = data::Tech::FlintKnapping, .culture = 65535};
	ASSERT_TRUE(apply_eureka(tribe, huge));
	ASSERT_NEAR(tribe.research_progress, static_cast<float>(cost), 0.0f);
	ASSERT_TRUE(tribe.research_progress <= static_cast<float>(cost));
	// 已在成本上限：再次尤里卡返回 false，进度保持在上限。
	ASSERT_FALSE(apply_eureka(tribe, huge));
	ASSERT_NEAR(tribe.research_progress, static_cast<float>(cost), 0.0f);

	// 小步推进同样被夹住（39 + 30 → 40 而不是 69）。
	Tribe near_cap = make_tribe();
	near_cap.researching = data::Tech::FlintKnapping;
	near_cap.research_progress = 39.0f;
	const EurekaGain small{.tech = data::Tech::FlintKnapping, .culture = 30};
	ASSERT_TRUE(apply_eureka(near_cap, small));
	ASSERT_NEAR(near_cap.research_progress, static_cast<float>(cost), 0.0f);
	ASSERT_TRUE(near_cap.research_progress <= static_cast<float>(cost));
}
