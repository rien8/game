#pragma once

// WorldSim: 纯 C++ 模拟核的唯一门面 (plan §2.6 / P1.7).
//
//   create(StartConfig) -> std::expected<WorldSim, Error>
//   step(n)             -> 推进 n 个 tick（1 tick = 1 天，世界不冻结）
//   submit(Command)     -> std::expected<CommandAck, CmdError>
//   events() / snapshot() / state_hash() / stats()
//
// 机器人与 Godot 桥接都只通过这一层操作世界：CLI 矩阵跑出的平衡结论在游戏里
// 同样成立。

#include "agent/beast.h"
#include "agent/beast_ecology.h"
#include "agent/human.h"
#include "agent/utility_ai.h"
#include "base/error.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "heaven/heaven_law.h"
#include "sim/combat_resolver.h"
#include "sim/commands.h"
#include "sim/events.h"
#include "sim/snapshot.h"
#include "sim/start_config.h"
#include "tribe/research.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"
#include "tribe/vanguard.h"
#include "world/region_types.h"
#include "world/spawn_guarantee.h"
#include "world/world_gen.h"

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace core::sim {

struct SimStats {
	Tick tick{};
	uint32_t humans{};
	uint32_t beasts{};
	uint32_t settlements{};
	uint32_t tribes{};
	uint32_t surges{};
	uint32_t tribulations{};
	uint32_t vanguards{};
	int64_t grain_total{};
	int64_t wood_total{};
	uint64_t tech_mask_player{};
	float prestige_player{};
	uint16_t max_generation{};
	float faith_total{};
};

// 引导/UI 层只读状态快照（纯数值与布尔标记，不含任何引导文案）。
struct TutorialStateSnapshot {
	bool has_selected_focus{false};
	uint32_t equipped_weapon_roles{0};
	uint32_t battles_won{0};
	bool has_crafted_or_imprinted{false};
	uint32_t sub_tribe_count{0};
	bool has_surplus_for_vanguard{false};
	core::BeastId tutorial_beast{};
	bool tutorial_beast_alive{false};
	TilePos tutorial_beast_pos{};
	SettlementId capital_id{};
	TilePos capital_pos{};
};

class WorldSim {
public:
	WorldSim() noexcept = default;
	WorldSim(WorldSim&&) noexcept = default;
	WorldSim& operator=(WorldSim&&) noexcept = default;
	WorldSim(const WorldSim&) = delete;
	WorldSim& operator=(const WorldSim&) = delete;

	// 生成世界 → 保底出生点 → 初始聚落与个体 → 初始兽群 → 邻族。
	[[nodiscard]] static std::expected<WorldSim, core::Error> create(const StartConfig& config) noexcept;

	// 推进 n 天。事件日志每 tick 清空，因此 step(1) 后 events() 只含当 tick。
	void step(uint32_t ticks) noexcept;

	[[nodiscard]] std::expected<CommandAck, CmdError> submit(const Command& command) noexcept;

	// --- 只读访问 ---
	[[nodiscard]] Tick tick() const noexcept { return m_tick; }
	[[nodiscard]] const core::world::WorldMap& map() const noexcept { return m_map; }
	[[nodiscard]] const core::world::DomainLayout& layout() const noexcept { return m_layout; }
	[[nodiscard]] const core::heaven::HeavenState& heaven() const noexcept { return m_heaven; }
	[[nodiscard]] std::span<const core::agent::Human> humans() const noexcept { return m_humans; }
	[[nodiscard]] std::span<const core::agent::Beast> beasts() const noexcept { return m_beasts.beasts; }
	[[nodiscard]] std::span<const core::tribe::Settlement> settlements() const noexcept { return m_settlements; }
	[[nodiscard]] std::span<const core::tribe::Tribe> tribes() const noexcept { return m_tribes; }
	[[nodiscard]] std::span<const core::tribe::Vanguard> vanguards() const noexcept { return m_vanguards.vanguards; }
	[[nodiscard]] const StartConfig& start_config() const noexcept { return m_config; }
	[[nodiscard]] core::data::Domain player_domain() const noexcept { return m_player_domain; }
	[[nodiscard]] TilePos player_spawn() const noexcept;
	[[nodiscard]] const EventLog& events() const noexcept { return m_events; }
	[[nodiscard]] const core::agent::UtilityAi& utility_ai() const noexcept { return m_ai; }
	[[nodiscard]] SimStats stats() const noexcept;
	[[nodiscard]] TutorialStateSnapshot tutorial_state() const noexcept;
	[[nodiscard]] bool grant_starting_supplies(int32_t grain, int32_t wood) noexcept;
	[[nodiscard]] Snapshot snapshot() const;
	[[nodiscard]] uint64_t state_hash() const noexcept;

private:
	// 每 tick 的固定顺序（确定性契约，改动即 A6 基线变更）：
	//   1) heaven.step_surges     2) heaven 天罚结算
	//   3) tribe 每日结算         4) agent Utility AI 决策
	//   5) beast ecology          6) vanguard 行军
	//   7) 天罚结果结算（属性/死亡/掉落）
	void step_once() noexcept;

	void step_heaven() noexcept;
	void step_tribes() noexcept;
	void step_individuals() noexcept;
	void step_ecology() noexcept;
	void step_vanguards() noexcept;
	void resolve_tribulation_outcomes() noexcept;
	void resolve_raids() noexcept;
	void collect_events() noexcept;

	[[nodiscard]] std::expected<void, core::Error> spawn_world_population() noexcept;
	[[nodiscard]] std::expected<void, core::Error> spawn_player_colony() noexcept;
	void spawn_neighbor_colonies() noexcept;
	[[nodiscard]] core::agent::Human make_human(
		SettlementId settlement,
		TribeId tribe,
		TilePos pos,
		core::data::Bloodline bloodline,
		core::Rng& rng
	) noexcept;
	void place_beast_spawns() noexcept;

	[[nodiscard]] std::expected<CommandAck, CmdError> apply_command(const Command& command) noexcept;
	[[nodiscard]] core::tribe::Settlement* find_settlement(SettlementId id) noexcept;
	[[nodiscard]] const core::tribe::Settlement* find_settlement(SettlementId id) const noexcept;
	[[nodiscard]] core::tribe::Tribe* player_tribe() noexcept;
	[[nodiscard]] const core::tribe::Tribe* player_tribe() const noexcept;
	[[nodiscard]] core::agent::Human* find_human(HumanId id) noexcept;

	// --- state ---
	StartConfig m_config{};
	core::data::Domain m_player_domain{core::data::Domain::FertilePlains};
	TilePos m_player_spawn{};

	Tick m_tick{0};
	core::world::WorldMap m_map{};
	core::world::DomainLayout m_layout{};
	core::world::WorldGenResult m_world_gen{};

	core::heaven::HeavenState m_heaven{};
	core::heaven::HeavenConfig m_heaven_config{};

	std::vector<core::agent::Human> m_humans{};
	core::agent::BeastPool m_beasts{};
	core::agent::BeastEcologyConfig m_ecology_config{};
	core::agent::UtilityAi m_ai{};

	std::vector<core::tribe::Tribe> m_tribes{};
	std::vector<core::tribe::Settlement> m_settlements{};
	core::tribe::VanguardPool m_vanguards{};
	core::tribe::VanguardRules m_vanguard_rules{};

	EventLog m_events{};

	// 每个子系统独立种子流 (plan §2.2): 互不影响、可逐位复现。
	core::Rng m_rng_world{};
	core::Rng m_rng_terrain{};
	core::Rng m_rng_agent{};
	core::Rng m_rng_tribe{};
	core::Rng m_rng_heaven{};
	core::Rng m_rng_loot{};

	uint32_t m_next_human_raw{1};
	uint32_t m_next_tribe_raw{1};
	uint32_t m_next_settlement_raw{1};
	uint32_t m_next_beast_raw{1};

	uint64_t m_raid_count{0};
	uint64_t m_births{0};
	uint64_t m_deaths{0};
	std::vector<uint64_t> m_discovered_veins{};

	struct MilestoneTracker {
		bool focus_selected{false};
		bool first_spirit_gather_emitted{false};
		bool first_tribulation_warn_emitted{false};
		bool first_battle_win_emitted{false};
		bool first_sub_tribe_built_emitted{false};
		bool first_hunt_beast_spawned{false};
		bool first_surge_guided{false};
		uint32_t battles_won{0};
		bool crafted_or_imprinted{false};
		core::BeastId tutorial_beast{};
	};
	MilestoneTracker m_milestones{};
};

} // namespace core::sim
