// P2.7 掉落 / 锻造 / 尤里卡结算实现（流 C；plan §2.5 斩兽夺魄、§4.5 科技与尤里卡）.
//
// 口径说明（掉落/锻造全部整数/定点，随机只来自传入的 core::Rng，gate G4；尤里卡把整数
// culture 累加到既有 float 字段 Tribe::research_progress 并夹到整数成本，不参与随机分支）：
//
// 掉落 roll_loot：
//   * 先按 needs_part_break 过滤（条目下标 j 对应 part_break_mask 的第 j 位）；
//   * 剩余条目按 weight 加权抽一次（P2.7 先做「每次击杀 1 条目」，不做多条目）；
//   * 数量在 [min_amount, max_amount] 内均匀取，然后
//         amount = floor(base × first_kill_mul × difficulty_loot_mul / 1000²)
//     向下取整但至少 1，上限 255（LootRoll.amounts 是 uint8_t）；
//   * first_kill_mul：击杀前该物种击杀数 == 0 → 1500‰，否则 1000‰；
//   * 最后 item_for_loot(kind) 折算成 Item；同 Item 合并数量（P2.7 单条目，合并
//     逻辑为后续多条目预留）。
//
// 锻造 forge_item：
//   * 按 FORGE_RECIPES 表序找第一个「材料大类/数量够 + 工坊在场且匹配 + 科技点亮」配方；
//   * 材料不足 → InsufficientResource；工坊/科技不满足 → PrerequisiteMissing；
//     非法枚举参数 → InvalidArgument；
//   * Tribe 没有 Item 库存字段：请求里的 *amount 是调用方声明的可投入量，本函数只判定
//     并选产物，真正扣物品由调用方完成（契约缺口见 data/forge_defs.h）。
//
// 尤里卡：
//   * species_eureka 只有 previous_kills == 0 才返回非零 culture；
//   * apply_eureka 遵守 Q15 单槽位——只推进 tribe.researching == gain.tech 的
//     research_progress，并把进度夹到 research_cost（不直接点亮、不 overflow、不缓存）。

#include "tribe/loot_flow.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/rng.h"
#include "data/building_defs.h"
#include "data/forge_defs.h"
#include "data/item_defs.h"
#include "data/loot_defs.h"
#include "data/skill_defs.h"
#include "data/species_defs.h"
#include "data/tech_defs.h"
#include "tribe/research.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace core::tribe {
namespace {

// 掉落数量上限与下限（LootRoll.amounts 是 uint8_t）。
inline constexpr int64_t LOOT_AMOUNT_MIN = 1;
inline constexpr int64_t LOOT_AMOUNT_MAX = 255;
// per-mille × per-mille 的定点分母。
inline constexpr int64_t PER_MILLE_SQUARED =
	static_cast<int64_t>(core::PER_MILLE_ONE) * static_cast<int64_t>(core::PER_MILLE_ONE);

[[nodiscard]] constexpr std::size_t species_index(core::data::Species species) noexcept {
	return static_cast<std::size_t>(species);
}

[[nodiscard]] constexpr bool species_valid(core::data::Species species) noexcept {
	return species_index(species) < static_cast<std::size_t>(core::data::Species::Count);
}

[[nodiscard]] constexpr uint8_t saturating_add_u8(uint8_t lhs, uint8_t rhs) noexcept {
	const uint32_t sum = static_cast<uint32_t>(lhs) + static_cast<uint32_t>(rhs);
	return sum > static_cast<uint32_t>(LOOT_AMOUNT_MAX) ? static_cast<uint8_t>(LOOT_AMOUNT_MAX)
														: static_cast<uint8_t>(sum);
}

// 合并同种物品：已有槽位则饱和相加，否则追加（槽位满则丢弃，P2.7 单条目不会走到）。
void merge_item(LootRoll& roll, core::data::Item item, uint8_t amount) noexcept {
	const std::size_t used = static_cast<std::size_t>(roll.count);
	for (std::size_t slot = 0; slot < used; ++slot) {
		if (roll.items[slot] == item) {
			roll.amounts[slot] = saturating_add_u8(roll.amounts[slot], amount);
			return;
		}
	}
	if (used < roll.items.size()) {
		roll.items[used] = item;
		roll.amounts[used] = amount;
		roll.count = static_cast<uint8_t>(used + 1u);
	}
}

// 条目是否参与本次加权抽样：权重为 0 不参与；需要部位破坏的条目按条目下标取掩码位。
[[nodiscard]] constexpr bool loot_entry_eligible(
	const core::data::LootEntry& entry,
	std::size_t entry_index,
	uint32_t part_break_mask
) noexcept {
	if (entry.weight == 0) {
		return false;
	}
	if (!entry.needs_part_break) {
		return true;
	}
	return (part_break_mask & core::data::bit_of(entry_index)) != 0u;
}

// 首杀/难度缩放：向下取整但至少 1，最多 255。
[[nodiscard]] constexpr uint8_t scale_loot_amount(
	uint8_t base_amount,
	core::PerMille first_kill_mul,
	uint16_t difficulty_loot_mul
) noexcept {
	const int64_t scaled = static_cast<int64_t>(base_amount)
						 * static_cast<int64_t>(first_kill_mul)
						 * static_cast<int64_t>(difficulty_loot_mul);
	int64_t amount = scaled / PER_MILLE_SQUARED;
	if (amount < LOOT_AMOUNT_MIN) {
		amount = LOOT_AMOUNT_MIN;
	}
	if (amount > LOOT_AMOUNT_MAX) {
		amount = LOOT_AMOUNT_MAX;
	}
	return static_cast<uint8_t>(amount);
}

[[nodiscard]] constexpr bool item_kind_valid(core::data::ItemKind kind) noexcept {
	return static_cast<std::size_t>(kind) < static_cast<std::size_t>(core::data::ItemKind::Count);
}

[[nodiscard]] constexpr bool building_valid(core::data::Building building) noexcept {
	return static_cast<std::size_t>(building) < static_cast<std::size_t>(core::data::Building::Count);
}

// 请求声明的额外材料是否覆盖配方要求（extra_amount == 0 的配方不需要额外材料）。
[[nodiscard]] constexpr bool extra_material_covers(
	const core::data::ForgeRecipe& recipe,
	core::data::ItemKind extra_kind,
	uint8_t extra_amount
) noexcept {
	if (recipe.extra_amount == 0) {
		return true;
	}
	return recipe.extra_input_kind == extra_kind && recipe.extra_amount <= extra_amount;
}

} // namespace

LootRoll roll_loot(const LootContext& context, core::Rng& rng) noexcept {
	LootRoll roll{};

	// 非法物种安全返回空结果（不越界访问 LOOT_TABLES）。
	const std::size_t index = species_index(context.species);
	if (index >= core::data::LOOT_TABLES.size()) {
		return roll;
	}
	const core::data::LootTable& table = core::data::LOOT_TABLES[index];
	const std::size_t active_count = static_cast<std::size_t>(table.entry_count);
	if (active_count > table.entries.size()) {
		return roll; // 数据表已由 static_assert 校验，这里只做防御
	}

	// 1) 过滤 needs_part_break 条目并累计权重。
	uint32_t total_weight = 0;
	for (std::size_t entry_index = 0; entry_index < active_count; ++entry_index) {
		const core::data::LootEntry& entry = table.entries[entry_index];
		if (loot_entry_eligible(entry, entry_index, context.part_break_mask)) {
			total_weight += entry.weight;
		}
	}
	if (total_weight == 0) {
		return roll; // 本次没有可掉落条目（全部被部位破坏过滤掉）
	}

	// 2) 按 weight 加权抽一次条目。
	const uint32_t pick = rng.below(total_weight);
	uint32_t accumulated = 0;
	const core::data::LootEntry* selected = nullptr;
	for (std::size_t entry_index = 0; entry_index < active_count; ++entry_index) {
		const core::data::LootEntry& entry = table.entries[entry_index];
		if (!loot_entry_eligible(entry, entry_index, context.part_break_mask)) {
			continue;
		}
		accumulated += entry.weight;
		if (pick < accumulated) {
			selected = &entry;
			break;
		}
	}
	if (selected == nullptr) {
		return roll;
	}

	// 3) 数量区间均匀 → 首杀/难度缩放（向下取整，至少 1）。
	const int32_t base_amount = rng.range(
		static_cast<int32_t>(selected->min_amount),
		static_cast<int32_t>(selected->max_amount)
	);
	const uint8_t amount = scale_loot_amount(
		static_cast<uint8_t>(base_amount),
		first_kill_loot_mul(context.previous_kills),
		context.difficulty_loot_mul
	);

	// 4) 折算 Item 并按物品合并。
	merge_item(roll, core::data::item_for_loot(selected->kind), amount);
	return roll;
}

core::PerMille first_kill_loot_mul(uint32_t previous_kills) noexcept {
	return previous_kills == 0 ? FIRST_KILL_LOOT_MUL : NORMAL_LOOT_MUL;
}

std::expected<core::data::Item, core::Error> forge_item(
	const ForgeRequest& request,
	core::data::ItemKind extra_kind,
	uint8_t extra_amount
) noexcept {
	if (!item_kind_valid(request.input_kind)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (!building_valid(request.workshop)) {
		return std::unexpected{core::Error::InvalidArgument};
	}

	// 分阶段记录「材料大类是否匹配 / 工坊是否匹配 / 科技是否满足」，用于失败时给出
	// 与规则一致的具体错误码。
	bool material_kind_seen = false;
	bool workshop_seen = false;
	bool tech_seen = false;

	for (const core::data::ForgeRecipe& recipe : core::data::FORGE_RECIPES) {
		if (recipe.input_kind != request.input_kind) {
			continue;
		}
		material_kind_seen = true;
		if (!extra_material_covers(recipe, extra_kind, extra_amount)) {
			continue;
		}
		if (!request.workshop_present || request.workshop != recipe.required_building) {
			continue;
		}
		workshop_seen = true;
		if (request.tribe == nullptr || !has_tech(*request.tribe, recipe.required_tech)) {
			continue;
		}
		tech_seen = true;
		if (recipe.input_amount > request.input_amount || recipe.extra_amount > extra_amount) {
			continue;
		}
		return recipe.output;
	}

	if (!material_kind_seen) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	if (!workshop_seen) {
		return std::unexpected{core::Error::PrerequisiteMissing};
	}
	if (!tech_seen) {
		return std::unexpected{core::Error::PrerequisiteMissing};
	}
	return std::unexpected{core::Error::InsufficientResource};
}

std::expected<uint32_t, core::Error> beast_pattern_skill(core::data::Species species) noexcept {
	if (!species_valid(species)) {
		return std::unexpected{core::Error::NotFound};
	}
	const uint8_t tier = static_cast<uint8_t>(core::data::species_def(species).tier);
	for (const core::data::BeastPattern& pattern : core::data::BEAST_PATTERNS) {
		if (pattern.species != species) {
			continue;
		}
		// 非妖王/灾厄（或低于该兽纹门槛）一律 NotFound，不授予兽纹。
		if (tier < pattern.required_tier) {
			return std::unexpected{core::Error::NotFound};
		}
		if (pattern.granted_skill >= static_cast<uint32_t>(core::data::SKILL_COUNT)) {
			return std::unexpected{core::Error::NotFound};
		}
		return pattern.granted_skill;
	}
	return std::unexpected{core::Error::NotFound};
}

EurekaGain species_eureka(core::data::Species species, uint32_t previous_kills) noexcept {
	EurekaGain gain{};
	if (previous_kills != 0 || !species_valid(species)) {
		return gain; // 非首杀 / 非法物种：无尤里卡
	}
	const std::size_t index = species_index(species);
	if (index >= core::data::SPECIES_EUREKA.size()) {
		return gain;
	}
	const core::data::SpeciesEureka& row = core::data::SPECIES_EUREKA[index];
	if (row.species != species) {
		return gain;
	}
	gain.tech = row.tech;
	gain.culture = row.culture;
	return gain;
}

bool apply_eureka(core::tribe::Tribe& tribe, const EurekaGain& gain) noexcept {
	if (gain.culture == 0) {
		return false;
	}
	if (static_cast<std::size_t>(gain.tech) >= static_cast<std::size_t>(core::data::Tech::Count)) {
		return false;
	}
	// Q15 单槽位：只有正在研究该科技时才推进进度；否则不缓存、返回 false。
	if (tribe.researching != gain.tech) {
		return false;
	}
	if (has_tech(tribe, gain.tech)) {
		return false; // 已点亮的科技不再吃尤里卡
	}
	const uint32_t cost = research_cost(tribe, gain.tech);
	if (cost == 0) {
		return false;
	}
	const float cap = static_cast<float>(cost);
	// NaN 安全：!(progress < cap) 在 progress >= cost 或 progress 为 NaN 时都成立。
	if (!(tribe.research_progress < cap)) {
		return false;
	}
	const float advanced = tribe.research_progress + static_cast<float>(gain.culture);
	tribe.research_progress = advanced < cap ? advanced : cap;
	return true;
}

} // namespace core::tribe
