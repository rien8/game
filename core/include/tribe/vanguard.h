#pragma once

// 先遣开拓队 Vanguard (plan §2.6 / design doc §4.3): 组建、行军、遭遇、定居与多聚落调拨。
//
// P1.6 初始数值（VanguardRules 默认值，P1.9 用 CLI key=value 扫参）:
//   * 组建门槛：主城人口 ≥ 15；消耗粮 200 / 木 100 / 石 50；需科技【木轮推车】
//     (Tech::Wheelbarrow) 或【独木舟】(Tech::DugoutCanoe)，二者任一即可；
//   * 队伍 1~5 人，成员必须属于主城（origin.jobs 中登记）；随队口粮默认 20 天；
//   * 行军：每 tick 朝 target 走 1 格（先 x 后 y；该轴是水域/越界则换另一轴；
//     两轴都被挡则原地等待），每移动日 supplies_days - 1，归零则队伍失活；
//   * 遭遇（Q5 日常小接触的抽象结算，不触发战棋）: 每移动日按
//     encounter_chance_per_mille（默认 150‰ = 15%/日）掷骰；
//       enemy_power = 40 + rng.below(80)                       // 40..119
//       party_power = member_count × 30 + supplies_days
//       party_won   = party_power >= enemy_power
//     战败：members_lost = ceil(member_count × 300‰)，口粮 ×2/3；全员损失、或
//     口粮归零 → alive=false。胜/败都会把 days_since_encounter 清零；
//   * 定居：仅 arrived && alive；新聚落沿用小型氏族初始建筑包（StarterKitId::
//     SmallClanBrief）的「建筑部分」，不重复发放初始包资源；人口 = 幸存成员数；
//   * 多聚落调拨：需科技【驿道商路】(Tech::PostRoads)，all-or-nothing。
//
// 确定性：本文件所有随机数只取自调用方传入的 core::Rng；同 seed + 同指令序列
// 结果逐位一致（P1.7 A6 的前置条件）。

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "tribe/tribe_types.h"
#include "world/region_types.h"
#include "world/world_map.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace core::tribe {

using core::world::DomainLayout;
using core::world::WorldMap;

// Vanguard::members 的槽位数（plan §2.6: 先遣队 3~5 人，取上限 5 作为数组容量）。
inline constexpr std::size_t VANGUARD_MEMBER_SLOTS = 5;

// 大地图上的独立先遣队单位。
struct Vanguard {
	VanguardId id{};
	SettlementId origin{};                                  // 母城
	std::array<HumanId, VANGUARD_MEMBER_SLOTS> members{};   // 成员（前 member_count 个有效）
	uint8_t member_count{};
	TilePos pos{};                                          // 当前大地图位置
	TilePos target{};                                       // 目标位置
	uint8_t supplies_days{};                                // 随队口粮天数（每天 -1，归零失活）
	uint16_t travel_days{};
	uint8_t days_since_encounter{};
	bool arrived{};
	bool settled{};
	bool alive{};
};

struct VanguardRules {
	uint16_t min_population{15};                        // 主城人口下限
	uint32_t cost_grain{200};
	uint32_t cost_wood{100};
	uint32_t cost_stone{50};
	// P1.9/Q20：20 → 40 天。大泽/水路绕行时常在原 20 天口粮内走不到目标，
	// 先遣队会整队饿死；40 天覆盖 128² 地图上 16 格内目标的最坏绕行。
	uint8_t default_supplies{40};                       // 随队口粮天数
	PerMille encounter_chance_per_mille{100};           // 每移动日遭遇概率（P1.9：150 → 100）
	PerMille members_lost_on_encounter_per_mille{300};  // 战败时成员损失比例
	// P1.9：拥有独木舟（DugoutCanoe）后先遣队可涉水行军（大泽/水网地图必需）。
	bool water_travel{false};
};

struct VanguardPool {
	std::vector<Vanguard> vanguards{};
	VanguardId next_id{};
};

// 组建：校验人口/资源/科技（木轮推车或独木舟）、从聚落扣资源与人口、写入队伍。
// 失败码：InvalidArgument（成员数不在 1..5 / 重复 / 非法 id）、InsufficientPopulation
// （人口 < min_population 或成员多于人口）、PrerequisiteMissing（交通科技未解锁）、
// InsufficientResource（粮/木/石不足）、NotFound（成员不在 origin.jobs 登记中）。
[[nodiscard]] std::expected<VanguardId, core::Error> form_vanguard(
	VanguardPool& pool,
	Settlement& origin,
	const Tribe& tribe,
	std::span<const HumanId> members,
	TilePos target
) noexcept;

// 改目标：仅存活且未定居的队伍可改；改完后 arrived 重算（pos == target 时为 true）。
[[nodiscard]] std::expected<void, core::Error> move_vanguard(
	VanguardPool& pool,
	VanguardId id,
	TilePos target
) noexcept;

struct VanguardEncounter {
	bool occurred{};
	uint32_t enemy_power{};
	bool party_won{true};
	uint8_t members_lost{};
	bool supplies_lost{};
};

struct VanguardStepResult {
	bool arrived{};
	bool settled{};
	VanguardEncounter encounter{};
};

// 每天一步：向 target 走 1 格（Chebyshev 直线，先 x 后 y，遇水绕行；两轴皆堵原地
// 等待）。已抵达的队伍保持原地、不再消耗口粮。找不到/已定居/已失活的 id 返回全零
// 结果（本接口不返回 expected，避免行军结算被错误码污染）。
[[nodiscard]] VanguardStepResult step_vanguard(
	VanguardPool& pool,
	VanguardId id,
	const WorldMap& map,
	const DomainLayout& layout,
	core::Rng& rng,
	const VanguardRules& rules
) noexcept;

// 抵达后定居：把队伍转成新聚落（追加到 settlements 并返回新 id）。
// 新聚落 id 由 settlements 里现有最大 id + 1 推导；owner = tribe.id；center = 队伍
// 当前位置；population = 幸存成员数；建筑来自 SmallClanBrief（资源不重复发）。
// 失败码：NotFound、EntityDead（alive=false）、InvalidState（未抵达）、
// AlreadyExists（已定居或目标格已有聚落中心）。
[[nodiscard]] std::expected<SettlementId, core::Error> settle_vanguard(
	VanguardPool& pool,
	VanguardId id,
	std::vector<Settlement>& settlements,
	const Tribe& tribe
) noexcept;

// 多聚落协同：主城 ↔ 分部资源调拨（驿道商路未解锁时返回 PrerequisiteMissing）。
// all-or-nothing：来源库存不足时返回 InsufficientResource 且两边库存都不变。
[[nodiscard]] std::expected<void, core::Error> transfer_resources(
	Tribe& tribe,
	Settlement& from,
	Settlement& to,
	core::data::ResourceKind kind,
	uint32_t amount
) noexcept;

// 本部落所有聚落的人口合计（owner == tribe.id），饱和到 uint16。
[[nodiscard]] uint16_t total_population(
	const Tribe& tribe,
	std::span<const Settlement> settlements
) noexcept;

} // namespace core::tribe
