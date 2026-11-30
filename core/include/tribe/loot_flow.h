#pragma once

// P2.7 掉落 / 锻造 / 尤里卡结算（流 C；plan §2.5 斩兽夺魄、§4.5 科技与尤里卡、§5 A7）.
//
// 数据表在 data/{loot_defs,forge_defs,item_defs,species_defs,tech_defs}.h，本头文件只
// 暴露运行时结算 API。三条链路：
//
//   1) 斩兽夺魄 roll_loot：
//        过滤 needs_part_break 条目（部位未破坏则跳过）
//        → 按 weight 加权抽一次条目（P2.7 先做「每次击杀 1 条目」，不发明多条目规则）
//        → 在 [min_amount, max_amount] 内均匀取数量
//        → 乘首杀倍率（previous_kills == 0 时 1500‰）与难度倍率 difficulty_loot_mul
//        → 向下取整但至少 1
//        → item_for_loot(kind) 折算成 Item，同一 Item 合并数量。
//      部位约定：LootEntry.needs_part_break 没有部位编号字段，按条目下标 j 对应
//      part_break_mask 的第 j 位（bit_of(j)，j = 0..entries.size()-1，最多 4 位）。
//
//   2) 百工坊锻造 forge_item：
//        按 FORGE_RECIPES 表序找「材料够 + 建筑在场 + 科技点亮」的第一个配方。
//        材料口径：ForgeRequest.input_kind/input_amount 是调用方声明的可投入量；
//        extra_kind/extra_amount 是另一类材料的可投入量。Tribe 没有 Item 库存字段，
//        真正的物品扣除由调用方完成，本函数只做可用性判定与产物选择（契约缺口见
//        data/forge_defs.h 头注释）。
//
//   3) 尤里卡 species_eureka / apply_eureka：
//        首杀（previous_kills == 0）返回 (科技, 绝对文化点数)；非首杀返回 Count/0。
//        Q15 单槽位：只有 tribe.researching == gain.tech 时才推进 research_progress，
//        否则返回 false 且不缓存（Tribe 没有 per-tech 尤里卡进度字段）。
//
// 确定性（gate G4）：随机只从调用方传入的 core::Rng 取；掉落/锻造全部整数/定点运算。
// 唯一的 float 是既有 Tribe::research_progress：apply_eureka 只把整数 culture 累加进该字段
// 并夹到整数成本，不产生随机分支，因此跨 debug/release 仍然一致。
// 同 seed + 同 LootContext → LootRoll 逐位一致。

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/rng.h"
#include "data/forge_defs.h"
#include "data/item_defs.h"
#include "data/loot_defs.h"
#include "data/species_defs.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

namespace core::tribe {

// LootRoll 的固定槽位数（WORLD_SIM 侧按此结构拷贝回写）。
inline constexpr std::size_t LOOT_ROLL_SLOTS = 4;
// 首杀掉落数量倍率：1500‰ = +50%（P2.7 出口门「首次击杀新物种」口径）。
inline constexpr core::PerMille FIRST_KILL_LOOT_MUL = 1500;
// 非首杀倍率：1000‰ = 不加成。
inline constexpr core::PerMille NORMAL_LOOT_MUL = core::PER_MILLE_ONE;

// 一次击杀的掉落结果：count 个有效槽位，(items[i], amounts[i]) 即物品与数量。
// 未用槽位保持值初始化（items = BeastBone，amounts = 0）。
struct LootRoll {
	std::array<core::data::Item, LOOT_ROLL_SLOTS> items{};
	std::array<uint8_t, LOOT_ROLL_SLOTS> amounts{};
	uint8_t count{0};
};

// 掉落上下文：物种、部位破坏掩码（bit i = 第 i 个部位已破坏）、击杀前该物种击杀数、
// 难度掉落倍率（per-mille，标准难度 1000）。
struct LootContext {
	core::data::Species species{};
	uint32_t part_break_mask{0};
	uint32_t previous_kills{0};
	uint16_t difficulty_loot_mul{1000};
};

// 斩兽夺魄：按 data/loot_defs.h 的结算流程返回本次击杀掉落。
[[nodiscard]] LootRoll roll_loot(const LootContext& context, core::Rng& rng) noexcept;

// 首杀加成（per-mille）：previous_kills == 0 → 1500，否则 1000。
[[nodiscard]] core::PerMille first_kill_loot_mul(uint32_t previous_kills) noexcept;

// 锻造请求：调用方已经确认工坊在场（workshop_present + workshop），并把可投入的材料
// 数量报给本函数；tribe 只用于 has_tech 科技校验（为 nullptr 时按无科技处理）。
struct ForgeRequest {
	core::data::ItemKind input_kind{};
	uint8_t input_amount{0};
	core::data::Building workshop{core::data::Building::PrimitiveWorkshop};
	bool workshop_present{false};
	const core::tribe::Tribe* tribe{nullptr};
};

// 选配方并返回产物：材料够 + 建筑在场 + 科技点亮 → 第一个可造配方的 output；
// 否则失败（材料不足 = InsufficientResource，建筑/科技不满足 = PrerequisiteMissing，
// 非法枚举参数 = InvalidArgument）。
[[nodiscard]] std::expected<core::data::Item, core::Error> forge_item(
	const ForgeRequest& request,
	core::data::ItemKind extra_kind,
	uint8_t extra_amount
) noexcept;

// 兽纹授予：按 species 查 BEAST_PATTERNS 返回 SkillId 原值；非妖王/灾厄或无映射 → NotFound。
[[nodiscard]] std::expected<uint32_t, core::Error> beast_pattern_skill(core::data::Species species) noexcept;

// 首次击杀尤里卡：返回 (科技, 绝对文化点数)；无映射/非首杀 → Tech::Count / 0。
struct EurekaGain {
	core::data::Tech tech{core::data::Tech::Count};
	uint16_t culture{0};
};
[[nodiscard]] EurekaGain species_eureka(core::data::Species species, uint32_t previous_kills) noexcept;

// 把尤里卡写进科技进度（Q15 单槽位）：只有 tribe.researching == gain.tech 且该科技
// 尚未点亮时，才把 culture 推进 research_progress（上限 = research_cost）；
// 其它情况返回 false 且不缓存（非当前在研科技的尤里卡按 Q15 丢弃）。
[[nodiscard]] bool apply_eureka(core::tribe::Tribe& tribe, const EurekaGain& gain) noexcept;

} // namespace core::tribe
