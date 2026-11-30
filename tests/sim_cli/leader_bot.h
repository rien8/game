#pragma once

// 首领机器人 (plan §4.10 / P1.8): 每个域一套保底解脚本，**只通过公开指令接口**操作
// (submit(Command) + 只读访问器)，不碰任何内部状态。这样 A1 的 100% 存活结论
// 在游戏里同样成立。

#include "sim/commands.h"
#include "sim/world_sim.h"

#include <cstdint>

namespace cli {

struct BotStats {
	uint32_t commands_sent = 0;
	uint32_t commands_accepted = 0;
	uint32_t commands_rejected = 0;
	uint32_t research_started = 0;
	uint32_t buildings_queued = 0;
	uint32_t vanguards_formed = 0;
	uint32_t vanguards_settled = 0;
	core::sim::CmdError last_vanguard_error{core::sim::CmdError::None};
};

class LeaderBot {
public:
	explicit LeaderBot(core::data::Domain domain) noexcept;

	// 开局第一天：设发展倾向、科研、初始劳力配比。
	void apply_opening(core::sim::WorldSim& sim) noexcept;

	// 每个 tick 调一次（内部按 day 节流，不必自己控制频率）。
	void tick(core::sim::WorldSim& sim, uint32_t day) noexcept;

	[[nodiscard]] const BotStats& stats() const noexcept { return m_stats; }

private:
	void set_labor(core::sim::WorldSim& sim, const std::array<uint16_t, 5>& weights) noexcept;
	void choose_research(core::sim::WorldSim& sim) noexcept;
	void try_build(core::sim::WorldSim& sim, uint32_t day) noexcept;
	void try_vanguard(core::sim::WorldSim& sim, uint32_t day) noexcept;
	[[nodiscard]] bool submit(core::sim::WorldSim& sim, const core::sim::Command& command) noexcept;

	core::data::Domain m_domain{};
	BotStats m_stats{};
	uint8_t m_tech_priority_index{0};
	uint32_t m_last_build_day{0};
	uint32_t m_last_vanguard_day{0};
	bool m_opening_done{false};
};

} // namespace cli
