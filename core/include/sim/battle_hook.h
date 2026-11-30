#pragma once

// P2.8 自动战斗 + 世界回写：把 P2.6 的围猎流程（tactics::run_hunt，AI vs AI）接进 WorldSim。
//
// 职责（一个入口完成「读个体 → 打一场 → 回写世界」）：
//   1) 从 WorldSim 读聚落存活族人（按战力前 8）与目标异兽 → tactics::HuntSetup；
//   2) tactics::run_hunt() 打完一场，得到胜负 / 回合 / 伤亡 / 击杀物种 / 部位破坏 / 贡献度；
//   3) 战果写回 WorldSim：
//        * 玩家方：战棋 hp 写回 Human.hp；hp==0 时非洪荒 → 重伤 30 天（不死），
//          洪荒 → 永久死亡（Death 事件 + 聚落人口/岗位回写）；
//        * 敌方异兽：战棋里 hp==0 → 标记击杀（BeastSlain 事件 + alive=false，沿用
//          既有 kill_beast 口径，不物理 erase 以免 BeastId 失效）；
//        * 战利品：对每个被击杀物种调 tribe::roll_loot()，LootRoll 折算成
//          ResourceKind::BeastMaterial 加进聚落库存（Q30：Item 账本未实现，先折兽材）；
//          首次击杀调 tribe::species_eureka() 给在研科技加绝对 culture（Q28 口径，
//          经 tribe::apply_eureka 推进，科技点亮的 TechResearched 仍由既有的
//          step_research 逻辑在下一 tick 处理）；
//        * 事件：CombatResolved（value=击杀数）、HuntResolved（value=战利品量）、
//          Injured / Death / BeastSlain / EurekaTriggered。
//
// 确定性（gate G4 / A6）：整场战斗只依赖 (seed, sim.tick(), settlement.raw())；
// 战斗随机来自 BattleSim 的 Tactics 流，掉落随机来自本桥接私有的 Loot 流
// （core::Rng::from_stream(battle_seed, RngStream::Loot)），不消耗 WorldSim 既有的
// m_rng_* 序列；回写全部整数，无浮点分支。同 seed + 同世界状态 → 结果逐位一致。
//
// 契约缺口（world_sim.h 冻结，不能加成员 / 友元，逐条对应实现处注释）：
//   * humans()/beasts()/settlements()/tribes()/events() 只暴露只读 span 视图：
//     底层对象本身不是 const，桥接经 core::sim::detail 的可写视图写回
//     （见 world_sim.cpp 末尾「P2.8 私有访问辅助」；const_cast 只去掉视图 const，
//      不改变对象 const 性，与 tests/unit/test_sim_world.cpp 既有做法一致）；
//   * WorldSim 没有「物种击杀账本」：previous_kills 取「本场战斗内该物种已被击杀数」
//     （同场首次击杀 = 0 → 1500‰ 首杀加成，之后 1.. → 1000‰）；
//     last_hunt_loot_trace() 把逐次击杀的 previous_kills 暴露给单测复核；
//   * DifficultyDef 没有 loot 倍率字段：difficulty_loot_mul 借用 yield_mul
//     （安居 1150 / 标准 1000 / 洪荒 850），方向与「安居更宽裕」一致；
//   * HuntResult 不区分 enemy_killed 里的「阵亡」与「撤离」：按 killed_species
//     的物种序列在候选目标上顺序回填（同种混合阵亡/撤离时具体个体可能错配，
//     但击杀数 / 战利品 / 事件口径与战棋结果一致）；
//   * 战棋永久死亡不累加 WorldSim 私有的 m_deaths（无访问入口，只进 state_hash
//     的统计量；事件 / 人口 / 岗位 / 个体存活均正确回写）。
//
// 本头文件只放声明；实现见 core/src/sim/battle_hook.cpp。

#include "agent/beast.h"
#include "agent/human.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/species_defs.h"
#include "sim/events.h"
#include "sim/world_sim.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace core::sim {

// 一场战棋桥接的汇总战果（run_hunt_battle 的返回值，也是写回的审计口径）。
struct HuntBridgeResult {
	bool resolved{false};    // 是否真的跑了一场战棋（false = 建场/配队失败，调用方退回抽象结算）
	bool player_won{false};
	uint32_t turns{0};
	uint32_t enemy_killed{0};    // 战棋里 hp==0 的异兽数（撤离不算击杀）
	uint32_t player_wounded{0};  // 战棋倒地但非永久死亡（安居/标准 → 重伤 30 天）
	uint32_t player_dead{0};     // 永久死亡（仅洪荒）
	uint32_t loot_amount{0};     // 战利品总量（兽材，已写入聚落库存）
	std::array<core::data::Species, 8> killed_species{};
	uint8_t killed_species_count{0};
	uint32_t part_break_mask{0};
	uint32_t battle_hash{0};
	std::array<uint32_t, 8> contribution_damage{}; // 按小队（= 参战族人下标）
	uint8_t contribution_count{0};
};

// 桥接可调项（只影响玩家方伤亡口径；默认值 = 围猎路径的 spec 口径）。
struct HuntBridgeOptions {
	// 本场「倒地即永久死亡」的人数预算（仅 permadeath_tactics 档生效）：
	//   * UINT32_MAX（默认）= 不限制：洪荒里 hp==0 的参战者一律永久死亡；
	//   * 兽袭路径传入抽象结算的伤亡上限（0..参战人数）：超出预算的倒地者按
	//     「抢回的重伤员」处理（hp=1 + 重伤 30 天，不死）。
	// P2.8 平衡缺口 workaround：战棋核 P2.6 数值是 hero-scale（强人类/5000 hp 对练），
	// 直接全量回写会把洪荒人口打崩（A2 复验 36.7% < 60%）；兽袭用抽象伤亡预算
	// 截断单场永久死亡数，围猎（手动指挥）仍按 spec 全量回写。
	uint32_t permadeath_cap{0xFFFFFFFFu};
};

// 用战棋核打一场「聚落守军/猎队 vs 异兽」：从 WorldSim 读个体 → HuntFighters →
// run_hunt → 回写（hp/伤病/死亡/掉落/事件）。参战族人 = 该聚落战力前 8 的活人
// （start hunt 指令里的 members 只做合法性校验：API 签名不含成员列表，属契约缺口）。
// 建场/配队失败（聚落无效、无人、目标全灭、run_hunt 返回错误）→ resolved=false，
// 不产生任何写回，调用方应退回抽象结算。
[[nodiscard]] HuntBridgeResult run_hunt_battle(
	core::sim::WorldSim& sim,
	core::SettlementId settlement,
	std::span<const core::BeastId> targets,
	uint64_t seed
) noexcept;

// 带选项重载（兽袭路径用它传入永久死亡预算；围猎路径用上面的默认重载）。
[[nodiscard]] HuntBridgeResult run_hunt_battle(
	core::sim::WorldSim& sim,
	core::SettlementId settlement,
	std::span<const core::BeastId> targets,
	uint64_t seed,
	const HuntBridgeOptions& options
) noexcept;

// 单次击杀的掉落审计记录（调试 / 单测复核 previous_kills / part_break_mask 口径用）。
struct HuntLootRecord {
	core::data::Species species{core::data::Species::LuShu};
	uint32_t previous_kills{0};
	uint32_t part_break_mask{0};
	uint32_t amount{0}; // 折算成兽材的总量
};

inline constexpr std::size_t HUNT_LOOT_TRACE_CAPACITY = 8;

struct HuntLootTrace {
	std::array<HuntLootRecord, HUNT_LOOT_TRACE_CAPACITY> records{};
	uint8_t count{0};
};

// 最近一次 run_hunt_battle 的逐物种掉落明细（线程局部；每次 run_hunt_battle 开头重置）。
[[nodiscard]] const HuntLootTrace& last_hunt_loot_trace() noexcept;

// --- 冻结头 workaround：WorldSim 私有状态的可写视图 -------------------------
// world_sim.h 不能改（加成员 / 友元都算改冻结契约），因此由 world_sim.cpp 提供
// 「只读 span 视图 → 可写 span」的辅助函数；调用方（battle_hook.cpp）只通过这些
// 入口回写，不直接做任何 const_cast。
namespace detail {

[[nodiscard]] std::span<core::agent::Human> mutable_humans(WorldSim& sim) noexcept;
[[nodiscard]] std::span<core::agent::Beast> mutable_beasts(WorldSim& sim) noexcept;
[[nodiscard]] std::span<core::tribe::Settlement> mutable_settlements(WorldSim& sim) noexcept;
[[nodiscard]] core::tribe::Tribe* mutable_tribe(WorldSim& sim, core::TribeId id) noexcept;

// EventLog 每 tick 由 WorldSim 清空 / 维护，桥接的事件统一经此入口写入（带当前 tick）。
void emit_event(
	WorldSim& sim,
	EventKind kind,
	core::EntityRef primary,
	core::TilePos pos,
	core::TribeId tribe,
	core::SettlementId settlement,
	int32_t value,
	int32_t aux
) noexcept;

} // namespace detail

} // namespace core::sim
