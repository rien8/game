#pragma once

// 战棋对局门面 (P2.1 / P2.2 / P2.3)：棋盘 + 单位 + CTB，回合制动作入口。
//
// 设计依据：doc/chieftain/chieftain_plan.md §2.4；execution_phases.md P2.1–P2.3。
// 约定：
//   * 只有 current() 单位可以行动，其余单位调用任何动作返回 Error::InvalidState；
//   * 所有可预期失败走 std::expected + core::Error，绝不抛异常；
//   * 同 setup（同 seed / 同单位顺序 / 同指令序列）逐位确定：state_hash 完全一致；
//   * 战斗独立 RNG 流：core::Rng::from_stream(seed, RngStream::Tactics)（plan §2.2）。
// 本头文件只放声明；实现见 core/src/tactics/battle_sim.cpp。

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

#include "base/error.h"
#include "base/hex.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/skill_defs.h"
#include "data/weapon_defs.h"
#include "tactics/battle_combat.h"
#include "tactics/battle_types.h"

namespace core::tactics {

struct BattleSetup {
	uint32_t width{13};
	uint32_t height{11};
	uint64_t seed{};
	std::vector<BattleUnit> units{};
	// P2.1 增补：可选的初始地块（按 odd-r offset 行主序，size 必须 == width*height）。
	// 为空时全图 Plain；P2.4 战场生成直接填这个字段。
	std::vector<BattleTile> tiles{};
};

struct BattleOutcome {
	bool finished{};
	Team winner{Team::Player};
	uint32_t turns{};
};

class BattleSim {
public:
	// 校验并构建对局：
	//   * width/height ∈ [3, 64]，units 非空，坐标在界内且互不重叠；
	//   * 显式 id 冲突 → AlreadyExists；id 为 INVALID 时按单位顺序补 1..N；
	//   * hp 为 0 时按满血、stance 为 0 时按满架势、ap 按 ap_max 入场（友好归一化）；
	//   * RNG 来自 seed 的 Tactics 流，保证同 setup / 同指令序列逐位确定。
	[[nodiscard]] static std::expected<BattleSim, core::Error> create(
		const BattleSetup& setup
	) noexcept;

	[[nodiscard]] const HexBoard& board() const noexcept { return m_board; }
	[[nodiscard]] std::span<const BattleUnit> units() const noexcept { return m_units; }
	[[nodiscard]] const BattleUnit* unit(BattleUnitId id) const noexcept;
	[[nodiscard]] BattleUnitId current() const noexcept; // 无当前单位时返回 INVALID
	[[nodiscard]] core::Rng& rng() noexcept { return m_rng; }
	[[nodiscard]] const CtbTimeline& timeline() const noexcept { return m_timeline; }

	// 移动：按地形耗 AP 的最短路（Dijkstra）。不可达 / AP 不足 / 越界返回错误。
	// ZOC：离开敌方 Tank 相邻格每步额外 +1 AP，并触发该 Tank 的借机攻击（普攻，不耗其 AP）。
	[[nodiscard]] std::expected<void, core::Error> move(BattleUnitId id, HexPos target) noexcept;
	// 当前 AP 内可达格（含起点），按 odd-r offset 的 (x, y) 升序。
	[[nodiscard]] std::vector<HexPos> reachable(BattleUnitId id) const;
	// 当前武器射程内可攻击格，按 (x, y) 升序。
	[[nodiscard]] std::vector<HexPos> attack_range(BattleUnitId id) const;

	// 普攻（1 AP）：使用 current 单位主手武器的射程与元素，结算见 battle_combat.h。
	[[nodiscard]] std::expected<CombatResult, core::Error> attack(
		BattleUnitId id,
		BattleUnitId target
	) noexcept;
	// 战技：必须是当前技能栏（主/副手武器）中的招式，且通过冷却 / AP / 射程检查。
	// 元素系技能落地后会改写目标区域地块元素并结算连锁溅射。
	[[nodiscard]] std::expected<CombatResult, core::Error> use_skill(
		BattleUnitId id,
		core::data::Skill skill,
		HexPos target
	) noexcept;
	// 主副手互换（战斗中换装）：1 AP，换完立即改变定位 / 射程 / 技能栏。
	[[nodiscard]] std::expected<void, core::Error> swap_weapon(BattleUnitId id) noexcept;
	// 待机：结束本回合（AP 清零并推进 CTB）。
	[[nodiscard]] std::expected<void, core::Error> wait(BattleUnitId id) noexcept;
	// 防御：1 AP，本回合受到的伤害 -40%。
	[[nodiscard]] std::expected<void, core::Error> defend(BattleUnitId id) noexcept;
	// 撤离：站在棋盘边缘（P2.6 前默认撤离格）时撤出战场，单位退出时间轴。
	[[nodiscard]] std::expected<void, core::Error> retreat(BattleUnitId id) noexcept;

	// 推进 CTB：当前单位重排，下一单位开始回合（眩晕单位自动跳过）。
	void end_turn() noexcept;

	// 覆盖棋盘 + 单位 + 时间轴 + RNG 的全部可变状态（AGENT 无 padding 直哈希约定）。
	[[nodiscard]] uint64_t state_hash() const noexcept;
	[[nodiscard]] BattleOutcome outcome() const noexcept;

	// P2.2/P2.5 增补查询：本回合防御姿态 / 眩晕（架势击破待跳过）/ 已撤离。
	[[nodiscard]] bool defending(BattleUnitId id) const noexcept;
	[[nodiscard]] bool stunned(BattleUnitId id) const noexcept;
	[[nodiscard]] bool extracted(BattleUnitId id) const noexcept;
	// 本场累计借机攻击次数（ZOC 单测 / P2.5 威胁表用）。
	[[nodiscard]] uint32_t opportunity_attacks() const noexcept { return m_opportunity_attacks; }

private:
	struct UnitRuntime {
		bool defending{};
		bool stunned{};
		bool extracted{};
	};

	BattleSim() noexcept = default;

	[[nodiscard]] std::size_t index_of(BattleUnitId id) const noexcept;
	[[nodiscard]] std::size_t unit_slot_at(HexPos pos) const noexcept; // 占位单位下标，无则 size
	[[nodiscard]] bool hostile(BattleUnitId a, BattleUnitId b) const noexcept;
	[[nodiscard]] bool on_extraction_tile(HexPos pos) const noexcept;
	[[nodiscard]] int32_t effective_range_min(const BattleUnit& unit) const noexcept;
	[[nodiscard]] int32_t effective_range_max(const BattleUnit& unit) const noexcept;
	[[nodiscard]] bool occupied(HexPos pos, BattleUnitId ignore) const noexcept;
	[[nodiscard]] bool in_enemy_zoc(HexPos pos, Team mover_team) const noexcept;

	void start_turn(std::size_t index) noexcept;
	void begin_next_turn(bool advance_current) noexcept;
	void retire_unit(std::size_t index) noexcept;
	void run_opportunity_attacks(
		std::size_t mover_index,
		HexPos from,
		HexPos to
	) noexcept;
	void fill_move_grid(
		const BattleUnit& mover,
		uint32_t budget,
		std::vector<uint32_t>& distance,
		std::vector<HexPos>& predecessor
	) const;

	HexBoard m_board{};
	std::vector<BattleUnit> m_units{};
	std::vector<UnitRuntime> m_runtime{};
	CtbTimeline m_timeline{};
	core::Rng m_rng{};
	uint64_t m_seed{};
	uint32_t m_turns{};
	uint32_t m_opportunity_attacks{};
};

} // namespace core::tactics
