#pragma once

// 首领指令总线 (plan §2.6): 机器人与 Godot 共用同一个入口。
//
// `WorldSim::submit(Command)` 接收这里的 variant，返回 `std::expected<CommandAck, CmdError>`。
// 这样 CLI 矩阵跑出来的平衡结论在游戏里同样成立（plan §2.6 最后一条）。

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <variant>

namespace core::sim {

enum class CmdError : uint8_t {
	None = 0,
	InvalidArgument,
	NotFound,
	InsufficientResource,
	InsufficientPopulation,
	PrerequisiteMissing,
	InvalidTarget,
	Unsupported,
	AlreadyExists,
	CapacityExceeded,
	Count,
};

[[nodiscard]] constexpr std::string_view to_string(CmdError error) noexcept {
	switch (error) {
		case CmdError::None: return "None";
		case CmdError::InvalidArgument: return "InvalidArgument";
		case CmdError::NotFound: return "NotFound";
		case CmdError::InsufficientResource: return "InsufficientResource";
		case CmdError::InsufficientPopulation: return "InsufficientPopulation";
		case CmdError::PrerequisiteMissing: return "PrerequisiteMissing";
		case CmdError::InvalidTarget: return "InvalidTarget";
		case CmdError::Unsupported: return "Unsupported";
		case CmdError::AlreadyExists: return "AlreadyExists";
		case CmdError::CapacityExceeded: return "CapacityExceeded";
		case CmdError::Count: return "Count";
	}
	return "Unknown";
}

// 指令被接受后的回执。`entity` 指向新建/改动的对象（如新建先遣队的 id）。
struct CommandAck {
	bool accepted{false};
	Tick tick{0};
	EntityRef entity{};
};

// --- 具体指令 ---------------------------------------------------------------

struct SetLaborPolicyCmd {
	SettlementId settlement{};
	std::array<uint16_t, core::tribe::LABOR_CHANNEL_COUNT> weights{};
};

struct QueueBuildCmd {
	SettlementId settlement{};
	core::data::Building building{core::data::Building::ThatchHut};
};

struct CancelBuildCmd {
	SettlementId settlement{};
	uint32_t index{0};
};

struct ImproveCmd {
	SettlementId settlement{};
	core::data::Building kind{core::data::Building::Farmland};
	TilePos pos{};
};

struct SetResearchCmd {
	core::data::Tech tech{core::data::Tech::FlintKnapping};
};

struct SetFocusCmd {
	core::data::DevFocus focus{core::data::DevFocus::Farming};
};

struct SetGovernorCmd {
	SettlementId settlement{};
	uint8_t mode{0};  // core::tribe::GovernorMode
	uint8_t order{0}; // core::tribe::GovernorOrder
};

struct FormVanguardCmd {
	SettlementId origin{};
	TilePos target{};
	std::array<HumanId, 5> members{};
	uint8_t member_count{0};
};

struct MoveVanguardCmd {
	VanguardId vanguard{};
	TilePos target{};
};

struct SettleVanguardCmd {
	VanguardId vanguard{};
};

struct PrepareTribulationCmd {
	TribulationId tribulation{};
	uint8_t response{0}; // core::heaven::TribulationResponse
};

struct StartHuntCmd {
	SettlementId origin{};
	BeastId target{};
	std::array<HumanId, 5> members{};
	uint8_t member_count{0};
	bool auto_resolve{true}; // false = 要求战棋（P2.8 后走 tactics）
};

struct TransferResourceCmd {
	SettlementId from{};
	SettlementId to{};
	core::data::ResourceKind kind{core::data::ResourceKind::Grain};
	uint32_t amount{0};
};

using Command = std::variant<
	SetLaborPolicyCmd,
	QueueBuildCmd,
	CancelBuildCmd,
	ImproveCmd,
	SetResearchCmd,
	SetFocusCmd,
	SetGovernorCmd,
	FormVanguardCmd,
	MoveVanguardCmd,
	SettleVanguardCmd,
	PrepareTribulationCmd,
	StartHuntCmd,
	TransferResourceCmd>;

// 指令名字（用于 CLI 报告与日志）。
[[nodiscard]] constexpr std::string_view command_name(const Command& command) noexcept {
	switch (command.index()) {
		case 0: return "SetLaborPolicy";
		case 1: return "QueueBuild";
		case 2: return "CancelBuild";
		case 3: return "Improve";
		case 4: return "SetResearch";
		case 5: return "SetFocus";
		case 6: return "SetGovernor";
		case 7: return "FormVanguard";
		case 8: return "MoveVanguard";
		case 9: return "SettleVanguard";
		case 10: return "PrepareTribulation";
		case 11: return "StartHunt";
		case 12: return "TransferResource";
		default: return "Unknown";
	}
}

} // namespace core::sim
