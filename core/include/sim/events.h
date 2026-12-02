#pragma once

// 模拟事件日志 (plan §2.6 "events()" / P1.7).
//
// Events are per-tick: WorldSim clears the log at the start of every step so the
// bridge/CLI can drain "what happened this tick" without a global history. The
// log is a plain value type -- no ownership escapes to the caller.

#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/defs_common.h"

#include <cstdint>
#include <span>
#include <vector>

namespace core::sim {

enum class EventKind : uint8_t {
	None = 0,

	// 天道 (P1.5)
	QiSurgeWarned = 1,
	QiSurgeBurst = 2,
	QiSurgeFaded = 3,
	TribulationBegun = 4,
	TribulationStruck = 5,
	TribulationResolved = 6,

	// 生态 / 战斗
	BeastRaid = 10,
	BeastSlain = 11,
	HuntResolved = 12,
	CombatResolved = 13,

	// 部落
	SettlementFounded = 20,
	TerritoryGrown = 21,
	BuildingCompleted = 22,
	ImprovementBuilt = 23,
	TechResearched = 24,
	EurekaTriggered = 25,
	SpiritVeinDiscovered = 26,

	// 个体生命周期
	Birth = 30,
	Death = 31,
	Starvation = 32,
	Injured = 33,
	TraitMutated = 34,

	// 扩张 / 指令
	VanguardFormed = 40,
	VanguardArrived = 41,
	VanguardSettled = 42,
	VanguardLost = 43,
	CommandRejected = 44,
	CommandAccepted = 45,

	// 进程里程碑（供 UI 层触发 Just-in-Time 引导）
	MilestoneFirstSpiritGather = 50,
	MilestoneFirstTribulationWarn = 51,
	MilestoneFirstBattleWin = 52,
	MilestoneFirstSubTribeBuilt = 53,

	Count = 54,
};

// Compact event record. Field meaning depends on `kind`:
//   value/aux carry numbers (damage, resources, counters); `text_key` is a
//   static localization key for the UI layer (never a dynamically built string).
struct Event {
	EventKind kind{EventKind::None};
	Tick tick{0};
	EntityRef primary{};
	TilePos pos{};
	TribeId tribe{};
	SettlementId settlement{};
	int32_t value{0};
	int32_t aux{0};
	std::span<const char> text_key{};
};

class EventLog {
public:
	EventLog() noexcept = default;

	void clear() noexcept { m_events.clear(); }

	void push(const Event& event) {
		// Hard cap so a pathological tick cannot grow without bound; the bridge
		// drains every tick, so 512 is far above normal volume.
		if (m_events.size() >= CAPACITY) {
			++m_dropped;
			return;
		}
		m_events.push_back(event);
	}

	[[nodiscard]] std::span<const Event> events() const noexcept { return m_events; }
	[[nodiscard]] std::size_t size() const noexcept { return m_events.size(); }
	[[nodiscard]] bool empty() const noexcept { return m_events.empty(); }
	[[nodiscard]] uint32_t dropped() const noexcept { return m_dropped; }

	[[nodiscard]] bool has(EventKind kind) const noexcept {
		for (const Event& event : m_events) {
			if (event.kind == kind) {
				return true;
			}
		}
		return false;
	}

	[[nodiscard]] uint32_t count(EventKind kind) const noexcept {
		uint32_t total = 0;
		for (const Event& event : m_events) {
			if (event.kind == kind) {
				++total;
			}
		}
		return total;
	}

private:
	static constexpr std::size_t CAPACITY = 512;
	std::vector<Event> m_events{};
	uint32_t m_dropped = 0;
};

} // namespace core::sim
