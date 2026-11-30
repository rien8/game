#pragma once

// 妖王多部位 (P2.5)：独立血条 / 技能 / 时间轴 / 部位破坏。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4「大型单位」（体型 1/3/4/7 格、
//          BossPart[] 独立血条/技能/时间轴、部位破坏禁用对应技能、断翼→禁飞）；
//          doc/code_artifact.md §5.3「大型妖兽多格体型与部位破坏」；
//          doc/chieftain/execution_phases.md P2.5。
//
// 约定（全部整数，确定性）：
//   * 部位数量 = 物种体型：1 → 0 个部位（祥兽/凶兽没有独立部位），3/4/7 → 3/4/7 个；
//   * 每个部位有独立 hp/hp_max、speed 与 next_act；next_act 是绝对刻度（初值
//     1000/speed），BossPartSetup::clock 单调累加 tick；step_boss_part_timeline()
//     每次推进后只让「已到期且 next_act 最小（并列看 index）」的一个部位行动；
//   * 部位技能受部位驱动：部位 destroyed 后，仅由该部位驱动的技能不可用；
//     多个部位共享同一技能时，只要还有存活部位驱动就仍然可用；
//   * disables_flight=true 的部位被破坏 → owner.flying=false、owner.flight_disabled=true
//     （flight_disabled 用于区分「本就不会飞」和「被断翼」）；
//   * 随机只来自 core::splitmix64_mix(seed) 混合，同 (species, seed) 两次生成逐位一致。
//
// 部位技能表不在 data::SpeciesDef 里（Q16 同类数据缺口）：本阶段用固定异兽战技池
// 按 (部位, 槽位) 确定性指派；P2.6/P2.7 若要主题化部位技能，只改本文件的池表即可。

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>

#include "base/error.h"
#include "data/defs_common.h"
#include "data/species_defs.h"
#include "tactics/battle_types.h"

namespace core::tactics {

// 体型 3/4/7 的妖王最多 8 个部位（data_artifact §5.3 的多格体型上限）。
inline constexpr std::size_t BOSS_PART_CAPACITY = 8;
// 「没有部位 / 没有断翼部位」哨兵。
inline constexpr uint8_t BOSS_PART_NONE = 0xFF;

// 一个独立部位：独立血条 + 独立时间轴 + 驱动技能集合。
struct BossPart {
	uint8_t index{0};      // 0..part_count-1
	uint8_t body_slot{0};  // 对应 BattleUnit 槽位（多格占位时躯体槽下标）
	int32_t hp{0};
	int32_t hp_max{0};
	uint16_t speed{100};   // 部位自身 CTB 速度
	uint16_t next_act{0};  // 绝对刻度：初值 1000/speed，行动后 += 1000/speed
	uint32_t skill_ids[4]{}; // 部位技能（data::Skill 的底层值，受该部位驱动）
	uint8_t skill_count{0};
	bool destroyed{false};
	bool disables_flight{false}; // 断翼→禁飞
};

// 一个妖王的全部部位。
struct BossPartSetup {
	uint8_t part_count{0};
	std::array<BossPart, BOSS_PART_CAPACITY> parts{};

	// --- 契约缺口补位（allow-add：damage_boss_part 签名不带 BattleUnit）---
	// 断翼破坏需要回写 owner.flying / owner.flight_disabled，因此 make_boss_parts()
	// 记录非拥有指针；owner 必须比 setup 活得久（P2.6 战场装配负责生命周期）。
	BattleUnit* owner{nullptr};
	// 部位时间轴共享时钟（单调递增，next_act 与它比较判断到期）。
	uint32_t clock{0};
};

[[nodiscard]] constexpr bool boss_part_index_valid(
	const BossPartSetup& setup,
	uint8_t part_index
) noexcept {
	return part_index < setup.part_count && static_cast<std::size_t>(part_index) < BOSS_PART_CAPACITY;
}

// 由物种数据生成部位表：
//   * body_size 1 → 0 部位；3/4/7 → 3/4/7 部位；其它 → Error::InvalidArgument；
//   * 同时按物种特性（species_is_flying）写 unit.flying，并清空 unit.flight_disabled；
//   * 部位血量/速度由 species 六维 + seed 千分比扰动确定性生成（无浮点）。
[[nodiscard]] std::expected<BossPartSetup, core::Error> make_boss_parts(
	const core::data::SpeciesDef& species,
	BattleUnit& unit,
	uint64_t seed
) noexcept;

// 损坏结算：hp -= damage；hp<=0 → destroyed=true、hp=0；
// 若该部位 disables_flight，则同步置 owner.flying=false、owner.flight_disabled=true。
// 返回「结算后该部位是否 destroyed」（非法 part_index → false；已毁部位重复调用 → true）。
[[nodiscard]] bool damage_boss_part(
	BossPartSetup& setup,
	uint8_t part_index,
	int32_t damage
) noexcept;

// 妖王每 tick 推进部位时间轴：clock += tick_advance，返回本次行动的 part_index；
// 无部位到期 → BOSS_PART_NONE。destroyed 部位不参与调度。
[[nodiscard]] uint8_t step_boss_part_timeline(
	BossPartSetup& setup,
	uint16_t tick_advance
) noexcept;

// --- 查询辅助（AI / UI / 测试）------------------------------------------------

// 越界返回 nullptr。
[[nodiscard]] const BossPart* boss_part_at(
	const BossPartSetup& setup,
	uint8_t part_index
) noexcept;

// 该部位是否还能驱动 skill_id（部位存活且技能在该部位的 skill_ids[0..skill_count)）。
[[nodiscard]] bool boss_part_skill_available(
	const BossPartSetup& setup,
	uint8_t part_index,
	uint32_t skill_id
) noexcept;

// 全局技能可用性：只要存在一个存活部位驱动该技能即可用。
// destroyed 部位驱动的技能 → false（部位破坏禁用技能的核心判定）。
[[nodiscard]] bool boss_skill_available(
	const BossPartSetup& setup,
	uint32_t skill_id
) noexcept;

// 断翼部位下标（disables_flight=true 的部位，无论是否已毁）；没有 → BOSS_PART_NONE。
[[nodiscard]] uint8_t boss_flight_part(const BossPartSetup& setup) noexcept;

// 物种是否飞行（P2.6 战场装配 / 测试共用；筛选 signature 中的「飞」「翼」）。
[[nodiscard]] bool species_is_flying(core::data::Species species) noexcept;

} // namespace core::tactics
